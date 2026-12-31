#include <algorithm>
#include <array>
#include <cassert>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <chrono>
#include <iomanip>
#include <stdexcept>
#include <filesystem>
#include <system_error>
#include <tuple>
#include <limits>

#include "Engine/Core/GLHeaders.h"
#include "Engine/Core/Window.h"
#include "Engine/Core/BootLog.h"
#include "Engine/Core/Debug.h"
#include "Engine/Core/RenderManager.h"
#include "Engine/Core/Root.h"
#include "Engine/Core/Line.h"
#include "Engine/Core/ModelImporter.h"
#include "Engine/Core/Mesh.h"
#include <stb_image.h>

#define GLM_ENABLE_EXPERIMENTAL
#include <glm/gtx/norm.hpp>

namespace {
	const int VERTICES_PER_FACE = 3;

	aiReturn GetRawFbxRoughnessPath(aiMaterial* material, aiString& path)
	{
		static const char* const keys[] = {
			"$raw.Maya|specular_roughness|file",
			"$raw.Maya|specularRoughness|file",
			"$raw.specular_roughness|file",
			"$raw.specularRoughness|file"
		};
		for (const char* key : keys)
		{
			if (material->Get(key, aiTextureType_UNKNOWN, 0, path) == AI_SUCCESS)
				return AI_SUCCESS;
		}
		return AI_FAILURE;
	}

	uint32_t CreateTextureFromPixels(int width, int height, const unsigned char* pixels, bool mipmapped)
	{
		uint32_t textureId = 0;
		glGenTextures(1, &textureId);
		glBindTexture(GL_TEXTURE_2D, textureId);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, mipmapped ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
		if (mipmapped)
			glGenerateMipmap(GL_TEXTURE_2D);
		return textureId;
	}

	bool IsHeightMapPath(const aiString& texturePath)
	{
		std::string filename = std::filesystem::path(texturePath.C_Str()).filename().string();
		std::transform(filename.begin(), filename.end(), filename.begin(),
			[](unsigned char character) { return static_cast<char>(std::tolower(character)); });
		return filename.find("height") != std::string::npos;
	}

	std::filesystem::path NormalizeTextureOverridePath(const std::filesystem::path& texturePath)
	{
		std::string value = texturePath.string();
		const auto isSpace = [](unsigned char character) { return std::isspace(character) != 0; };
		value.erase(value.begin(), std::find_if_not(value.begin(), value.end(), isSpace));
		value.erase(std::find_if_not(value.rbegin(), value.rend(), isSpace).base(), value.end());
		if (value.size() >= 2 && (value.front() == '"' || value.front() == '\'') && value.back() == value.front())
			value = value.substr(1, value.size() - 2);
		return std::filesystem::path(value);
	}

	std::filesystem::path ResolveTextureOverridePath(const std::string& modelPath, const std::filesystem::path& requestedPath)
	{
		const std::filesystem::path texturePath = NormalizeTextureOverridePath(requestedPath);
		std::error_code error;
		if (texturePath.is_absolute() && std::filesystem::exists(texturePath, error))
			return texturePath;
		const std::filesystem::path modelDirectory = std::filesystem::path(modelPath).parent_path();
		if (!texturePath.is_absolute())
		{
			const std::filesystem::path directPath = modelDirectory / texturePath;
			if (std::filesystem::exists(directPath, error))
				return directPath;
		}
		const std::filesystem::path filename = texturePath.filename();
		const std::filesystem::path modelTextureDirectory = modelDirectory /
			(std::filesystem::path(modelPath).stem().string() + ".fbm");
		const std::filesystem::path modelTexturePath = modelTextureDirectory /
			(texturePath.is_absolute() ? filename : texturePath);
		if (std::filesystem::exists(modelTexturePath, error))
			return modelTexturePath;
		if (texturePath.is_absolute())
		{
			const std::filesystem::path localPath = modelDirectory / filename;
			if (std::filesystem::exists(localPath, error))
				return localPath;
		}
		for (std::filesystem::directory_iterator it(modelDirectory, error), end; !error && it != end; it.increment(error))
		{
			if (!it->is_directory(error) || it->path().extension() != ".fbm")
				continue;
			const std::filesystem::path candidate = it->path() /
				(texturePath.is_absolute() ? filename : texturePath);
			if (std::filesystem::exists(candidate, error))
				return candidate;
			const std::filesystem::path filenameCandidate = it->path() / filename;
			if (std::filesystem::exists(filenameCandidate, error))
				return filenameCandidate;
		}
		return {};
	}

}

Mesh::Mesh()
{
	m_currVao = 0;
	m_currTextureColor = 0;
	m_scene = nullptr;
	m_skinned = false;
	m_minBounds = glm::vec3(0.0f);
	m_maxBounds = glm::vec3(0.0f);
	m_meshMinBounds = glm::vec3(0.0f);
	m_meshMaxBounds = glm::vec3(0.0f);
}

Mesh::Mesh(std::vector<Vertex3D> vertices, std::vector<uint32_t> faces)
	: Mesh()
{
	m_vertices = std::move(vertices);
	m_faces = std::move(faces);

	m_minBounds = glm::vec3(-0.5f, -0.5f, -0.5f);
	m_maxBounds = glm::vec3(0.5f, 0.5f, 0.5f);
	m_meshMinBounds = m_minBounds;
	m_meshMaxBounds = m_maxBounds;
	m_subMeshMinBounds.push_back(m_minBounds);
	m_subMeshMaxBounds.push_back(m_maxBounds);

	SetBuffers(m_vertices, m_faces);
	SetTexture("models/brick_wall_diff.png");
}

Mesh::Mesh(ImportedModel&& importedModel)
	: Mesh()
{
	AdoptImportedModel(std::move(importedModel));
}

Mesh::~Mesh()
{
	// A project can be unloaded while the GL context is live. At application
	// shutdown the window can already be gone, in which case GL freed its textures.
	if ((m_indexBuffer != 0 || !m_embeddedTextures.empty()) && Root::HasCurrent() &&
		Root::Current().WindowRef().GLFW() && glfwGetCurrentContext())
	{
		if (m_indexBuffer != 0)
			glDeleteBuffers(1, &m_indexBuffer);
		for (const auto& entry : m_embeddedTextures)
			glDeleteTextures(1, &entry.second);
	}
}

std::vector<std::string> Mesh::BoneNames() const
{
	std::vector<std::string> names;
	names.reserve(m_skeleton.boneMapping.size());
	for (const auto& entry : m_skeleton.boneMapping)
		names.push_back(entry.first);
	return names;
}

glm::vec3 Mesh::BonePosition(const std::string& boneName) const
{
	const auto found = m_skeleton.boneMapping.find(boneName);
	if (found == m_skeleton.boneMapping.end()
		|| found->second < 0
		|| found->second >= static_cast<int>(m_skeleton.finalTransformations.size())
		|| found->second >= static_cast<int>(m_skeleton.boneOffsetMatrices.size()))
		return glm::vec3(0.0f);

	const int boneIndex = found->second;
	// finalTransformations contains the matrix used to skin vertices:
	// animatedJointTransform * inverseBindMatrix. Applying that directly to the
	// origin includes the inverse-bind offset and does not return the joint's
	// center. Remove the inverse-bind component to recover the animated joint
	// transform before reading its model-space position.
	aiMatrix4x4 bindMatrix = m_skeleton.boneOffsetMatrices[boneIndex];
	bindMatrix.Inverse();
	const aiMatrix4x4 animatedJointTransform =
		m_skeleton.finalTransformations[boneIndex] * bindMatrix;
	const aiVector3D origin = animatedJointTransform * aiVector3D(0.0f, 0.0f, 0.0f);
	return glm::vec3(origin.x, origin.y, origin.z);
}

