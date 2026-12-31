#include "Engine/Core/ProjectStateFormat.h"

#include "Engine/Core/Entity.h"
#include "Engine/Core/FileSystem.h"
#include "Engine/Core/Root.h"
#include "Engine/Core/SceneManager.h"
#include "Engine/Core/ProjectStateData.h"
#include "Engine/Core/ProjectManager.h"
#include "Engine/Core/EntityStateMachine.h"
#include "Engine/Core/Controller.h"

#include <glm/glm.hpp>
#include <algorithm>

namespace ProjectStateFormat {
	void AppendColliderDimensions(std::string& contents, const ColliderDimensions& dimensions)
	{
		for (float value : {dimensions.boxSize.x, dimensions.boxSize.y, dimensions.boxSize.z,
			dimensions.sphereRadius, dimensions.capsuleRadius, dimensions.capsuleHeight})
			contents += ";" + std::to_string(value);
	}

	ColliderDimensions ReadColliderDimensions(const std::vector<std::string>& fields, std::size_t offset)
	{
		const auto number = [&](std::size_t index)
		{
			try { return std::stof(fields.at(offset + index)); }
			catch (...) { return 0.0f; }
		};
		return ColliderDimensions{{number(0), number(1), number(2)}, number(3), number(4), number(5)}.Sanitized();
	}

	void AppendColliderOffset(std::string& contents, const glm::vec3& offset)
	{
		for (float value : {offset.x, offset.y, offset.z})
			contents += ";" + std::to_string(value);
	}

	glm::vec3 ReadColliderOffset(const std::vector<std::string>& fields, std::size_t offset)
	{
		try
		{
			return {std::stof(fields.at(offset)), std::stof(fields.at(offset + 1)), std::stof(fields.at(offset + 2))};
		}
		catch (...) { return glm::vec3(0.0f); }
	}

	namespace {
		bool IsRelativeToParent(const std::filesystem::path& relativePath)
		{
			auto it = relativePath.begin();
			if (it == relativePath.end())
			{
				return false;
			}
			return *it == std::filesystem::path("..");
		}

		std::filesystem::path AssetsRoot()
		{
			if (Root::HasCurrent())
			{
				const std::filesystem::path projectPath = Root::Current().Projects().CurrentProjectPath();
				if (!projectPath.empty())
					return projectPath.parent_path() / "assets";
			}
#ifdef AQUANACT_GAME
			return Root::Current().FileSystemRef().ExecutableDirectory() / "assets";
#else
#ifdef AQUANACT_SOURCE_ROOT
			return std::filesystem::path(AQUANACT_SOURCE_ROOT) / "projects" / "project" / "assets";
#else
			return Root::Current().FileSystemRef().ExecutableDirectory() / "assets";
#endif
#endif
		}

		std::filesystem::path ModelsRoot() { return AssetsRoot() / "models"; }
		std::filesystem::path TexturesRoot() { return AssetsRoot() / "textures"; }
		std::filesystem::path ProjectsRoot() { return AssetsRoot() / "projects"; }
	}

	std::string EscapeField(const std::string& value)
	{
		std::string escaped;
		escaped.reserve(value.size());
		for (char ch : value)
		{
			if (ch == '\\' || ch == ';') escaped.push_back('\\');
			escaped.push_back(ch);
		}
		return escaped;
	}

	std::string UnescapeField(const std::string& value)
	{
		std::string unescaped;
		unescaped.reserve(value.size());
		bool escapeNext = false;
		for (char ch : value)
		{
			if (escapeNext) { unescaped.push_back(ch); escapeNext = false; }
			else if (ch == '\\') { escapeNext = true; }
			else { unescaped.push_back(ch); }
		}
		return unescaped;
	}

	std::vector<std::string> SplitFields(const std::string& line)
	{
		std::vector<std::string> fields;
		std::string current;
		bool escapeNext = false;
		for (char ch : line)
		{
			if (escapeNext) { current.push_back(ch); escapeNext = false; }
			else if (ch == '\\') { escapeNext = true; }
			else if (ch == ';') { fields.push_back(current); current.clear(); }
			else { current.push_back(ch); }
		}
		fields.push_back(current);
		return fields;
	}