void Mesh::AdoptImportedModel(ImportedModel&& importedModel)
{
	// Animation bridge state kept until the engine fully owns imported animation data.
	m_importer = std::move(importedModel.importer); // Owns the imported scene lifetime.
	m_animImporters = std::move(importedModel.animImporters); // Keeps sibling animation scenes alive.
	m_scene = importedModel.scene; // Temporary bridge for EntityStateMachine::GetRootNode().
	m_skeleton = std::move(importedModel.skeleton); // Bone mapping and final transforms used by Animator.
	m_animations = std::move(importedModel.animations); // Temporary bridge until animation data is engine-owned.
	m_animationSources = std::move(importedModel.animationSources); // Used to name animation states in EntityStateMachine.

	// Mesh payload used directly by rendering and object setup.
	m_skinned = importedModel.skinned; // Cached so Entity can decide whether to attach EntityStateMachine.
	m_vertices = std::move(importedModel.vertices); // Final imported vertex buffer for GPU upload.
	m_faces = std::move(importedModel.faces); // Final imported index buffer for GPU upload.
	m_facesSize = std::move(importedModel.facesSize); // One index-count entry per imported submesh.
	m_castsShadow.assign(m_facesSize.size(), true);
	m_subMeshNames = std::move(importedModel.subMeshNames);
	m_sourceMeshIndices = std::move(importedModel.sourceMeshIndices);
	m_subMeshMinBounds = std::move(importedModel.subMeshMinBounds);
	m_subMeshMaxBounds = std::move(importedModel.subMeshMaxBounds);
	m_materials = std::move(importedModel.materials); // Per-submesh material parameters.
	m_baseColorOverride.assign(m_materials.size(), false);
	m_faceOffsets.clear();
	int runningOffset = 0;
	for (int faceCount : m_facesSize)
	{
		m_faceOffsets.push_back(runningOffset);
		runningOffset += faceCount;
	}

	// Bounds used by selection, ray tests, and world-space interaction.
	m_minBounds = importedModel.minBounds; // Imported object-space bounds.
	m_maxBounds = importedModel.maxBounds; // Imported object-space bounds.
	m_meshMinBounds = importedModel.meshMinBounds; // Runtime AABB min for object picking/collision.
	m_meshMaxBounds = importedModel.meshMaxBounds; // Runtime AABB max for object picking/collision.
	m_sourcePath = std::move(importedModel.sourcePath);

	const auto invalid = [](float v)
	{
		return !std::isfinite(v);
	};
	const bool hasValidBounds =
		!invalid(m_minBounds.x) && !invalid(m_minBounds.y) && !invalid(m_minBounds.z) &&
		!invalid(m_maxBounds.x) && !invalid(m_maxBounds.y) && !invalid(m_maxBounds.z) &&
		m_minBounds.x <= m_maxBounds.x &&
		m_minBounds.y <= m_maxBounds.y &&
		m_minBounds.z <= m_maxBounds.z;
	const bool hasValidMeshBounds =
		!invalid(m_meshMinBounds.x) && !invalid(m_meshMinBounds.y) && !invalid(m_meshMinBounds.z) &&
		!invalid(m_meshMaxBounds.x) && !invalid(m_meshMaxBounds.y) && !invalid(m_meshMaxBounds.z) &&
		m_meshMinBounds.x <= m_meshMaxBounds.x &&
		m_meshMinBounds.y <= m_meshMaxBounds.y &&
		m_meshMinBounds.z <= m_meshMaxBounds.z;
	if (!hasValidBounds || !hasValidMeshBounds)
	{
		m_minBounds = glm::vec3(-0.5f, -0.5f, -0.5f);
		m_maxBounds = glm::vec3(0.5f, 0.5f, 0.5f);
		m_meshMinBounds = m_minBounds;
		m_meshMaxBounds = m_maxBounds;
	}

	if (m_scene)
	{
		for (std::size_t i = 0; i < m_sourceMeshIndices.size(); ++i)
		{
			const unsigned int sourceIndex = m_sourceMeshIndices[i];
			if (sourceIndex >= m_scene->mNumMeshes)
				continue;
			aiMaterial* mat = m_scene->mMaterials[m_scene->mMeshes[sourceIndex]->mMaterialIndex];
			const std::string submeshName = i < m_subMeshNames.size() && !m_subMeshNames[i].empty()
				? m_subMeshNames[i] : "<unnamed>";
			if (Root::HasCurrent())
				Root::Current().Debugger().LogProjectSubmeshLoad(m_sourcePath, submeshName, i, true);
			BootLog::WriteProfiler("Model import: loading material textures model='" + m_sourcePath
				+ "' mesh='" + submeshName + "' index=" + std::to_string(i));
			const auto textureLoadStart = std::chrono::steady_clock::now();
			LoadMaterialTextures(mat, static_cast<int>(i));
			const double textureLoadMs = std::chrono::duration<double, std::milli>(
				std::chrono::steady_clock::now() - textureLoadStart).count();
			BootLog::WriteProfiler("Model import: material textures finished model='" + m_sourcePath
				+ "' mesh='" + submeshName + "' index=" + std::to_string(i)
				+ " durationMs=" + std::to_string(textureLoadMs));
		}
		m_colorTextureEnabled.assign(m_textureColor.size(), true);
		m_specularTextureEnabled.assign(m_textureSpecular.size(), true);
		m_normalTextureEnabled.assign(m_textureNormal.size(), true);
		m_roughnessTextureEnabled.assign(m_textureRoughness.size(), true);
		m_heightTextureEnabled.assign(m_textureHeight.size(), true);
	}

	if (!m_vertices.empty() && !m_faces.empty())
	{
		BootLog::WriteProfiler("Model import: uploading GPU buffers model='" + m_sourcePath
			+ "' vertices=" + std::to_string(m_vertices.size())
			+ " indices=" + std::to_string(m_faces.size()));
		const auto bufferUploadStart = std::chrono::steady_clock::now();
		SetBuffers(m_vertices, m_faces);
		StaticDrawBatches();
		const double bufferUploadMs = std::chrono::duration<double, std::milli>(
			std::chrono::steady_clock::now() - bufferUploadStart).count();
		BootLog::WriteProfiler("Model import: GPU buffers uploaded model='" + m_sourcePath
			+ "' durationMs=" + std::to_string(bufferUploadMs));
	}
}

glm::vec3 Mesh::minBounds()
{
	return m_meshMinBounds;
}

glm::vec3 Mesh::maxBounds()
{
	return m_meshMaxBounds;
}

void Mesh::DrawBoundingBox()
{
	Line line(m_meshMinBounds, m_meshMaxBounds);
	line.UpdateProjection(Root::Current().Render().GetEngineCamera().GetProjectionMatrix());
	line.draw(Root::Current().Render().GetEngineCamera().GetViewMatrix());
}

void Mesh::updateAABB(glm::vec3 position, glm::vec3 scale)
{
	// Bounds are stored in mesh-local space. Entity translation and scale are
	// applied by Entity::BuildModelMatrix/WorldAABB; mutating these bounds on
	// every movement permanently corrupts the mesh after gameplay reloads.
	(void)position;
	(void)scale;
}

glm::vec3 Mesh::centerAABB()
{
	auto invalid = [](float v) { return !std::isfinite(v); };
	if (invalid(m_minBounds.x) || invalid(m_minBounds.y) || invalid(m_minBounds.z) ||
		invalid(m_maxBounds.x) || invalid(m_maxBounds.y) || invalid(m_maxBounds.z))
	{
		Root::Current().Debugger().LogTagged(
			Debug::Severity::Warning,
			"Mesh",
			"Invalid AABB encountered. min=(" +
				std::to_string(m_minBounds.x) + "," + std::to_string(m_minBounds.y) + "," + std::to_string(m_minBounds.z) +
				") max=(" +
				std::to_string(m_maxBounds.x) + "," + std::to_string(m_maxBounds.y) + "," + std::to_string(m_maxBounds.z) +
				")");
		return glm::vec3(0.0f);
	}
	// Normalize bounds that may have been reversed by a reload or transform
	// update so callers receive a stable center instead of an invalid AABB.
	for (int axis = 0; axis < 3; ++axis)
	{
		if (m_minBounds[axis] > m_maxBounds[axis])
		{
			std::swap(m_minBounds[axis], m_maxBounds[axis]);
		}
	}

	return {
		(m_minBounds.x + m_maxBounds.x) / 2.0f,
		(m_minBounds.y + m_maxBounds.y) / 2.0f,
		(m_minBounds.z + m_maxBounds.z) / 2.0f
	};
}

glm::vec3 Mesh::dimensionAABB()
{
	return {
		m_maxBounds.x - m_minBounds.x,
		m_maxBounds.y - m_minBounds.y,
		m_maxBounds.z - m_minBounds.z
	};
}

bool Mesh::intersectsRay(const glm::vec3& rayOrigin, const glm::vec3& rayDir) const
{
	float tMin = 0.0f;
	float tMax = 1e6f;

	for (int i = 0; i < 3; ++i)
	{
		if (std::abs(rayDir[i]) < 1e-6f)
		{
			if (rayOrigin[i] < m_minBounds[i] || rayOrigin[i] > m_maxBounds[i])
				return false;
		}
		else
		{
			float ood = 1.0f / rayDir[i];
			float t1 = (m_minBounds[i] - rayOrigin[i]) * ood;
			float t2 = (m_maxBounds[i] - rayOrigin[i]) * ood;
			if (t1 > t2) std::swap(t1, t2);

			tMin = std::max(tMin, t1);
			tMax = std::min(tMax, t2);
			if (tMin > tMax)
				return false;
		}
	}

	return true;
}

bool Mesh::SphereAABBOverlap(const glm::vec3& center, float radius)
{
	glm::vec3 closest;
	closest.x = std::clamp(center.x, m_meshMinBounds.x, m_meshMaxBounds.x);
	closest.y = std::clamp(center.y, m_meshMinBounds.y, m_meshMaxBounds.y);
	closest.z = std::clamp(center.z, m_meshMinBounds.z, m_meshMaxBounds.z);
	return glm::length2(center - closest) < radius * radius;
}

bool Mesh::RayHit(const glm::vec3& ro, const glm::vec3& rd, float& tHit, int submeshIndex) const
{
	const glm::vec3& minBounds = submeshIndex < 0 ? m_meshMinBounds : SubMeshMinBounds(submeshIndex);
	const glm::vec3& maxBounds = submeshIndex < 0 ? m_meshMaxBounds : SubMeshMaxBounds(submeshIndex);
	const float directionLength = glm::length(rd);
	if (!std::isfinite(directionLength) || directionLength <= 0.0f)
		return false;

	// The ray is transformed into mesh-local space without normalization so its
	// hit parameter remains a world-space distance. Use a relative parallel test;
	// an absolute epsilon incorrectly rejects rays for heavily scaled entities.
	const float parallelThreshold = directionLength * 1e-7f;
	float tNear = 0.0f;
	float tFar = std::numeric_limits<float>::max();
	for (int axis = 0; axis < 3; ++axis)
	{
		if (std::abs(rd[axis]) <= parallelThreshold)
		{
			if (ro[axis] < minBounds[axis] || ro[axis] > maxBounds[axis])
				return false;
			continue;
		}

		float nearDistance = (minBounds[axis] - ro[axis]) / rd[axis];
		float farDistance = (maxBounds[axis] - ro[axis]) / rd[axis];
		if (nearDistance > farDistance)
			std::swap(nearDistance, farDistance);
		tNear = std::max(tNear, nearDistance);
		tFar = std::min(tFar, farDistance);
		if (tNear > tFar)
			return false;
	}

	if (tFar < 0.0f)
		return false;
	tHit = tNear >= 0.0f ? tNear : tFar;
	return std::isfinite(tHit);
}

bool Mesh::IntersectsTriangles(
	const glm::vec3& rayOrigin,
	const glm::vec3& rayDirection,
	float& tHit, int submeshIndex) const
{
	float closest = std::numeric_limits<float>::max();
	if (!FindTriangleIntersection(rayOrigin, rayDirection, closest, submeshIndex, false))
		return false;
	tHit = closest;
	return true;
}

bool Mesh::HasTriangleBefore(const glm::vec3& rayOrigin, const glm::vec3& rayDirection,
	float limit, int submeshIndex) const
{
	return FindTriangleIntersection(rayOrigin, rayDirection, limit, submeshIndex, true);
}

bool Mesh::FindTriangleIntersection(const glm::vec3& rayOrigin, const glm::vec3& rayDirection,
	float& closest, int submeshIndex, bool stopAtFirst) const
{
	// Moller-Trumbore intersection in mesh-local space. The caller deliberately
	// leaves rayDirection unnormalized after applying inverse(model), so the hit
	// parameter remains comparable across entities with different scales.
	constexpr float relativeEpsilon = 1e-7f;
	constexpr float barycentricTolerance = 1e-5f;
	const float directionLength = glm::length(rayDirection);
	if (!std::isfinite(directionLength) || directionLength <= 0.0f)
		return false;

	bool hit = false;
	const std::size_t first = submeshIndex < 0 ? 0 : FacesOffset(submeshIndex);
	const std::size_t end = submeshIndex < 0 ? m_faces.size() :
		std::min(first + FacesSize(submeshIndex), m_faces.size());
	for (std::size_t index = first; index + 2 < end; index += 3)
	{
		const uint32_t index0 = m_faces[index];
		const uint32_t index1 = m_faces[index + 1];
		const uint32_t index2 = m_faces[index + 2];
		if (index0 >= m_vertices.size() || index1 >= m_vertices.size() || index2 >= m_vertices.size())
			continue;

		const glm::vec3& vertex0 = m_vertices[index0].position;
		const glm::vec3& vertex1 = m_vertices[index1].position;
		const glm::vec3& vertex2 = m_vertices[index2].position;
		const glm::vec3 edge1 = vertex1 - vertex0;
		const glm::vec3 edge2 = vertex2 - vertex0;
		const float determinantTolerance = relativeEpsilon *
			glm::length(edge1) * glm::length(edge2) * directionLength;
		const glm::vec3 p = glm::cross(rayDirection, edge2);
		const float determinant = glm::dot(edge1, p);
		if (!std::isfinite(determinant) ||
			std::abs(determinant) <= determinantTolerance)
			continue;

		const float inverseDeterminant = 1.0f / determinant;
		const glm::vec3 offset = rayOrigin - vertex0;
		const float u = glm::dot(offset, p) * inverseDeterminant;
		if (u < -barycentricTolerance || u > 1.0f + barycentricTolerance)
			continue;

		const glm::vec3 q = glm::cross(offset, edge1);
		const float v = glm::dot(rayDirection, q) * inverseDeterminant;
		if (v < -barycentricTolerance ||
			u + v > 1.0f + barycentricTolerance)
			continue;

		const float distance = glm::dot(edge2, q) * inverseDeterminant;
		if (distance >= 0.0f && distance < closest)
		{
			closest = distance;
			if (stopAtFirst)
				return true;
			hit = true;
		}
	}
	return hit;
}

const Skeleton& Mesh::GetSkeleton() const
{
	return m_skeleton;
}

Skeleton* Mesh::GetSkeletonPtr()
{
	return &m_skeleton;
}

const SubMeshMaterial& Mesh::GetMaterial(int index) const
{
	if (index < 0 || index >= static_cast<int>(m_materials.size()))
		return s_defaultMaterial;
	return m_materials[index];
}