	std::string HexEncode(const char* data, std::size_t size)
	{
		static constexpr char digits[] = "0123456789ABCDEF";
		std::string encoded;
		encoded.reserve(size * 2);
		for (std::size_t i = 0; i < size; ++i)
		{
			const unsigned char byte = static_cast<unsigned char>(data[i]);
			encoded.push_back(digits[(byte >> 4) & 0xF]);
			encoded.push_back(digits[byte & 0xF]);
		}
		return encoded;
	}

	std::string HexDecode(const std::string& text)
	{
		auto hexValue = [](char ch) -> int
		{
			if (ch >= '0' && ch <= '9') return ch - '0';
			if (ch >= 'A' && ch <= 'F') return 10 + (ch - 'A');
			if (ch >= 'a' && ch <= 'f') return 10 + (ch - 'a');
			return -1;
		};
		std::string decoded;
		if (text.size() % 2 != 0) return decoded;
		decoded.reserve(text.size() / 2);
		for (std::size_t i = 0; i < text.size(); i += 2)
		{
			const int hi = hexValue(text[i]);
			const int lo = hexValue(text[i + 1]);
			if (hi < 0 || lo < 0) return {};
			decoded.push_back(static_cast<char>((hi << 4) | lo));
		}
		return decoded;
	}

	std::filesystem::path MakePortableSourcePath(const std::filesystem::path& projectPath, const std::filesystem::path& sourcePath)
	{
		if (sourcePath.empty()) return {};
		if (!Root::Current().FileSystemRef().Exists(sourcePath)) return sourcePath;
		const std::filesystem::path projectDir = projectPath.parent_path();
		std::error_code ec;
		const std::filesystem::path projectRelative = Root::Current().FileSystemRef().Relative(sourcePath, projectDir, ec);
		if (!ec && !projectRelative.empty() && !IsRelativeToParent(projectRelative)) return projectRelative;
		const std::filesystem::path assetsRelative = Root::Current().FileSystemRef().Relative(sourcePath, AssetsRoot(), ec);
		if (!ec && !assetsRelative.empty() && !IsRelativeToParent(assetsRelative)) return assetsRelative;
		return sourcePath;
	}

	std::filesystem::path ResolveSourcePath(const std::filesystem::path& projectPath, const std::filesystem::path& sourcePath)
	{
		if (sourcePath.empty()) return {};
		if (Root::Current().FileSystemRef().Exists(sourcePath)) return sourcePath;
		std::string normalized = sourcePath.generic_string();
		std::replace(normalized.begin(), normalized.end(), '\\', '/');
		const std::filesystem::path portableSource(normalized);
		if (Root::Current().FileSystemRef().Exists(portableSource)) return portableSource;
		// Projects created by older builds may contain an absolute development
		// path such as C:/dev/Aquanact/assets/models/foo.fbx.  Preserve the
		// assets-relative suffix when loading a packaged game.
		const std::filesystem::path projectDir = projectPath.parent_path();
		const std::filesystem::path projectRelative = projectDir / portableSource;
		if (Root::Current().FileSystemRef().Exists(projectRelative)) return projectRelative;
		const std::string assetsMarker = "/assets/";
		std::size_t assetsPos = normalized.find(assetsMarker);
		std::size_t suffixPos = assetsPos == std::string::npos ? std::string::npos : assetsPos + assetsMarker.size();
		if (normalized.rfind("assets/", 0) == 0) suffixPos = std::string("assets/").size();
		if (suffixPos != std::string::npos)
		{
			const std::filesystem::path suffix(normalized.substr(suffixPos));
			const std::filesystem::path projectAsset = projectDir / "assets" / suffix;
			if (Root::Current().FileSystemRef().Exists(projectAsset)) return projectAsset;
			const std::filesystem::path remapped = AssetsRoot() / suffix;
			if (Root::Current().FileSystemRef().Exists(remapped)) return remapped;
		}
		const std::filesystem::path projectAssetsRelative = projectDir / "assets" / portableSource;
		if (Root::Current().FileSystemRef().Exists(projectAssetsRelative)) return projectAssetsRelative;
		const std::filesystem::path assetsRelative = AssetsRoot() / portableSource;
		if (Root::Current().FileSystemRef().Exists(assetsRelative)) return assetsRelative;
		const std::filesystem::path searchRoots[] = {
			projectDir / "assets" / "models", projectDir / "assets" / "textures",
			projectDir / "assets" / "projects", ModelsRoot(), TexturesRoot(), ProjectsRoot() };
		for (const auto& searchRoot : searchRoots)
		{
			if (!Root::Current().FileSystemRef().Exists(searchRoot) || !Root::Current().FileSystemRef().IsDirectory(searchRoot)) continue;
			for (const auto& entry : Root::Current().FileSystemRef().ReadDirectoryRecursive(searchRoot))
			{
				if (!entry.is_regular_file()) continue;
				if (entry.path().filename() == portableSource.filename()) return entry.path();
			}
		}
		return projectRelative;
	}