void Mesh::SetBaseColor(int index, const glm::vec4& color)
{
	if (index >= 0 && index < static_cast<int>(m_materials.size()))
	{
		const glm::vec4 clamped = glm::clamp(color, glm::vec4(0.0f), glm::vec4(1.0f));
		m_staticDrawBatchesDirty |= m_materials[index].baseColor != clamped;
		m_materials[index].baseColor = clamped;
		if (index >= static_cast<int>(m_baseColorOverride.size()))
			m_baseColorOverride.resize(m_materials.size(), false);
		m_baseColorOverride[static_cast<std::size_t>(index)] = true;
	}
}

bool Mesh::HasBaseColorOverride(int index) const
{
	return index >= 0 && index < static_cast<int>(m_baseColorOverride.size()) &&
		m_baseColorOverride[static_cast<std::size_t>(index)];
}

void Mesh::SetEmissiveEnabled(int index, bool enabled)
{
	if (index >= 0 && index < static_cast<int>(m_materials.size()))
	{
		m_staticDrawBatchesDirty |= m_materials[index].emissiveEnabled != enabled;
		m_materials[index].emissiveEnabled = enabled;
	}
}

void Mesh::SetEmissiveColor(int index, const glm::vec3& color)
{
	if (index >= 0 && index < static_cast<int>(m_materials.size()))
	{
		const glm::vec3 clamped = glm::max(color, glm::vec3(0.0f));
		m_staticDrawBatchesDirty |= m_materials[index].emissiveColor != clamped;
		m_materials[index].emissiveColor = clamped;
	}
}

void Mesh::SetEmissiveBlendFactor(int index, float factor)
{
	if (index >= 0 && index < static_cast<int>(m_materials.size()))
	{
		const float clamped = glm::clamp(factor, 0.0f, 1.0f);
		m_staticDrawBatchesDirty |= m_materials[index].emissiveBlendFactor != clamped;
		m_materials[index].emissiveBlendFactor = clamped;
	}
}

bool Mesh::CastsShadow(int index) const
{
	return index >= 0 && index < static_cast<int>(m_castsShadow.size()) && m_castsShadow[index];
}

void Mesh::SetCastsShadow(int index, bool enabled)
{
	if (index >= 0 && index < static_cast<int>(m_castsShadow.size()))
		m_castsShadow[index] = enabled;
}

bool Mesh::HasNormalTexture(int index) const
{
	return index >= 0 &&
		index < static_cast<int>(m_textureNormal.size()) &&
		m_textureNormal[index] != 0;
}

bool Mesh::HasColorTexture(int index) const
{
	return index >= 0 &&
		index < static_cast<int>(m_textureColor.size()) &&
		m_textureColor[index] != 0;
}

bool Mesh::HasSpecularTexture(int index) const
{
	return index >= 0 &&
		index < static_cast<int>(m_textureSpecular.size()) &&
		m_textureSpecular[index] != 0;
}

bool Mesh::HasRoughnessTexture(int index) const
{
	return index >= 0 &&
		index < static_cast<int>(m_textureRoughness.size()) &&
		m_textureRoughness[index] != 0;
}

bool Mesh::HasHeightTexture(int index) const
{
	return index >= 0 && index < static_cast<int>(m_textureHeight.size()) && m_textureHeight[index] != 0;
}

float Mesh::RoughnessValue(int index) const
{
	if (index < 0 || index >= static_cast<int>(m_materials.size()))
		return 1.0f;
	const float shininess = glm::clamp(m_materials[index].phong.w, 2.0f, 128.0f);
	return std::sqrt(glm::clamp((128.0f - shininess) / 126.0f, 0.0f, 1.0f));
}

void Mesh::SetRoughnessValue(int index, float roughness)
{
	if (index < 0 || index >= static_cast<int>(m_materials.size()))
		return;
	const float clampedRoughness = glm::clamp(roughness, 0.0f, 1.0f);
	const float shininess = 128.0f - 126.0f * clampedRoughness * clampedRoughness;
	m_staticDrawBatchesDirty |= m_materials[index].phong.w != shininess;
	m_materials[index].phong.w = shininess;
}

const std::string& Mesh::ColorTexturePath(int index) const
{
	static const std::string empty;
	return index >= 0 && index < static_cast<int>(m_colorTexturePaths.size())
		? m_colorTexturePaths[index] : empty;
}

const std::string& Mesh::ColorTextureOverridePath(int index) const
{
	static const std::string empty;
	return index >= 0 && index < static_cast<int>(m_colorTextureOverridePaths.size())
		? m_colorTextureOverridePaths[index] : empty;
}

const std::string& Mesh::RoughnessTextureOverridePath(int index) const
{
	static const std::string empty;
	return index >= 0 && index < static_cast<int>(m_roughnessTextureOverridePaths.size())
		? m_roughnessTextureOverridePaths[index] : empty;
}

const std::string& Mesh::MaterialName(int index) const
{
	static const std::string empty;
	return index >= 0 && index < static_cast<int>(m_materialNames.size())
		? m_materialNames[index] : empty;
}

namespace
{
	bool TextureEnabled(const std::vector<bool>& enabled, int index)
	{
		return index < 0 || index >= static_cast<int>(enabled.size()) || enabled[index];
	}

	bool SetTextureEnabled(std::vector<bool>& enabled, int index, bool value)
	{
		if (index < 0 || index >= static_cast<int>(enabled.size()) || enabled[index] == value)
			return false;
		enabled[index] = value;
		return true;
	}
}

bool Mesh::ColorTextureEnabled(int index) const { return TextureEnabled(m_colorTextureEnabled, index); }
bool Mesh::SpecularTextureEnabled(int index) const { return TextureEnabled(m_specularTextureEnabled, index); }
bool Mesh::NormalTextureEnabled(int index) const { return TextureEnabled(m_normalTextureEnabled, index); }
bool Mesh::RoughnessTextureEnabled(int index) const { return TextureEnabled(m_roughnessTextureEnabled, index); }
bool Mesh::HeightTextureEnabled(int index) const { return TextureEnabled(m_heightTextureEnabled, index); }
void Mesh::SetColorTextureEnabled(int index, bool enabled) { m_staticDrawBatchesDirty |= SetTextureEnabled(m_colorTextureEnabled, index, enabled); }
void Mesh::SetSpecularTextureEnabled(int index, bool enabled) { m_staticDrawBatchesDirty |= SetTextureEnabled(m_specularTextureEnabled, index, enabled); }
void Mesh::SetNormalTextureEnabled(int index, bool enabled) { m_staticDrawBatchesDirty |= SetTextureEnabled(m_normalTextureEnabled, index, enabled); }
void Mesh::SetRoughnessTextureEnabled(int index, bool enabled) { m_staticDrawBatchesDirty |= SetTextureEnabled(m_roughnessTextureEnabled, index, enabled); }
void Mesh::SetHeightTextureEnabled(int index, bool enabled) { m_staticDrawBatchesDirty |= SetTextureEnabled(m_heightTextureEnabled, index, enabled); }

uint32_t Mesh::FacesOffset(int index) const
{
	if (index < 0 || index >= static_cast<int>(m_faceOffsets.size()))
		return 0;
	return static_cast<uint32_t>(m_faceOffsets[index]);
}

const glm::vec3& Mesh::SubMeshMinBounds(int index) const
{
	return m_subMeshMinBounds.at(static_cast<std::size_t>(index));
}

const glm::vec3& Mesh::SubMeshMaxBounds(int index) const
{
	return m_subMeshMaxBounds.at(static_cast<std::size_t>(index));
}

void Mesh::SetAmbientColor(int index, glm::vec3 color)
{
	if (index >= 0 && index < static_cast<int>(m_materials.size()))
	{
		m_staticDrawBatchesDirty |= m_materials[index].ambientColor != color;
		m_materials[index].ambientColor = color;
	}
}

bool Mesh::Skinned() const
{
	return m_skinned;
}

bool Mesh::HasSkeleton() const
{
	return m_skinned && !m_skeleton.boneMapping.empty();
}

bool Mesh::BoneTransform(const std::string& boneName, glm::mat4& transform, const Skeleton* pose) const
{
	const Skeleton& skeleton = pose ? *pose : m_skeleton;
	const auto found = skeleton.boneMapping.find(boneName);
	if (found == skeleton.boneMapping.end()
		|| found->second < 0
		|| found->second >= static_cast<int>(skeleton.animatedBoneTransforms.size()))
	{
		return false;
	}

	const aiMatrix4x4& matrix = skeleton.animatedBoneTransforms[found->second];
	transform[0][0] = matrix.a1; transform[1][0] = matrix.a2; transform[2][0] = matrix.a3; transform[3][0] = matrix.a4;
	transform[0][1] = matrix.b1; transform[1][1] = matrix.b2; transform[2][1] = matrix.b3; transform[3][1] = matrix.b4;
	transform[0][2] = matrix.c1; transform[1][2] = matrix.c2; transform[2][2] = matrix.c3; transform[3][2] = matrix.c4;
	transform[0][3] = matrix.d1; transform[1][3] = matrix.d2; transform[2][3] = matrix.d3; transform[3][3] = matrix.d4;
	return true;
}

int Mesh::NumBuffers() const
{
	return static_cast<int>(std::min(m_facesSize.size(), m_materials.size()));
}

const std::string& Mesh::SubMeshName(int index) const
{
	static const std::string emptyName;
	if (index < 0 || index >= static_cast<int>(m_subMeshNames.size()))
		return emptyName;
	return m_subMeshNames[index];
}

int Mesh::NumAnimations() const
{
	return static_cast<int>(m_animations.size());
}

aiAnimation* Mesh::GetAnimation(int i) const
{
	return m_animations[i];
}

const std::string& Mesh::GetAnimationSource(int i) const
{
	return m_animationSources[i];
}

bool Mesh::RefreshAnimationsFromDisk()
{
	if (m_sourcePath.empty())
		return false;

	ImportedAnimationSet refreshed = ModelImporter().ImportAnimations(m_sourcePath);
	if (refreshed.sources == m_animationSources)
		return false;

	// Existing Animator instances refer to Assimp-owned animation data. Keep the
	// old importers alive until the owning entity rebuilds its animation components.
	if (!m_animImporters.empty())
		m_retiredAnimImporters.push_back(std::move(m_animImporters));
	m_animImporters = std::move(refreshed.importers);
	m_animations = std::move(refreshed.animations);
	m_animationSources = std::move(refreshed.sources);
	return true;
}

const aiNode* Mesh::GetRootNode() const
{
	return m_scene ? m_scene->mRootNode : nullptr;
}

void Mesh::SetBuffers(std::vector<Vertex3D> vertices, std::vector<uint32_t> faces)
{
	m_vao.push_back(0);
	glGenVertexArrays(1, &m_vao.back());
	glBindVertexArray(m_vao.back());

	uint32_t vbo;
	glGenBuffers(1, &vbo);
	glBindBuffer(GL_ARRAY_BUFFER, vbo);
	glBufferData(GL_ARRAY_BUFFER, vertices.size() * sizeof(Vertex3D), vertices.data(), GL_STATIC_DRAW);

	glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex3D), 0);
	glEnableVertexAttribArray(0);
	glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex3D), (void*)12);
	glEnableVertexAttribArray(1);
	glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex3D), (void*)20);
	glEnableVertexAttribArray(2);
	glVertexAttribPointer(3, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex3D), (void*)32);
	glEnableVertexAttribArray(3);
	glVertexAttribIPointer(4, 4, GL_INT, sizeof(Vertex3D), (void*)44);
	glEnableVertexAttribArray(4);
	glVertexAttribPointer(5, 4, GL_FLOAT, GL_FALSE, sizeof(Vertex3D), (void*)60);
	glEnableVertexAttribArray(5);

	uint32_t ebo;
	glGenBuffers(1, &ebo);
	if (m_vao.size() == 1)
		m_indexBuffer = ebo;
	glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ebo);
	glBufferData(GL_ELEMENT_ARRAY_BUFFER, faces.size() * sizeof(uint32_t), faces.data(), GL_STATIC_DRAW);

	glBindVertexArray(0);
	m_facesSize.push_back(static_cast<int>(faces.size()));
	m_staticDrawBatchesDirty = true;
}

const std::vector<Mesh::StaticDrawBatch>& Mesh::StaticDrawBatches()
{
	if (m_staticDrawBatchesDirty)
		BuildStaticDrawBatches();
	return m_staticDrawBatches;
}

void Mesh::BuildStaticDrawBatches()
{
	m_staticDrawBatchesDirty = false;
	m_staticDrawBatches.clear();
	const int submeshCount = NumBuffers();
	if (m_skinned || m_indexBuffer == 0 || submeshCount < 2 ||
		m_subMeshMinBounds.size() < static_cast<std::size_t>(submeshCount) ||
		m_subMeshMaxBounds.size() < static_cast<std::size_t>(submeshCount) ||
		m_faces.size() > std::numeric_limits<GLint>::max() / (2 * sizeof(uint32_t)))
		return;

	constexpr int cellsPerAxis = 4;
	const glm::vec3 extent = glm::max(m_maxBounds - m_minBounds, glm::vec3(1e-4f));
	using TextureIds = std::array<uint32_t, 5>;
	using MaterialValues = std::array<float, 15>;
	using BatchKey = std::tuple<int, int, int, TextureIds, MaterialValues, bool>;
	std::map<BatchKey, std::size_t> groups;
	std::vector<StaticDrawBatch> batches;
	batches.reserve(static_cast<std::size_t>(submeshCount));
	for (int index = 0; index < submeshCount; ++index)
	{
		const uint32_t firstIndex = FacesOffset(index);
		const uint32_t indexCount = FacesSize(index);
		if (firstIndex > m_faces.size() || indexCount > m_faces.size() - firstIndex)
			return;

		const glm::vec3& min = SubMeshMinBounds(index);
		const glm::vec3& max = SubMeshMaxBounds(index);
		const SubMeshMaterial& mat = GetMaterial(index);
		const auto texture = [index](const std::vector<uint32_t>& textures, bool enabled)
		{
			return enabled && index < static_cast<int>(textures.size()) ? textures[index] : 0u;
		};
		const TextureIds ids{
			texture(m_textureColor, ColorTextureEnabled(index)),
			texture(m_textureSpecular, SpecularTextureEnabled(index)),
			texture(m_textureNormal, NormalTextureEnabled(index)),
			texture(m_textureRoughness, RoughnessTextureEnabled(index)),
			texture(m_textureHeight, HeightTextureEnabled(index))
		};
		if (mat.baseColor.a != 1.0f || (ids[0] != 0 && !m_opaqueTextures.contains(ids[0])))
		{
			// A blended surface is a draw-order barrier, even if it is later culled.
			groups.clear();
			batches.push_back({{index}, min, max, firstIndex});
			continue;
		}

		const glm::vec3 relativeCenter = ((min + max) * 0.5f - m_minBounds) / extent;
		const MaterialValues values{
			mat.baseColor.r, mat.baseColor.g, mat.baseColor.b, mat.baseColor.a,
			mat.phong.x, mat.phong.y, mat.phong.z, mat.phong.w,
			mat.ambientColor.r, mat.ambientColor.g, mat.ambientColor.b,
			mat.emissiveColor.r, mat.emissiveColor.g, mat.emissiveColor.b, mat.emissiveBlendFactor
		};
		if (!std::isfinite(relativeCenter.x) || !std::isfinite(relativeCenter.y) ||
			!std::isfinite(relativeCenter.z) || glm::any(glm::greaterThan(min, max)) ||
			!std::all_of(values.begin(), values.end(), [](float value) { return std::isfinite(value); }))
		{
			batches.push_back({{index}, min, max, firstIndex});
			continue;
		}

		const glm::ivec3 cell = glm::ivec3(glm::floor(
			glm::clamp(relativeCenter, glm::vec3(0.0f), glm::vec3(0.999999f)) * static_cast<float>(cellsPerAxis)));
		const BatchKey key{cell.x, cell.y, cell.z, ids, values, mat.emissiveEnabled};
		const auto [entry, inserted] = groups.try_emplace(key, batches.size());
		if (inserted)
		{
			batches.push_back({{index}, min, max, firstIndex});
		}
		else
		{
			StaticDrawBatch& batch = batches[entry->second];
			batch.submeshes.push_back(index);
			batch.minBounds = glm::min(batch.minBounds, min);
			batch.maxBounds = glm::max(batch.maxBounds, max);
		}
	}

	if (batches.size() == static_cast<std::size_t>(submeshCount))
		return;

	// Keep the original index ranges first for shadows and individual submesh
	// draws. Appended ranges contain each group's triangles in submesh order.
	std::vector<uint32_t> packedIndices;
	packedIndices.reserve(m_faces.size() * 2);
	packedIndices.assign(m_faces.begin(), m_faces.end());
	for (StaticDrawBatch& batch : batches)
	{
		if (batch.submeshes.size() == 1)
			continue;
		batch.firstIndex = static_cast<uint32_t>(packedIndices.size());
		for (int index : batch.submeshes)
		{
			const auto first = m_faces.begin() + FacesOffset(index);
			packedIndices.insert(packedIndices.end(), first, first + FacesSize(index));
		}
	}

	uint32_t buffer = 0;
	glGenBuffers(1, &buffer);
	if (buffer == 0)
		return;
	glBindBuffer(GL_COPY_WRITE_BUFFER, buffer);
	const GLsizeiptr bytes = static_cast<GLsizeiptr>(packedIndices.size() * sizeof(uint32_t));
	glBufferData(GL_COPY_WRITE_BUFFER, bytes, packedIndices.data(), GL_STATIC_DRAW);
	GLint allocatedBytes = 0;
	glGetBufferParameteriv(GL_COPY_WRITE_BUFFER, GL_BUFFER_SIZE, &allocatedBytes);
	glBindBuffer(GL_COPY_WRITE_BUFFER, 0);
	if (allocatedBytes != bytes)
	{
		glDeleteBuffers(1, &buffer);
		return;
	}

	glBindVertexArray(m_vao.front());
	glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, buffer);
	glBindVertexArray(0);
	glDeleteBuffers(1, &m_indexBuffer);
	m_indexBuffer = buffer;
	m_staticDrawBatches = std::move(batches);
	BootLog::WriteProfiler("Static draw batches: model='" + m_sourcePath + "' submeshes=" +
		std::to_string(submeshCount) + " ranges=" + std::to_string(m_staticDrawBatches.size()));
}