	void AppendLevelState(std::string& contents, const std::filesystem::path& projectPath, const SceneManager& SceneManager)
	{
		const auto& levels = SceneManager.Levels();
		if (levels.empty())
		{
			contents += "Scene;Default;1\n";
			return;
		}
		for (const auto& Scene : levels)
		{
			if (!Scene) continue;
			contents += "Scene;";
			contents += EscapeField(Scene->Name());
			contents += ";";
			contents += (SceneManager.ActiveLevel() == Scene.get()) ? "1" : "0";
			contents += ";";
			contents += SceneManager.SceneKindFor(Scene->Name()) == SceneManager::SceneKind::Cutscene ? "cutscene" : "Scene";
			contents += ";";
			contents += SceneManager.IsMainMenuScene(Scene->Name()) ? "1" : "0";
			contents += ";" + EscapeField(Scene->MusicPath());
			contents += ";" + std::to_string(Scene->MusicVolume());
			contents += "\n";
			for (const auto& object : Scene->Objects())
			{
				if (!object) continue;
				const glm::vec3 position = object->Position();
				const glm::vec3 rotation = object->Rotation();
				const glm::vec3 scale = object->Scale();
				const std::filesystem::path portableSourcePath = MakePortableSourcePath(projectPath, object->SourcePath());
				contents += "object;";
				contents += EscapeField(portableSourcePath.string());
				contents += ";";
				contents += std::to_string(position.x) + ";" + std::to_string(position.y) + ";" + std::to_string(position.z) + ";";
				contents += std::to_string(rotation.x) + ";" + std::to_string(rotation.y) + ";" + std::to_string(rotation.z) + ";";
				contents += std::to_string(scale.x) + ";" + std::to_string(scale.y) + ";" + std::to_string(scale.z) + ";";
				contents += std::to_string(object->Id()) + ";";
				contents += (object->BlocksCollision() ? "1;" : "0;");
				contents += (object->IgnoreCameraCollision() ? "1;" : "0;");
				contents += (object->ShowPhysicsBoundingBox() ? "1;" : "0;");
				const int colliderShape = static_cast<int>(object->GetPhysicsColliderShape());
				contents += std::to_string(colliderShape) + ";";
				contents += object->BlocksCameraView() ? "1;" : "0;";
				contents += EscapeField(object->Name()) + ";";
				contents += object->IsRigidBody() ? "1" : "0";
				if (Scene->IsGameManagerEntity(*object))
					contents += ";gamemanager;1";
				contents += ";rigidbodypreset;" + std::to_string(static_cast<int>(object->GetRigidBodyPreset()));
				contents += ";rollingpreset;" + std::to_string(static_cast<int>(object->GetRollingPreset()));
				contents += ";basecollider;" + std::to_string(object->UseBaseMeshCollider() ? 1 : 0);
				// Legacy submesh records default to the mesh owner. An explicit
				// zero preserves a submesh moved to the root of the scene.
				if (object->Parent() != object->SubmeshMeshOwner())
					contents += ";parent;" + std::to_string(object->Parent() ? object->Parent()->Id() : 0);
				contents += ";capsuleradius;" + std::to_string(object->CapsuleRadiusOverride());
				contents += ";sphereradius;" + std::to_string(object->SphereRadiusOverride());
				const ColliderDimensions& dimensions = object->DefaultColliderDimensions();
				if (dimensions != ColliderDimensions{})
				{
					contents += ";colliderdimensions";
					AppendColliderDimensions(contents, dimensions);
				}
				if (object->ColliderPositionOffset() != glm::vec3(0.0f))
				{
					contents += ";collideroffset";
					AppendColliderOffset(contents, object->ColliderPositionOffset());
				}
				const auto& submeshSettings = object->GetSubmeshColliderSettings();
				const bool saveOffsets = std::any_of(submeshSettings.begin(), submeshSettings.end(),
					[](const auto& setting) { return setting.positionOffset != glm::vec3(0.0f); });
				const bool saveDimensions = saveOffsets || std::any_of(submeshSettings.begin(), submeshSettings.end(),
					[](const auto& setting) { return setting.dimensions != ColliderDimensions{}; });
				contents += (saveOffsets ? ";submeshcolliders3;" : saveDimensions ? ";submeshcolliders2;" : ";submeshcolliders;")
					+ std::to_string(submeshSettings.size());
				for (std::size_t submeshIndex = 0; submeshIndex < submeshSettings.size(); ++submeshIndex)
				{
					const auto& setting = submeshSettings[submeshIndex];
					contents += ";" + std::to_string(setting.enabled ? 1 : 0)
						+ ";" + std::to_string(static_cast<int>(setting.shape))
						+ ";" + std::to_string(setting.useEntityDefaultShape ? 1 : 0)
						+ ";" + EscapeField(object->GetMesh()->SubMeshName(static_cast<int>(submeshIndex)));
					if (saveDimensions)
						AppendColliderDimensions(contents, setting.dimensions);
					if (saveOffsets)
						AppendColliderOffset(contents, setting.positionOffset);
				}
				if (Mesh* mesh = object->GetMesh())
				{
					contents += ";submeshmaterials;" + std::to_string(mesh->NumBuffers());
					for (int submeshIndex = 0; submeshIndex < mesh->NumBuffers(); ++submeshIndex)
					{
						const SubMeshMaterial& material = mesh->GetMaterial(submeshIndex);
						contents += ";" + std::to_string(material.emissiveEnabled ? 1 : 0)
							+ ";" + std::to_string(material.emissiveColor.x)
							+ ";" + std::to_string(material.emissiveColor.y)
							+ ";" + std::to_string(material.emissiveColor.z)
							+ ";" + std::to_string(material.emissiveBlendFactor)
							+ ";" + std::to_string(mesh->CastsShadow(submeshIndex) ? 1 : 0)
							+ ";" + std::to_string(mesh->ColorTextureEnabled(submeshIndex) ? 1 : 0)
							+ ";" + std::to_string(mesh->SpecularTextureEnabled(submeshIndex) ? 1 : 0)
							+ ";" + std::to_string(mesh->NormalTextureEnabled(submeshIndex) ? 1 : 0)
							+ ";" + std::to_string(mesh->RoughnessTextureEnabled(submeshIndex) ? 1 : 0)
							+ ";" + std::to_string(mesh->HeightTextureEnabled(submeshIndex) ? 1 : 0)
							+ ";" + EscapeField(mesh->SubMeshName(submeshIndex));
					}
					contents += ";submeshtexturepaths;" + std::to_string(mesh->NumBuffers());
					for (int submeshIndex = 0; submeshIndex < mesh->NumBuffers(); ++submeshIndex)
					{
						contents += ";" + EscapeField(mesh->SubMeshName(submeshIndex))
							+ ";" + EscapeField(mesh->ColorTextureOverridePath(submeshIndex))
							+ ";" + EscapeField(mesh->RoughnessTextureOverridePath(submeshIndex));
					}
					contents += ";submeshroughnessvalues;" + std::to_string(mesh->NumBuffers());
					for (int submeshIndex = 0; submeshIndex < mesh->NumBuffers(); ++submeshIndex)
						contents += ";" + EscapeField(mesh->SubMeshName(submeshIndex))
							+ ";" + std::to_string(mesh->RoughnessValue(submeshIndex));
					std::size_t baseColorOverrideCount = 0;
					for (int submeshIndex = 0; submeshIndex < mesh->NumBuffers(); ++submeshIndex)
					{
						if (mesh->HasBaseColorOverride(submeshIndex))
							++baseColorOverrideCount;
					}
					contents += ";submeshbasecoloroverrides;" + std::to_string(baseColorOverrideCount);
					for (int submeshIndex = 0; submeshIndex < mesh->NumBuffers(); ++submeshIndex)
					{
						if (!mesh->HasBaseColorOverride(submeshIndex))
							continue;
						const glm::vec4& color = mesh->GetMaterial(submeshIndex).baseColor;
						contents += ";" + EscapeField(mesh->SubMeshName(submeshIndex))
							+ ";" + std::to_string(color.r)
							+ ";" + std::to_string(color.g)
							+ ";" + std::to_string(color.b)
							+ ";" + std::to_string(color.a);
					}
				}
				if (object->IsSubmeshComponentOwner())
					contents += ";submeshcomponent;"
						+ std::to_string(object->SubmeshComponentParentId())
						+ ";" + std::to_string(object->SubmeshComponentIndex());
				if (object->HasSubmeshTransform())
					contents += ";localtransform";
				if (!object->SkeletalSockets().empty())
				{
					contents += ";skeletalsocketsv3;" + std::to_string(object->SkeletalSockets().size());
					for (const SkeletalMeshSocket& socket : object->SkeletalSockets())
					{
						contents += ";" + EscapeField(socket.name)
							+ ";" + EscapeField(socket.boneName)
							+ ";" + std::to_string(socket.localPosition.x)
							+ ";" + std::to_string(socket.localPosition.y)
							+ ";" + std::to_string(socket.localPosition.z)
							+ ";" + std::to_string(socket.localRotation.x)
							+ ";" + std::to_string(socket.localRotation.y)
							+ ";" + std::to_string(socket.localRotation.z)
							+ ";" + std::to_string(socket.worldPosition.x)
							+ ";" + std::to_string(socket.worldPosition.y)
							+ ";" + std::to_string(socket.worldPosition.z)
							+ ";" + std::to_string(socket.worldRotation.x)
							+ ";" + std::to_string(socket.worldRotation.y)
							+ ";" + std::to_string(socket.worldRotation.z)
							+ ";" + EscapeField(socket.previewAssetPath);
						contents += ";" + std::to_string(socket.previewPickupEntityId);
						contents += ";" + std::to_string(socket.gizmoEnabled ? 1 : 0)
							+ ";" + std::to_string(socket.worldSpace ? 1 : 0)
							+ ";" + std::to_string(socket.rotationGizmoEnabled ? 1 : 0);
					}
				}
				contents += "\n";
			}
			for (const auto& collider : Scene->LevelColliders())
			{
				if (!collider) continue;
				const glm::vec3 position = collider->Position();
				const glm::vec3 rotation = collider->Rotation();
				const glm::vec3 scale = collider->Scale();
				contents += "levelcollider;" + EscapeField(collider->Name()) + ";"
					+ std::to_string(static_cast<int>(collider->Shape())) + ";"
					+ std::to_string(position.x) + ";" + std::to_string(position.y) + ";" + std::to_string(position.z) + ";"
					+ std::to_string(rotation.x) + ";" + std::to_string(rotation.y) + ";" + std::to_string(rotation.z) + ";"
					+ std::to_string(scale.x) + ";" + std::to_string(scale.y) + ";" + std::to_string(scale.z) + ";"
					+ std::to_string(collider->Radius()) + ";" + std::to_string(collider->Height()) + ";"
					+ std::to_string(collider->Layer()) + ";" + std::to_string(collider->Mask()) + ";"
					+ (collider->IsTrigger() ? "1;" : "0;")
					+ (collider->DebugVisible() ? "1\n" : "0\n");
			}
		}
	}
}