uint32_t Mesh::UploadMaterialTexture(const StbImage& image)
{
	const auto* pixels = image.getData();
	const uint32_t id = CreateTextureFromPixels(image.getWidth(), image.getHeight(), pixels, true);
	const std::size_t pixelCount = static_cast<std::size_t>(image.getWidth()) * image.getHeight();
	for (std::size_t pixel = 0; pixel < pixelCount; ++pixel)
	{
		if (pixels[pixel * 4 + 3] != 255)
			return id;
	}
	if (id != 0)
		m_opaqueTextures.insert(id);
	return id;
}

void Mesh::SetTexture(const char* colorFile)
{
	LoadTextureFile(TextureSlot::Diffuse, colorFile);
}

bool Mesh::SetColorTextureFile(int index, const std::filesystem::path& texturePath)
{
	if (index < 0 || index >= static_cast<int>(m_textureColor.size()))
		return false;
	const std::filesystem::path normalizedPath = NormalizeTextureOverridePath(texturePath);
	const std::filesystem::path resolvedPath = ResolveTextureOverridePath(m_sourcePath, texturePath);
	if (!std::filesystem::exists(resolvedPath)) return false;

	const std::string key = std::filesystem::weakly_canonical(resolvedPath).string();
	auto cached = m_colorTextureOverrides.find(key);
	if (cached == m_colorTextureOverrides.end())
	{
		try
		{
			StbImage image;
			image.loadFromFile(resolvedPath.string().c_str());
			const uint32_t texture = UploadMaterialTexture(image);
			cached = m_colorTextureOverrides.emplace(key, texture).first;
		}
		catch (const std::exception& exception)
		{
			Root::Current().Debugger().LogTagged(Debug::Severity::Warning, "MaterialTexture",
				"Could not load base color override: " + texturePath.string() + " (" + exception.what() + ")");
			return false;
		}
	}
	m_staticDrawBatchesDirty |= m_textureColor[index] != cached->second;
	m_textureColor[index] = cached->second;
	if (index >= static_cast<int>(m_colorTexturePaths.size()))
		m_colorTexturePaths.resize(static_cast<std::size_t>(index) + 1);
	m_colorTexturePaths[index] = key;
	SetColorTextureEnabled(index, true);
	if (index >= static_cast<int>(m_colorTextureOverridePaths.size()))
		m_colorTextureOverridePaths.resize(static_cast<std::size_t>(index) + 1);
	m_colorTextureOverridePaths[index] = normalizedPath.string();
	return true;
}

bool Mesh::SetRoughnessTextureFile(int index, const std::filesystem::path& texturePath)
{
	if (index < 0 || index >= static_cast<int>(m_textureRoughness.size())) return false;
	const std::filesystem::path normalizedPath = NormalizeTextureOverridePath(texturePath);
	const std::filesystem::path resolvedPath = ResolveTextureOverridePath(m_sourcePath, texturePath);
	if (!std::filesystem::exists(resolvedPath)) return false;
	const std::string key = std::filesystem::weakly_canonical(resolvedPath).string();
	auto cached = m_roughnessTextureOverrides.find(key);
	if (cached == m_roughnessTextureOverrides.end())
	{
		try
		{
			StbImage image;
			image.loadFromFile(resolvedPath.string().c_str());
			const uint32_t texture = UploadMaterialTexture(image);
			cached = m_roughnessTextureOverrides.emplace(key, texture).first;
		}
		catch (const std::exception& exception)
		{
			Root::Current().Debugger().LogTagged(Debug::Severity::Warning, "MaterialTexture",
				"Could not load roughness override: " + resolvedPath.string() + " (" + exception.what() + ")");
			return false;
		}
	}
	m_staticDrawBatchesDirty |= m_textureRoughness[index] != cached->second;
	m_textureRoughness[index] = cached->second;
	SetRoughnessTextureEnabled(index, true);
	if (index >= static_cast<int>(m_roughnessTextureOverridePaths.size()))
		m_roughnessTextureOverridePaths.resize(static_cast<std::size_t>(index) + 1);
	m_roughnessTextureOverridePaths[index] = normalizedPath.string();
	return true;
}

std::vector<uint32_t>& Mesh::TexturesForSlot(TextureSlot slot)
{
	switch (slot)
	{
	case TextureSlot::Diffuse:
		return m_textureColor;
	case TextureSlot::Specular:
		return m_textureSpecular;
	case TextureSlot::Normal:
		return m_textureNormal;
	case TextureSlot::Roughness:
		return m_textureRoughness;
	case TextureSlot::Height:
		return m_textureHeight;
	}
	return m_textureColor;
}

const char* Mesh::TextureSlotName(TextureSlot slot) const
{
	switch (slot)
	{
	case TextureSlot::Diffuse:
		return "base color";
	case TextureSlot::Specular:
		return "specular";
	case TextureSlot::Normal:
		return "normal";
	case TextureSlot::Roughness:
		return "roughness";
	case TextureSlot::Height:
		return "height";
	}
	return "unknown";
}

bool Mesh::IsFbxSource() const
{
	std::string extension = std::filesystem::path(m_sourcePath).extension().string();
	std::transform(extension.begin(), extension.end(), extension.begin(),
		[](unsigned char character) { return static_cast<char>(std::tolower(character)); });
	return extension == ".fbx";
}

void Mesh::LoadTextureFile(TextureSlot slot, const std::filesystem::path& texturePath)
{
	try
	{
		StbImage image;
		image.loadFromFile(texturePath.string().c_str());
		TexturesForSlot(slot).push_back(UploadMaterialTexture(image));
		Root::Current().Debugger().LogTagged(
			"MaterialTexture",
			std::string("Loaded ") + TextureSlotName(slot) + " map: " + texturePath.string() +
			" (" + std::to_string(image.getWidth()) + "x" + std::to_string(image.getHeight()) + ")");
	}
	catch (const std::exception& exception)
	{
		TexturesForSlot(slot).push_back(0);
		Root::Current().Debugger().LogTagged(
			Debug::Severity::Warning,
			"MaterialTexture",
			std::string("Could not load ") + TextureSlotName(slot) + " map: " + texturePath.string() +
			" (" + exception.what() + ")");
	}
}

void Mesh::LoadTextureMemory(TextureSlot slot, const aiTexture* texture, const char* reference)
{
	const auto cached = m_embeddedTextures.find(texture);
	if (cached != m_embeddedTextures.end())
	{
		TexturesForSlot(slot).push_back(cached->second);
		return;
	}

	StbImage image;
	image.loadFromMemory(texture);
	auto inserted = m_embeddedTextures.emplace(texture, 0).first;
	inserted->second = UploadMaterialTexture(image);
	TexturesForSlot(slot).push_back(inserted->second);
	Root::Current().Debugger().LogTagged("MaterialTexture",
		std::string("Uploaded embedded ") + TextureSlotName(slot) + " map: " + reference +
		" (" + std::to_string(image.getWidth()) + "x" + std::to_string(image.getHeight()) + ")");
}

Mesh::TextureSlot Mesh::SlotForTextureType(aiTextureType textureType) const
{
	if (textureType == aiTextureType_SPECULAR)
		return TextureSlot::Specular;
	if (textureType == aiTextureType_NORMALS || textureType == aiTextureType_NORMAL_CAMERA)
		return TextureSlot::Normal;
	if (textureType == aiTextureType_HEIGHT || textureType == aiTextureType_DISPLACEMENT)
		return TextureSlot::Height;
	if (textureType == aiTextureType_DIFFUSE_ROUGHNESS || textureType == aiTextureType_UNKNOWN)
		return TextureSlot::Roughness;
	return TextureSlot::Diffuse;
}

aiReturn Mesh::GetMaterialTexturePath(aiMaterial* mat, aiTextureType textureType, aiString& texturePath) const
{
	aiReturn result = mat->GetTexture(textureType, 0, &texturePath);
	if (result != AI_SUCCESS && textureType == aiTextureType_DIFFUSE)
		result = mat->GetTexture(aiTextureType_BASE_COLOR, 0, &texturePath);
	if (result != AI_SUCCESS && textureType == aiTextureType_HEIGHT)
		result = mat->GetTexture(aiTextureType_DISPLACEMENT, 0, &texturePath);
	if (result != AI_SUCCESS && textureType == aiTextureType_NORMALS)
		result = mat->GetTexture(aiTextureType_NORMAL_CAMERA, 0, &texturePath);
	// glTF stores metallic and roughness together in an UNKNOWN texture slot.
	if (result != AI_SUCCESS && textureType == aiTextureType_DIFFUSE_ROUGHNESS)
		result = mat->GetTexture(aiTextureType_UNKNOWN, 0, &texturePath);
	// Some FBX material translators expose Maya's roughness connection as a
	// shininess texture rather than the PBR diffuse-roughness type.
	if (result != AI_SUCCESS && textureType == aiTextureType_DIFFUSE_ROUGHNESS)
		result = mat->GetTexture(aiTextureType_SHININESS, 0, &texturePath);
	// Some FBX exporters put a single roughness map in the specular slot.
	// The material importer below moves that slot to roughness when no explicit
	// roughness/shininess texture exists.
	if (result != AI_SUCCESS && textureType == aiTextureType_DIFFUSE_ROUGHNESS && IsFbxSource())
		result = mat->GetTexture(aiTextureType_SPECULAR, 0, &texturePath);
	if (result != AI_SUCCESS && textureType == aiTextureType_DIFFUSE_ROUGHNESS && IsFbxSource())
		result = GetRawFbxRoughnessPath(mat, texturePath);
	return result;
}

void Mesh::LoadMaterialTextures(aiMaterial* mat, int subMeshIndex)
{
	if (subMeshIndex >= static_cast<int>(m_materialNames.size()))
	{
		m_materialNames.resize(static_cast<std::size_t>(subMeshIndex) + 1);
		m_colorTexturePaths.resize(static_cast<std::size_t>(subMeshIndex) + 1);
	}
	aiString diagnosticMaterialName;
	mat->Get(AI_MATKEY_NAME, diagnosticMaterialName);
	m_materialNames[subMeshIndex] = diagnosticMaterialName.C_Str();
	aiString diagnosticColorPath;
	if (mat->GetTexture(aiTextureType_DIFFUSE, 0, &diagnosticColorPath) != AI_SUCCESS)
		mat->GetTexture(aiTextureType_BASE_COLOR, 0, &diagnosticColorPath);
	m_colorTexturePaths[subMeshIndex] = diagnosticColorPath.length
		? diagnosticColorPath.C_Str() : "<none>";
	const auto texturePath = [mat](aiTextureType type)
	{
		aiString path;
		return mat->GetTexture(type, 0, &path) == AI_SUCCESS
			? std::string(path.C_Str()) : std::string("<none>");
	};
	aiString materialName;
	mat->Get(AI_MATKEY_NAME, materialName);
	aiString rawRoughness;
	const std::string rawRoughnessPath = IsFbxSource() &&
		GetRawFbxRoughnessPath(mat, rawRoughness) == AI_SUCCESS
		? std::string(rawRoughness.C_Str()) : std::string("<none>");
	const std::string source = m_sourcePath.empty() ? "<generated>" : m_sourcePath;
	Root::Current().Debugger().LogTagged(
		"MaterialTexture",
		"Inspect " + source + " submesh=" + std::to_string(subMeshIndex) +
		" material=\"" + std::string(materialName.C_Str()) +
		"\" diffuse=\"" + texturePath(aiTextureType_DIFFUSE) +
		"\" specular=\"" + texturePath(aiTextureType_SPECULAR) +
		"\" roughness=\"" + texturePath(aiTextureType_DIFFUSE_ROUGHNESS) +
		"\" unknown=\"" + texturePath(aiTextureType_UNKNOWN) +
		"\" shininess=\"" + texturePath(aiTextureType_SHININESS) +
		"\" normal=\"" + texturePath(aiTextureType_NORMALS) +
		"\" height=\"" + texturePath(aiTextureType_HEIGHT) +
		"\" rawSpecularRoughness=\"" + rawRoughnessPath);

	LoadTexture(mat, aiTextureType_DIFFUSE); // Fallback to BASE_COLOR.
	if (HasColorTexture(subMeshIndex) && subMeshIndex < static_cast<int>(m_materials.size()))
	{
		// Base-color maps already carry the authored surface color. Imported
		// diffuse values are often gray defaults, so only explicit editor
		// overrides should tint a textured surface.
		m_materials[subMeshIndex].baseColor.r = 1.0f;
		m_materials[subMeshIndex].baseColor.g = 1.0f;
		m_materials[subMeshIndex].baseColor.b = 1.0f;
	}

	aiString specularPath;
	const bool hasSpecular = mat->GetTexture(aiTextureType_SPECULAR, 0, &specularPath) == AI_SUCCESS;
	aiString roughnessPath;
	const bool hasExplicitRoughness =
		mat->GetTexture(aiTextureType_DIFFUSE_ROUGHNESS, 0, &roughnessPath) == AI_SUCCESS ||
		mat->GetTexture(aiTextureType_UNKNOWN, 0, &roughnessPath) == AI_SUCCESS ||
		mat->GetTexture(aiTextureType_SHININESS, 0, &roughnessPath) == AI_SUCCESS ||
		(IsFbxSource() && GetRawFbxRoughnessPath(mat, roughnessPath) == AI_SUCCESS);
	const bool specularSlotIsRoughness = IsFbxSource() && hasSpecular && !hasExplicitRoughness;
	if (!specularSlotIsRoughness)
		LoadTexture(mat, aiTextureType_SPECULAR);
	aiString normalPath;
	aiTextureType normalType = aiTextureType_NORMALS;
	bool hasNormalPath = mat->GetTexture(normalType, 0, &normalPath) == AI_SUCCESS;
	if (!hasNormalPath)
	{
		normalType = aiTextureType_NORMAL_CAMERA;
		hasNormalPath = mat->GetTexture(normalType, 0, &normalPath) == AI_SUCCESS;
	}
	const bool normalPathIsHeight = hasNormalPath && IsHeightMapPath(normalPath);
	if (hasNormalPath && !normalPathIsHeight)
		LoadTexture(mat, normalType, TextureSlot::Normal);
	else
		m_textureNormal.push_back(0);

	aiString heightPath;
	aiTextureType heightType = aiTextureType_HEIGHT;
	bool hasHeightPath = mat->GetTexture(heightType, 0, &heightPath) == AI_SUCCESS;
	if (!hasHeightPath)
	{
		heightType = aiTextureType_DISPLACEMENT;
		hasHeightPath = mat->GetTexture(heightType, 0, &heightPath) == AI_SUCCESS;
	}
	if (hasHeightPath)
		LoadTexture(mat, heightType, TextureSlot::Height);
	else if (normalPathIsHeight)
		LoadTexture(mat, normalType, TextureSlot::Height);
	else
		m_textureHeight.push_back(0);
	LoadTexture(mat, aiTextureType_DIFFUSE_ROUGHNESS);

	Root::Current().Debugger().LogTagged(
		"MaterialTexture",
		"Result " + source + " submesh=" + std::to_string(subMeshIndex) +
		" specularSlotIsRoughness=" + (specularSlotIsRoughness ? "true" : "false") +
		" loaded(color=" + (HasColorTexture(subMeshIndex) ? "true" : "false") +
		",specular=" + (HasSpecularTexture(subMeshIndex) ? "true" : "false") +
		",normal=" + (HasNormalTexture(subMeshIndex) ? "true" : "false") +
		",height=" + (HasHeightTexture(subMeshIndex) ? "true" : "false") +
		",roughness=" + (HasRoughnessTexture(subMeshIndex) ? "true" : "false") + ")");
}

void Mesh::LoadTexture(aiMaterial* mat, aiTextureType textureType)
{
	LoadTexture(mat, textureType, SlotForTextureType(textureType));
}

void Mesh::LoadTexture(aiMaterial* mat, aiTextureType textureType, TextureSlot slot)
{
	m_staticDrawBatchesDirty = true;
	aiString texturePath;
	const aiReturn result = GetMaterialTexturePath(mat, textureType, texturePath);

	if (result != AI_SUCCESS || texturePath.length == 0)
	{
		TexturesForSlot(slot).push_back(0);
		Root::Current().Debugger().LogTagged(
			"MaterialTexture", std::string("No ") + TextureSlotName(slot) + " map referenced");
		return;
	}

	const aiTexture* embeddedTexture = m_scene ? m_scene->GetEmbeddedTexture(texturePath.C_Str()) : nullptr;
	if (embeddedTexture && embeddedTexture->pcData && embeddedTexture->mHeight == 0)
	{
		LoadTextureMemory(slot, embeddedTexture, texturePath.C_Str());
		return;
	}

	if (texturePath.C_Str()[0] == '*')
	{
		TexturesForSlot(slot).push_back(0);
		Root::Current().Debugger().LogTagged(
			"MaterialTexture",
			std::string("Could not load embedded ") + TextureSlotName(slot) + " map: " + texturePath.C_Str());
		return;
	}

	const std::filesystem::path resolvedPath = ResolveTextureOverridePath(
		m_sourcePath, std::filesystem::path(texturePath.C_Str()));
	if (resolvedPath.empty() || !std::filesystem::exists(resolvedPath))
	{
		TexturesForSlot(slot).push_back(0);
		Root::Current().Debugger().LogTagged(
			"MaterialTexture",
			std::string("Missing ") + TextureSlotName(slot) + " map: " + resolvedPath.string());
		return;
	}

	LoadTextureFile(slot, resolvedPath);
}

SubMeshMaterial Mesh::s_defaultMaterial = {
	glm::vec4(0.3f, 0.7f, 0.1f, 8.0f),
	glm::vec3(0.2f, 0.2f, 0.2f),
	glm::vec3(1.0f, 1.0f, 1.0f),
	glm::vec3(-1.0f, -1.0f, -1.0f)
};

void Mesh::Bind(int index)
{
	glBindVertexArray(m_vao[0]);
	glActiveTexture(GL_TEXTURE0);
	if (index < static_cast<int>(m_textureColor.size()) && m_textureColor[index] != 0 && ColorTextureEnabled(index))
		glBindTexture(GL_TEXTURE_2D, m_textureColor[index]);

	glActiveTexture(GL_TEXTURE1);
	if (index < static_cast<int>(m_textureSpecular.size()) && m_textureSpecular[index] != 0 && SpecularTextureEnabled(index))
		glBindTexture(GL_TEXTURE_2D, m_textureSpecular[index]);

	glActiveTexture(GL_TEXTURE2);
	if (index < static_cast<int>(m_textureNormal.size()) && m_textureNormal[index] != 0 && NormalTextureEnabled(index))
		glBindTexture(GL_TEXTURE_2D, m_textureNormal[index]);

	glActiveTexture(GL_TEXTURE3);
	if (index < static_cast<int>(m_textureRoughness.size()) && m_textureRoughness[index] != 0 && RoughnessTextureEnabled(index))
		glBindTexture(GL_TEXTURE_2D, m_textureRoughness[index]);

	glActiveTexture(GL_TEXTURE0 + 13);
	if (index < static_cast<int>(m_textureHeight.size()) && m_textureHeight[index] != 0 && HeightTextureEnabled(index))
		glBindTexture(GL_TEXTURE_2D, m_textureHeight[index]);
	glActiveTexture(GL_TEXTURE0);
}

void Mesh::UnBind()
{
	glBindVertexArray(0);
	glActiveTexture(GL_TEXTURE2);
	glBindTexture(GL_TEXTURE_2D, 0);
	glActiveTexture(GL_TEXTURE3);
	glBindTexture(GL_TEXTURE_2D, 0);
	glActiveTexture(GL_TEXTURE0 + 13);
	glBindTexture(GL_TEXTURE_2D, 0);
	glActiveTexture(GL_TEXTURE1);
	glBindTexture(GL_TEXTURE_2D, 0);
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, 0);
}

uint32_t Mesh::FacesSize(int index) const
{
	if (index < 0 || index >= static_cast<int>(m_facesSize.size()))
		return 0;
	return static_cast<uint32_t>(m_facesSize[index]);
}




