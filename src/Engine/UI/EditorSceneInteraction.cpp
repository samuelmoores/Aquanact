#include "Engine/UI/EditorSceneInteraction.h"
#include "Engine/UI/CameraPathCreator.h"

#include "Engine/Core/Debug.h"
#include "Engine/Core/Entity.h"
#include "Engine/Core/EngineCamera.h"
#include "Engine/Core/LightingManager.h"
#include "Engine/Core/Mesh.h"
#include "Engine/Core/RenderManager.h"
#include "Engine/Core/Root.h"
#include "Engine/Core/Scene.h"
#include "Engine/Core/SceneManager.h"
#include "Engine/Core/LevelCollider.h"
#include "Engine/Core/PhysicsWorld.h"
#include "Engine/Core/ProjectManager.h"

#ifdef AQUANACT_EDITOR
#include "ImGuizmo.h"
#include <glm/gtc/type_ptr.hpp>
#ifndef GLM_ENABLE_EXPERIMENTAL
#define GLM_ENABLE_EXPERIMENTAL
#endif
#include <glm/gtx/euler_angles.hpp>
#include <glm/gtx/matrix_decompose.hpp>
#include <glm/gtx/quaternion.hpp>
#endif

#include <glm/gtc/matrix_inverse.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <tuple>

#ifdef AQUANACT_EDITOR
namespace
{
	enum class RotationOrder { YXZ, ZYX };

	bool ReadGizmoBasis(const glm::mat4& matrix, glm::mat4& orientation, glm::vec3& scale)
	{
		for (int axis = 0; axis < 3; ++axis)
		{
			scale[axis] = glm::length(glm::vec3(matrix[axis]));
			if (!std::isfinite(scale[axis]) || scale[axis] < 1e-8f)
				return false;
			orientation[axis] = glm::vec4(glm::vec3(matrix[axis]) / scale[axis], 0.0f);
		}
		return true;
	}

	glm::vec3 RotationNear(const glm::mat4& orientation, glm::vec3 previous, RotationOrder order)
	{
		glm::vec3 angles;
		glm::vec3 alternate;
		const float pi = glm::pi<float>();
		if (order == RotationOrder::YXZ)
		{
			if (glm::length(glm::vec2(orientation[2].x, orientation[2].z)) < 1e-6f)
			{
				// At vertical pitch, yaw and roll are coupled. Keep the prior roll.
				const glm::mat4 unrolled = orientation * glm::eulerAngleZ(-previous.z);
				angles = {std::copysign(pi * 0.5f, -orientation[2].y),
					std::atan2(-unrolled[0].z, unrolled[0].x), previous.z};
			}
			else
				glm::extractEulerAngleYXZ(orientation, angles.y, angles.x, angles.z);
			alternate = {pi - angles.x, angles.y + pi, angles.z + pi};
		}
		else
		{
			if (glm::length(glm::vec2(orientation[0].x, orientation[0].y)) < 1e-6f)
			{
				const glm::mat4 unrolled = orientation * glm::eulerAngleX(-previous.x);
				angles = {previous.x, std::copysign(pi * 0.5f, -orientation[0].z),
					std::atan2(-unrolled[1].x, unrolled[1].y)};
			}
			else
				glm::extractEulerAngleZYX(orientation, angles.z, angles.y, angles.x);
			alternate = {angles.x + pi, pi - angles.y, angles.z + pi};
		}

		// Both branches describe the same orientation. Use the one closest to
		// the displayed angles and allow a drag to cross the +/-180 degree seam.
		for (int axis = 0; axis < 3; ++axis)
		{
			angles[axis] = previous[axis] + std::remainder(angles[axis] - previous[axis], 2.0f * pi);
			alternate[axis] = previous[axis] + std::remainder(alternate[axis] - previous[axis], 2.0f * pi);
		}
		const glm::vec3 firstDelta = angles - previous;
		const glm::vec3 secondDelta = alternate - previous;
		return glm::dot(firstDelta, firstDelta) <= glm::dot(secondDelta, secondDelta) ? angles : alternate;
	}

	bool ReadParentFrame(const glm::mat4& matrix, glm::mat4& orientation, glm::mat4& worldToParent)
	{
		glm::vec3 scale, translation, skew;
		glm::vec4 perspective;
		glm::quat rotation;
		if (!glm::decompose(matrix, scale, rotation, translation, skew, perspective))
			return false;
		orientation = glm::mat4_cast(glm::normalize(rotation));
		worldToParent = glm::inverse(matrix);
		return true;
	}

	glm::vec3 GizmoScale(glm::vec3 scale)
	{
		// ImGuizmo needs a nonzero basis. Keep signs separately when applying edits.
		return glm::max(glm::abs(scale), glm::vec3(0.001f));
	}

	glm::vec3 ApplyGizmoScale(glm::vec3 previous, glm::vec3 magnitude)
	{
		for (int axis = 0; axis < 3; ++axis)
			if (std::abs(magnitude[axis] - GizmoScale(previous)[axis]) > 1e-5f * std::max(1.0f, magnitude[axis]))
				previous[axis] = std::copysign(magnitude[axis], previous[axis]);
		return previous;
	}

	bool OrientationChanged(const glm::mat4& before, const glm::mat4& after)
	{
		for (int axis = 0; axis < 3; ++axis)
			if (glm::distance(glm::vec3(before[axis]), glm::vec3(after[axis])) > 1e-6f)
				return true;
		return false;
	}
}
#endif

bool EditorSceneInteraction::BuildWorldRay(
	const Camera& camera,
	const ImVec2& mousePosition,
	const ImVec2& displaySize,
	glm::vec3& origin,
	glm::vec3& direction)
{
	if (displaySize.x <= 0.0f || displaySize.y <= 0.0f ||
		mousePosition.x < 0.0f || mousePosition.y < 0.0f ||
		mousePosition.x > displaySize.x || mousePosition.y > displaySize.y)
	{
		return false;
	}

	const double ndcX = (static_cast<double>(mousePosition.x) / displaySize.x) * 2.0 - 1.0;
	const double ndcY = 1.0 - (static_cast<double>(mousePosition.y) / displaySize.y) * 2.0;
	const glm::dmat4 inverseViewProjection = glm::inverse(
		glm::dmat4(camera.GetProjectionMatrix()) * glm::dmat4(camera.GetViewMatrix()));
	const glm::dvec4 nearPoint = inverseViewProjection * glm::dvec4(ndcX, ndcY, -1.0, 1.0);
	// A second point inside the frustum gives the same ray direction without
	// the loss of precision from unprojecting at a very distant far plane.
	const glm::dvec4 middlePoint = inverseViewProjection * glm::dvec4(ndcX, ndcY, 0.0, 1.0);
	if (std::abs(nearPoint.w) <= 1e-12 || std::abs(middlePoint.w) <= 1e-12)
		return false;

	const glm::dvec3 nearWorld = glm::dvec3(nearPoint) / nearPoint.w;
	const glm::dvec3 ray = glm::dvec3(middlePoint) / middlePoint.w - nearWorld;
	const double rayLength = glm::length(ray);
	if (!std::isfinite(rayLength) || rayLength <= 1e-12)
		return false;

	origin = glm::vec3(nearWorld);
	direction = glm::vec3(ray / rayLength);
	return true;
}

bool EditorSceneInteraction::IsEditorWindowCapturingMouse()
{
	// ImGuizmo can request WantCaptureMouse for the following frame. Check
	// actual ImGui ownership here and check gizmo handles separately.
	return ImGui::IsWindowHovered(ImGuiHoveredFlags_AnyWindow | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem)
		|| ImGui::IsAnyItemActive()
		|| ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup);
}

Entity* EditorSceneInteraction::FindSelectedEntity(const EngineGuiFrameContext& context)
{
	if (!context.sceneManager || !context.selection)
		return nullptr;
	Scene* activeScene = context.sceneManager->ActiveLevel();
	if (!activeScene || context.selection->entityId == 0)
		return nullptr;
	for (const auto& object : activeScene->Objects())
	{
		if (object && object->Id() == context.selection->entityId)
			return object.get();
	}
	return nullptr;
}

namespace
{
	bool FocusBounds(Entity* entity, int submeshIndex, glm::vec3& minimum, glm::vec3& maximum)
	{
		const Mesh* mesh = entity->GetMesh();
		if (!mesh || mesh->NumBuffers() == 0)
		{
			const glm::vec3 center = entity->WorldCenterPosition();
			minimum = center - glm::vec3(10.0f);
			maximum = center + glm::vec3(10.0f);
			return true;
		}
		if (submeshIndex >= mesh->NumBuffers())
			return false;

		minimum = glm::vec3(std::numeric_limits<float>::max());
		maximum = glm::vec3(std::numeric_limits<float>::lowest());
		const glm::mat4 model = entity->BuildModelMatrix();
		const int first = submeshIndex >= 0 ? submeshIndex : 0;
		const int end = submeshIndex >= 0 ? submeshIndex + 1 : mesh->NumBuffers();
		for (int index = first; index < end; ++index)
		{
			const glm::mat4 partModel = entity->BuildSubmeshModelMatrix(index, model);
			const glm::vec3 localMin = mesh->SubMeshMinBounds(index);
			const glm::vec3 localMax = mesh->SubMeshMaxBounds(index);
			for (int corner = 0; corner < 8; ++corner)
			{
				const glm::vec3 local((corner & 1) ? localMax.x : localMin.x,
					(corner & 2) ? localMax.y : localMin.y, (corner & 4) ? localMax.z : localMin.z);
				const glm::vec3 world = glm::vec3(partModel * glm::vec4(local, 1.0f));
				minimum = glm::min(minimum, world);
				maximum = glm::max(maximum, world);
			}
		}
		return true;
	}

	struct FocusMesh
	{
		const Mesh* mesh;
		glm::mat4 worldToMesh;
		int index;

		bool RayInBounds(const glm::vec3& origin, const glm::vec3& direction, float limit,
			glm::vec3& localOrigin, glm::vec3& localDirection) const
		{
			localOrigin = glm::vec3(worldToMesh * glm::vec4(origin, 1.0f));
			localDirection = glm::mat3(worldToMesh) * direction;
			float hitDistance = 0.0f;
			return mesh->RayHit(localOrigin, localDirection, hitDistance, index) && hitDistance < limit;
		}
	};

	class FocusVisibility
	{
	public:
		FocusVisibility(const Scene& scene, const Entity& selection, int selectedPart)
		{
			for (const auto& object : scene.Objects())
			{
				const Mesh* mesh = object ? object->GetMesh() : nullptr;
				if (!mesh || !object->GetShader() || mesh->Faces().empty())
					continue;
				const glm::mat4 model = object->BuildModelMatrix();
				const int partCount = mesh->NumBuffers();
				// Keep parts separate so another part of the same imported model
				// can occlude the selected one, and moved parts use their own poses.
				for (int index = partCount > 0 ? 0 : -1; index < partCount; ++index)
				{
					const glm::mat4 partModel = object->BuildSubmeshModelMatrix(index, model);
					const float determinant = glm::determinant(glm::mat3(partModel));
					if (!std::isfinite(determinant) || determinant == 0.0f)
						continue;
					auto& list = object.get() == &selection && (selectedPart < 0 || selectedPart == index)
						? m_selection : m_blockers;
					list.push_back({mesh, glm::inverse(partModel), index});
				}
			}
		}

		enum class Sample { VisibleSurface, HiddenSurface, ClearSpace, BlockedSpace };

		Sample TraceSample(const glm::vec3& position, const glm::vec3& point, float selectionDepth) const
		{
			const glm::vec3 offset = point - position;
			const float distance = glm::length(offset);
			if (distance <= 1e-4f)
				return Sample::ClearSpace;
			const glm::vec3 direction = offset / distance;

			// Count visible geometry, not just clear rays through empty space
			// inside the selection's bounding box.
			const float limit = distance + selectionDepth;
			float surface = limit;
			for (const auto& part : m_selection)
			{
				glm::vec3 origin, ray;
				float hitDistance = 0.0f;
				if (part.RayInBounds(position, direction, surface, origin, ray)
					&& part.mesh->IntersectsTriangles(origin, ray, hitDistance, part.index))
					surface = std::min(surface, hitDistance);
			}
			if (surface < limit)
			{
				const float tolerance = std::min(0.01f, surface * 1e-3f);
				return IsBlocked(position, direction, surface - tolerance)
					? Sample::HiddenSurface : Sample::VisibleSurface;
			}

			// A meshless entity or a thin mesh can have no surface at a sample.
			return IsBlocked(position, direction, distance) ? Sample::BlockedSpace : Sample::ClearSpace;
		}

	private:
		bool IsBlocked(const glm::vec3& position, const glm::vec3& direction, float limit) const
		{
			for (const auto& part : m_blockers)
			{
				glm::vec3 origin, ray;
				if (part.RayInBounds(position, direction, limit, origin, ray)
					&& part.mesh->HasTriangleBefore(origin, ray, limit, part.index))
					return true;
			}
			return false;
		}

		std::vector<FocusMesh> m_selection;
		std::vector<FocusMesh> m_blockers;
	};
}

bool EditorSceneInteraction::FocusSelectedEntity(const EngineGuiFrameContext& context)
{
	Entity* entity = FindSelectedEntity(context);
	if (!entity)
		return false;

	int submeshIndex = context.selection->submeshIndex;
	if (Entity* meshOwner = entity->SubmeshMeshOwner())
	{
		submeshIndex = entity->SubmeshComponentIndex();
		entity = meshOwner;
	}
	glm::vec3 minimum, maximum;
	if (!FocusBounds(entity, submeshIndex, minimum, maximum))
		return false;

	RenderManager& render = Root::Current().Render();
	const EngineCamera& camera = render.GetEngineCamera();
	const glm::vec3 center = (minimum + maximum) * 0.5f;
	const glm::vec3 halfExtent = (maximum - minimum) * 0.5f;
	const float selectionDepth = 2.0f * glm::length(halfExtent) + 0.01f;
	const FocusVisibility visibility(*context.sceneManager->ActiveLevel(), *entity, submeshIndex);
	const glm::mat4 model = entity->BuildModelMatrix();
	const glm::mat4 selectedModel = submeshIndex >= 0
		? entity->BuildSubmeshModelMatrix(submeshIndex, model) : model;
	// Local +Z is forward. Compare headings because the framing views all
	// share the same elevation.
	const glm::vec2 forwardAxis(selectedModel[2].x, selectedModel[2].z);
	const float forwardLength = glm::length(forwardAxis);
	const glm::vec2 forward = std::isfinite(forwardLength) && forwardLength > 1e-6f
		? forwardAxis / forwardLength : glm::vec2(0.0f);

	struct View
	{
		glm::vec3 facing;
		glm::vec3 position;
		float frontAlignment;
	};
	struct Score
	{
		int visibleSurfaces = 0;
		int hiddenSurfaces = 0;
		int clearSpace = 0;

		bool Clear() const { return visibleSurfaces > 0 && hiddenSurfaces == 0; }
		auto Rank(float frontAlignment) const
		{
			return std::tuple{Clear(), visibleSurfaces > 0, frontAlignment > 1e-5f,
				Clear() ? frontAlignment : 0.0f, visibleSurfaces, -hiddenSurfaces, clearSpace, frontAlignment};
		}
	};
	const auto score = [&](const View& view)
	{
		const glm::vec3 right = glm::normalize(glm::cross(view.facing, glm::vec3(0.0f, 1.0f, 0.0f)));
		const glm::vec3 up = glm::cross(right, view.facing);
		Score result;
		for (int y = -1; y <= 1; ++y)
			for (int x = -1; x <= 1; ++x)
			{
				const glm::vec3 offset = halfExtent * 0.6f * (static_cast<float>(x) * right + static_cast<float>(y) * up);
				switch (visibility.TraceSample(view.position, center + offset, selectionDepth))
				{
				case FocusVisibility::Sample::VisibleSurface: ++result.visibleSurfaces; break;
				case FocusVisibility::Sample::HiddenSurface: ++result.hiddenSurfaces; break;
				case FocusVisibility::Sample::ClearSpace: ++result.clearSpace; break;
				case FocusVisibility::Sample::BlockedSpace: break;
				}
			}
		return result;
	};

	// Search the four diagonals above the selection.
	// Use the current viewing direction to break ties in visibility and heading.
	std::vector<View> framedViews;
	for (float x : {1.0f, -1.0f})
		for (float z : {1.0f, -1.0f})
		{
			const glm::vec3 facing = -glm::normalize(glm::vec3(x, 1.0f, z));
			if (const auto position = camera.FramingPosition(minimum, maximum, facing))
				framedViews.push_back({facing, *position, glm::dot(forward, glm::normalize(glm::vec2(x, z)))});
		}
	if (framedViews.empty())
		return false;
	const glm::vec3 preferred = camera.GetFacing();
	std::stable_sort(framedViews.begin(), framedViews.end(), [&preferred](const View& a, const View& b)
	{
		return glm::dot(a.facing, preferred) > glm::dot(b.facing, preferred);
	});

	View best = framedViews.front();
	Score bestScore = score(best);
	const auto consider = [&](const View& candidate)
	{
		const Score shown = score(candidate);
		if (shown.Rank(candidate.frontAlignment) > bestScore.Rank(best.frontAlignment))
		{
			best = candidate;
			bestScore = shown;
		}
	};
	for (std::size_t i = 1; i < framedViews.size(); ++i)
		consider(framedViews[i]);

	// A nearer view can get past a wall in a tight room. Search along the same
	// four diagonals only if none of the full framing positions is clear.
	constexpr int distanceSteps = 8;
	const float minimumDistance = (halfExtent.x + halfExtent.y + halfExtent.z) / std::sqrt(3.0f) + 1.0f;
	for (int step = 1; step <= distanceSteps && !bestScore.Clear(); ++step)
	{
		const float fraction = static_cast<float>(step) / static_cast<float>(distanceSteps);
		for (const View& framed : framedViews)
		{
			const float distance = glm::distance(framed.position, center);
			if (minimumDistance >= distance)
				continue;
			const float closer = glm::mix(distance, minimumDistance, fraction);
			consider({framed.facing, center - framed.facing * closer, framed.frontAlignment});
		}
	}

	render.FocusEditorCamera(best.position, best.facing);
	return true;
}

bool EditorSceneInteraction::PickEntity(
	const EngineGuiFrameContext& context,
	const glm::vec3& rayOrigin,
	const glm::vec3& rayDirection,
	Entity*& entity,
	int& submeshIndex,
	float& distance)
{
	entity = nullptr;
	submeshIndex = -1;
	distance = std::numeric_limits<float>::max();
	if (!context.sceneManager)
		return false;
	const Scene* activeScene = context.sceneManager->ActiveLevel();
	if (!activeScene)
		return false;

	for (const auto& object : activeScene->Objects())
	{
		const Mesh* mesh = object ? object->GetMesh() : nullptr;
		if (!mesh || !object->GetShader() || mesh->Faces().empty())
			continue;

		if (object->skinned())
		{
			if (const auto hit = PhysicsWorld::Instance().RaycastEntity(*object, rayOrigin, rayDirection, distance))
			{
				distance = *hit;
				entity = object.get();
				submeshIndex = -1;
			}
			continue;
		}

		const glm::mat4 baseModel = object->BuildModelMatrix();
		const bool pickSubmeshes = mesh->NumBuffers() > 1 || object->FindSubmeshChild(0);
		for (int index = pickSubmeshes ? 0 : -1; index < (pickSubmeshes ? mesh->NumBuffers() : 0); ++index)
		{
			const glm::mat4 inverseModel = glm::inverse(object->BuildSubmeshModelMatrix(index, baseModel));
			const glm::vec3 localOrigin = glm::vec3(inverseModel * glm::vec4(rayOrigin, 1.0f));
			const glm::vec3 localDirection = glm::vec3(inverseModel * glm::vec4(rayDirection, 0.0f));
			float hitDistance = 0.0f;
			if (!mesh->RayHit(localOrigin, localDirection, hitDistance, index) || hitDistance >= distance)
				continue;
			if (!mesh->IntersectsTriangles(localOrigin, localDirection, hitDistance, index))
				continue;
			if (hitDistance < distance)
			{
				distance = hitDistance;
				entity = object.get();
				submeshIndex = index;
			}
		}
	}
	return entity != nullptr;
}

bool EditorSceneInteraction::PickPointLight(
	const glm::vec3& rayOrigin,
	const glm::vec3& rayDirection,
	int& pointLightIndex,
	float& distance)
{
	pointLightIndex = -1;
	distance = std::numeric_limits<float>::max();
	if (!Root::Current().Debugger().ShowPointLightDebugSpheres())
		return false;

	const std::vector<PointLight>& pointLights = Root::Current().Render().Lights().PointLights();
	for (std::size_t i = 0; i < pointLights.size(); ++i)
	{
		const PointLight& pointLight = pointLights[i];
		const float markerRadius = std::clamp(pointLight.radius * 0.03f, 15.0f, 80.0f);
		const glm::vec3 originToCenter = rayOrigin - pointLight.position;
		const float halfB = glm::dot(originToCenter, rayDirection);
		const float c = glm::dot(originToCenter, originToCenter) - markerRadius * markerRadius;
		const float discriminant = halfB * halfB - c;
		if (discriminant < 0.0f)
			continue;

		const float root = std::sqrt(discriminant);
		float hitDistance = -halfB - root;
		if (hitDistance < 0.0f)
			hitDistance = -halfB + root;
		if (hitDistance < 0.0f || hitDistance >= distance)
			continue;

		distance = hitDistance;
		pointLightIndex = static_cast<int>(i);
	}

	return pointLightIndex >= 0;
}

bool EditorSceneInteraction::PickSpotLight(
	const glm::vec3& rayOrigin,
	const glm::vec3& rayDirection,
	int& spotLightIndex,
	float& distance)
{
	spotLightIndex = -1;
	distance = std::numeric_limits<float>::max();
	if (!Root::Current().Debugger().ShowPointLightDebugSpheres())
		return false;

	const std::vector<SpotLight>& spotLights = Root::Current().Render().Lights().SpotLights();
	for (std::size_t i = 0; i < spotLights.size(); ++i)
	{
		const SpotLight& spotLight = spotLights[i];
		const float markerRadius = std::clamp(spotLight.radius * 0.03f, 15.0f, 80.0f);
		const glm::vec3 originToCenter = rayOrigin - spotLight.position;
		const float halfB = glm::dot(originToCenter, rayDirection);
		const float c = glm::dot(originToCenter, originToCenter) - markerRadius * markerRadius;
		const float discriminant = halfB * halfB - c;
		if (discriminant < 0.0f)
			continue;

		const float root = std::sqrt(discriminant);
		float hitDistance = -halfB - root;
		if (hitDistance < 0.0f)
			hitDistance = -halfB + root;
		if (hitDistance < 0.0f || hitDistance >= distance)
			continue;

		distance = hitDistance;
		spotLightIndex = static_cast<int>(i);
	}
	return spotLightIndex >= 0;
}

bool EditorSceneInteraction::PickCameraPathPoint(
	const EngineGuiFrameContext& context, const glm::vec3& rayOrigin,
	const glm::vec3& rayDirection, int& pointIndex, float& distance)
{
	pointIndex = -1;
	distance = std::numeric_limits<float>::max();
	if (!context.cameraPath || !context.showCameraPath || !*context.showCameraPath) return false;
	const auto& points = context.cameraPath->Data().points;
	constexpr float markerRadius = 18.0f;
	for (std::size_t i = 0; i < points.size(); ++i)
	{
		const glm::vec3 offset = rayOrigin - points[i].position;
		const float halfB = glm::dot(offset, rayDirection);
		const float discriminant = halfB * halfB - (glm::dot(offset, offset) - markerRadius * markerRadius);
		if (discriminant < 0.0f) continue;
		const float root = std::sqrt(discriminant);
		float hitDistance = -halfB - root;
		if (hitDistance < 0.0f) hitDistance = -halfB + root;
		if (hitDistance >= 0.0f && hitDistance < distance)
		{
			distance = hitDistance;
			pointIndex = static_cast<int>(i);
		}
	}
	return pointIndex >= 0;
}

bool EditorSceneInteraction::PickLevelCollider(
	const EngineGuiFrameContext& context,
	const glm::vec3& rayOrigin,
	const glm::vec3& rayDirection,
	int& colliderIndex, float& distance)
{
	colliderIndex = -1;
	distance = std::numeric_limits<float>::max();
	if (!context.sceneManager || !context.sceneManager->ActiveLevel()) return false;
	const auto& colliders = context.sceneManager->ActiveLevel()->LevelColliders();
	const bool boxFaceDragMode = context.boxFaceDragMode && *context.boxFaceDragMode;
	for (std::size_t i = 0; i < colliders.size(); ++i)
	{
		const LevelCollider* collider = colliders[i].get();
		if (!collider || !collider->DebugVisible() ||
			(boxFaceDragMode && collider->Shape() != LevelColliderShape::Box))
			continue;
		glm::vec3 halfExtents = glm::abs(collider->Scale()) * 50.0f;
		if (collider->Shape() == LevelColliderShape::Capsule)
		{
			const glm::vec3 absoluteScale = glm::abs(collider->Scale());
			const float radius = collider->Radius() * std::max(absoluteScale.x, absoluteScale.z);
			halfExtents = glm::vec3(radius, collider->Height() * 0.5f * absoluteScale.y, radius);
		}
		else if (collider->Shape() == LevelColliderShape::Plane)
			halfExtents.y = 0.001f;
		const glm::vec3 minimum = collider->Position() - halfExtents;
		const glm::vec3 maximum = collider->Position() + halfExtents;
		float enter = -std::numeric_limits<float>::max();
		float exit = std::numeric_limits<float>::max();
		bool hit = true;
		for (int axis = 0; axis < 3; ++axis)
		{
			if (std::abs(rayDirection[axis]) <= 1e-6f)
			{
				hit = rayOrigin[axis] >= minimum[axis] && rayOrigin[axis] <= maximum[axis];
				if (!hit) break;
				continue;
			}
			float nearValue = (minimum[axis] - rayOrigin[axis]) / rayDirection[axis];
			float farValue = (maximum[axis] - rayOrigin[axis]) / rayDirection[axis];
			if (nearValue > farValue) std::swap(nearValue, farValue);
			enter = std::max(enter, nearValue);
			exit = std::min(exit, farValue);
			if (enter > exit) { hit = false; break; }
		}
		const float hitDistance = enter >= 0.0f ? enter : exit;
		if (hit && hitDistance >= 0.0f && hitDistance < distance)
		{
			distance = hitDistance;
			colliderIndex = static_cast<int>(i);
		}
	}
	return colliderIndex >= 0;
}

void EditorSceneInteraction::Draw(const EngineGuiFrameContext& context) const
{
	if (!context.camera || !context.sceneManager || !context.selection)
		return;

	const ImGuiIO& io = ImGui::GetIO();
	if (m_boxFaceDrag.active)
	{
		if (!ImGui::IsMouseDown(ImGuiMouseButton_Left) || !m_boxFaceDrag.collider)
		{
			m_boxFaceDrag.active = false;
		}
		else
		{
			glm::vec3 rayOrigin;
			glm::vec3 rayDirection;
			if (BuildWorldRay(*context.camera, io.MousePos, io.DisplaySize, rayOrigin, rayDirection))
			{
				const glm::vec3 axisVector = glm::vec3(
					m_boxFaceDrag.axis == 0 ? 1.0f : 0.0f,
					m_boxFaceDrag.axis == 1 ? 1.0f : 0.0f,
					m_boxFaceDrag.axis == 2 ? 1.0f : 0.0f);
				const float alignment = glm::dot(axisVector, rayDirection);
				const float denominator = 1.0f - alignment * alignment;
				if (denominator > 1e-6f)
				{
					const glm::vec3 offset = rayOrigin - m_boxFaceDrag.startPosition;
					const float rayProjection = glm::dot(rayDirection, offset);
					const float axisCoordinate = (glm::dot(axisVector, offset) - alignment * rayProjection) / denominator;
					const float worldDelta = (axisCoordinate - m_boxFaceDrag.startAxisCoordinate) * m_boxFaceDrag.direction;
					if (std::abs(worldDelta) <= 0.05f)
						return;
						glm::vec3 scale = m_boxFaceDrag.startScale;
						const float originalExtent = std::max(0.001f, std::abs(scale[m_boxFaceDrag.axis]) * 100.0f);
						const float newExtent = std::max(1.0f, originalExtent + worldDelta);
						scale[m_boxFaceDrag.axis] = newExtent / 100.0f;
						glm::vec3 position = m_boxFaceDrag.startPosition;
						position[m_boxFaceDrag.axis] += worldDelta * 0.5f * m_boxFaceDrag.direction;
						m_boxFaceDrag.collider->SetScale(scale);
						m_boxFaceDrag.collider->SetPosition(position);
						PhysicsWorld::Instance().Update(*m_boxFaceDrag.collider);
					}
				}
			}
			return;
		}
	Entity* selectedEntity = FindSelectedEntity(context);
	Entity* submeshParent = nullptr;
	if (selectedEntity && context.selection->submeshIndex >= 0)
	{
		if (Entity* child = selectedEntity->FindSubmeshChild(context.selection->submeshIndex))
		{
			submeshParent = selectedEntity;
			selectedEntity = child;
		}
	}
	SkeletalMeshSocket* selectedSocket = nullptr;
	if (selectedEntity && context.selection && context.selection->skeletalSocketIndex >= 0
		&& static_cast<std::size_t>(context.selection->skeletalSocketIndex) < selectedEntity->SkeletalSockets().size())
	{
		SkeletalMeshSocket& candidate = selectedEntity->SkeletalSockets()[static_cast<std::size_t>(context.selection->skeletalSocketIndex)];
		if (candidate.gizmoEnabled || candidate.rotationGizmoEnabled)
			selectedSocket = &candidate;
	}
	if (selectedEntity && context.sceneManager->ActiveLevel()
		&& context.sceneManager->ActiveLevel()->IsGameManagerEntity(*selectedEntity))
		selectedEntity = nullptr;
	PointLight* selectedPointLight = nullptr;
	SpotLight* selectedSpotLight = nullptr;
	LevelCollider* selectedLevelCollider = nullptr;
	CameraPathPoint* selectedCameraPathPoint = nullptr;
	bool selectedCameraPathTrigger = false;
	bool selectedCameraPathWhole = false;
	glm::vec3 cameraPathCenter(0.0f);
	std::vector<PointLight>& pointLights = Root::Current().Render().Lights().PointLights();
	std::vector<SpotLight>& spotLights = Root::Current().Render().Lights().SpotLights();
	if (context.selection->pointLightIndex >= 0 &&
		context.selection->pointLightIndex < static_cast<int>(pointLights.size()))
	{
		selectedPointLight = &pointLights[static_cast<std::size_t>(context.selection->pointLightIndex)];
	}
	if (context.selection->spotLightIndex >= 0 &&
		context.selection->spotLightIndex < static_cast<int>(spotLights.size()))
	{
		selectedSpotLight = &spotLights[static_cast<std::size_t>(context.selection->spotLightIndex)];
	}
	if (context.selection->levelColliderIndex >= 0 && context.sceneManager->ActiveLevel())
	{
		auto& colliders = context.sceneManager->ActiveLevel()->LevelColliders();
		if (context.selection->levelColliderIndex < static_cast<int>(colliders.size()))
			selectedLevelCollider = colliders[static_cast<std::size_t>(context.selection->levelColliderIndex)].get();
	}
	if (context.cameraPath)
	{
		const int selectedPoint = context.cameraPath->SelectedPoint();
		auto& points = context.cameraPath->Data().points;
		selectedCameraPathWhole = context.cameraPath->MoveEntirePathGizmo() && !points.empty();
		if (selectedCameraPathWhole)
		{
			for (const CameraPathPoint& point : points)
				cameraPathCenter += point.position;
			cameraPathCenter /= static_cast<float>(points.size());
		}
		if (selectedPoint >= 0 && selectedPoint < static_cast<int>(points.size()))
		{
			selectedCameraPathPoint = &points[static_cast<std::size_t>(selectedPoint)];
			selectedCameraPathTrigger = context.cameraPath->TriggerSelected() && selectedCameraPathPoint->island;
		}
	}
	if (selectedCameraPathWhole)
		selectedCameraPathPoint = nullptr;
	if (selectedCameraPathPoint || selectedCameraPathWhole)
	{
		selectedEntity = nullptr;
		selectedSocket = nullptr;
		selectedPointLight = nullptr;
		selectedSpotLight = nullptr;
		selectedLevelCollider = nullptr;
	}
	Root::Current().Debugger().SetSelectedLevelCollider(selectedLevelCollider);
	const bool editorWindowCapturesMouse = IsEditorWindowCapturingMouse();
	const bool boxFaceDragMode = context.boxFaceDragMode && *context.boxFaceDragMode;
	Root::Current().Debugger().SetLevelColliderFaceEditMode(boxFaceDragMode);
	bool gizmoOwnsMouse = false;

#ifdef AQUANACT_EDITOR
	if (!boxFaceDragMode && (selectedEntity || selectedPointLight || selectedSpotLight || selectedLevelCollider || selectedCameraPathPoint || selectedCameraPathWhole))
	{
		ImGuizmo::SetDrawlist(ImGui::GetBackgroundDrawList());
		ImGuizmo::SetRect(0.0f, 0.0f, io.DisplaySize.x, io.DisplaySize.y);

		glm::mat4 parentOrientation(1.0f);
		glm::mat4 worldToParent(1.0f);
		bool validParentFrame = true;
		glm::mat4 gizmoMatrix = selectedEntity
			? glm::mat4(1.0f)
			: selectedPointLight
			? glm::translate(glm::mat4(1.0f), selectedPointLight->position)
			: selectedSpotLight
			? glm::translate(glm::mat4(1.0f), selectedSpotLight->position) * glm::mat4_cast(glm::rotation(
				glm::vec3(0.0f, 0.0f, -1.0f), glm::length(selectedSpotLight->direction) > 0.001f
					? glm::normalize(selectedSpotLight->direction) : glm::vec3(0.0f, -1.0f, 0.0f)))
			: selectedLevelCollider
			? glm::translate(glm::mat4(1.0f), selectedLevelCollider->Position())
			: glm::translate(glm::mat4(1.0f), selectedCameraPathWhole
				? cameraPathCenter
				: selectedCameraPathTrigger
					? selectedCameraPathPoint->triggerPosition
					: selectedCameraPathPoint->position);
		if (selectedLevelCollider)
		{
			const glm::vec3 rotation = selectedLevelCollider->Rotation();
			gizmoMatrix *= glm::eulerAngleZYX(rotation.z, rotation.y, rotation.x);
			gizmoMatrix = glm::scale(gizmoMatrix, GizmoScale(selectedLevelCollider->Scale()));
		}
		if (selectedEntity)
		{
			validParentFrame = ReadParentFrame(selectedEntity->BuildParentModelMatrix(), parentOrientation, worldToParent);
			const glm::vec3 rotation = selectedEntity->Rotation();
			// Parent scale can shear a child's world basis. Give the rotation
			// gizmo an orthonormal frame and apply scale separately.
			gizmoMatrix = parentOrientation * glm::eulerAngleYXZ(rotation.y, rotation.x, rotation.z);
			gizmoMatrix = glm::scale(gizmoMatrix, GizmoScale(selectedEntity->Scale()));
			gizmoMatrix[3] = glm::vec4(selectedEntity->WorldCenterPosition(), 1.0f);
		}
		glm::mat4 socketParentTransform(1.0f);
		if (selectedSocket)
		{
			glm::mat4 boneTransform(1.0f);
			if (selectedEntity->GetMesh() && selectedEntity->GetMesh()->BoneTransform(selectedSocket->boneName,
				boneTransform, selectedEntity->EditorPreviewSkeleton()))
			{
				socketParentTransform = selectedEntity->BuildModelMatrix() * boneTransform;
				const glm::vec3 angles = selectedSocket->worldSpace ? selectedSocket->worldRotation : selectedSocket->localRotation;
				gizmoMatrix = glm::eulerAngleYXZ(angles.y, angles.x, angles.z);
				if (selectedSocket->worldSpace)
					gizmoMatrix[3] = glm::vec4(glm::vec3(socketParentTransform[3]) + selectedSocket->worldPosition, 1.0f);
				else
				{
					validParentFrame = ReadParentFrame(socketParentTransform, parentOrientation, worldToParent);
					gizmoMatrix = parentOrientation * gizmoMatrix;
					gizmoMatrix[3] = socketParentTransform * glm::vec4(selectedSocket->localPosition, 1.0f);
				}
			}
			else
				selectedSocket = nullptr;
		}

		// Keep the gizmo rendered and hittable while the cursor passes over editor
		// controls; active controls are still protected by the click-capture guard.
		ImGuizmo::Enable(true);
		const glm::mat4 viewMatrix = context.camera->GetViewMatrix();
		const glm::mat4 projectionMatrix = context.camera->GetProjectionMatrix();
		int gizmoOperationFlags = 0;
		if (selectedSocket)
		{
			if (selectedSocket->gizmoEnabled) gizmoOperationFlags |= ImGuizmo::TRANSLATE;
			if (selectedSocket->rotationGizmoEnabled) gizmoOperationFlags |= ImGuizmo::ROTATE;
		}
		else
		{
			if (!context.gizmoTranslate || *context.gizmoTranslate) gizmoOperationFlags |= ImGuizmo::TRANSLATE;
			if (!selectedCameraPathPoint && !selectedCameraPathWhole && !selectedPointLight && context.gizmoRotate && *context.gizmoRotate) gizmoOperationFlags |= ImGuizmo::ROTATE;
		}
		if (!selectedSocket && !selectedCameraPathPoint && !selectedCameraPathWhole && !selectedPointLight && !selectedSpotLight && context.gizmoScale && *context.gizmoScale) gizmoOperationFlags |= ImGuizmo::SCALE;
		const bool gizmoEnabled = validParentFrame && gizmoOperationFlags != 0;
		const glm::mat4 originalGizmoMatrix = gizmoMatrix;
		glm::mat4 gizmoDelta(1.0f);
		const bool manipulated = gizmoEnabled && ImGuizmo::Manipulate(
			glm::value_ptr(viewMatrix),
			glm::value_ptr(projectionMatrix),
			static_cast<ImGuizmo::OPERATION>(gizmoOperationFlags),
			selectedSocket && !selectedSocket->worldSpace ? ImGuizmo::LOCAL : ImGuizmo::WORLD,
			glm::value_ptr(gizmoMatrix), glm::value_ptr(gizmoDelta));

		glm::mat4 deltaOrientation(1.0f), originalOrientation(1.0f), outputBasis(1.0f);
		glm::vec3 scale, originalScale, deltaScale;
		const glm::vec3 pivot(gizmoMatrix[3]);
		if (manipulated && std::isfinite(pivot.x) && std::isfinite(pivot.y) && std::isfinite(pivot.z)
			&& ReadGizmoBasis(gizmoMatrix, outputBasis, scale)
			&& ReadGizmoBasis(originalGizmoMatrix, originalOrientation, originalScale)
			&& ReadGizmoBasis(gizmoDelta, deltaOrientation, deltaScale))
		{
			// Translation and scale deltas have an identity orientation. Use
			// the delta to identify rotation even when several handles are on.
			const bool rotated = (gizmoOperationFlags & ImGuizmo::ROTATE)
				&& OrientationChanged(glm::mat4(1.0f), deltaOrientation);
			const glm::mat4 orientation = deltaOrientation * originalOrientation;
			const bool scaled = !rotated && (gizmoOperationFlags & ImGuizmo::SCALE);
			if (selectedSocket)
			{
				if (selectedSocket->worldSpace)
				{
					selectedSocket->worldPosition = pivot - glm::vec3(socketParentTransform[3]);
					if (rotated)
						selectedSocket->worldRotation = RotationNear(orientation, selectedSocket->worldRotation, RotationOrder::YXZ);
				}
				else
				{
					selectedSocket->localPosition = glm::vec3(worldToParent * glm::vec4(pivot, 1.0f));
					if (rotated)
						selectedSocket->localRotation = RotationNear(glm::transpose(parentOrientation) * orientation,
							selectedSocket->localRotation, RotationOrder::YXZ);
				}
			}
			else if (selectedEntity)
			{
				const ProjectManager::EntityTransform before{
					selectedEntity->Position(), selectedEntity->Rotation(), selectedEntity->Scale()};
				if (rotated)
					selectedEntity->SetRotation(RotationNear(glm::transpose(parentOrientation) * orientation,
						before.rotation, RotationOrder::YXZ));
				if (scaled)
					selectedEntity->SetScale(ApplyGizmoScale(before.scale, scale));

				// Hold the displayed mesh center at the gizmo pivot while the
				// entity's origin moves around it. Convert the delta to parent space.
				const glm::vec3 delta = pivot - selectedEntity->WorldCenterPosition();
				selectedEntity->Translate(glm::mat3(worldToParent) * delta);
				if (context.projectManager)
					context.projectManager->RecordEntityTransform(*selectedEntity, before, 0, ImGuizmo::IsUsing());
				PhysicsWorld::Instance().Update(*selectedEntity);
			}
			else if (selectedPointLight)
				selectedPointLight->position = pivot;
			else if (selectedSpotLight)
			{
				selectedSpotLight->position = pivot;
				if (rotated)
					selectedSpotLight->direction = -glm::vec3(orientation[2]);
			}
			else if (selectedLevelCollider)
			{
				selectedLevelCollider->SetPosition(pivot);
				if (rotated)
					selectedLevelCollider->SetRotation(RotationNear(orientation, selectedLevelCollider->Rotation(), RotationOrder::ZYX));
				if (scaled)
					selectedLevelCollider->SetScale(ApplyGizmoScale(selectedLevelCollider->Scale(), scale));
				PhysicsWorld::Instance().Update(*selectedLevelCollider);
			}
			else if (selectedCameraPathWhole)
			{
				context.cameraPath->TranslateAll(glm::vec3(gizmoMatrix[3]) - cameraPathCenter);
			}
			else if (selectedCameraPathPoint)
			{
				if (selectedCameraPathTrigger)
					selectedCameraPathPoint->triggerPosition = glm::vec3(gizmoMatrix[3]);
				else
					selectedCameraPathPoint->position = glm::vec3(gizmoMatrix[3]);
			}
		}

		// The no-argument IsOver() reports the previous frame's hotspot in the
		// vendored ImGuizmo version. The operation-specific overload evaluates the
		// current translation handles and avoids discarding a new scene click.
		gizmoOwnsMouse = gizmoEnabled && (ImGuizmo::IsUsing() ||
			(ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
				(((gizmoOperationFlags & ImGuizmo::TRANSLATE) && ImGuizmo::IsOver(ImGuizmo::TRANSLATE)) ||
				 ((gizmoOperationFlags & ImGuizmo::ROTATE) && ImGuizmo::IsOver(ImGuizmo::ROTATE)) ||
				 ((gizmoOperationFlags & ImGuizmo::SCALE) && ImGuizmo::IsOver(ImGuizmo::SCALE)))));
	}
#endif

	if (!ImGui::IsMouseClicked(ImGuiMouseButton_Left) ||
		editorWindowCapturesMouse || gizmoOwnsMouse)
		return;
	glm::vec3 rayOrigin;
	glm::vec3 rayDirection;
	if (!BuildWorldRay(*context.camera, io.MousePos, io.DisplaySize, rayOrigin, rayDirection))
		return;

	Entity* pickedEntity = nullptr;
	int pickedSubmesh = -1;
	float entityDistance = std::numeric_limits<float>::max();
	int pickedPointLightIndex = -1;
	float pointLightDistance = std::numeric_limits<float>::max();
	int pickedSpotLightIndex = -1;
	float spotLightDistance = std::numeric_limits<float>::max();
	int pickedCameraPointIndex = -1;
	float cameraPointDistance = std::numeric_limits<float>::max();
	if (!boxFaceDragMode)
	{
		PickEntity(context, rayOrigin, rayDirection, pickedEntity, pickedSubmesh, entityDistance);
		PickPointLight(rayOrigin, rayDirection, pickedPointLightIndex, pointLightDistance);
		PickSpotLight(rayOrigin, rayDirection, pickedSpotLightIndex, spotLightDistance);
		PickCameraPathPoint(context, rayOrigin, rayDirection, pickedCameraPointIndex, cameraPointDistance);
	}
	int pickedLevelColliderIndex = -1;
	float levelColliderDistance = std::numeric_limits<float>::max();
	// Collider overlays draw wireframes, so their filled volumes shouldn't
	// consume clicks on visible meshes.
	if (!pickedEntity)
		PickLevelCollider(context, rayOrigin, rayDirection, pickedLevelColliderIndex, levelColliderDistance);
	if (boxFaceDragMode)
	{
		if (pickedLevelColliderIndex < 0)
			return;
		LevelCollider* collider = context.sceneManager->ActiveLevel()->LevelColliders()[static_cast<std::size_t>(pickedLevelColliderIndex)].get();
		if (collider && collider->Shape() == LevelColliderShape::Box)
		{
			const glm::vec3 halfExtents = glm::abs(collider->Scale()) * 50.0f;
			const glm::vec3 hitPoint = rayOrigin + rayDirection * levelColliderDistance;
			const glm::vec3 local = hitPoint - collider->Position();
			float bestGap = std::numeric_limits<float>::max();
			int faceAxis = -1;
			float faceDirection = 1.0f;
			for (int axis = 0; axis < 3; ++axis)
			{
				const float extent = halfExtents[axis];
				const float gapPositive = std::abs(local[axis] - extent);
				const float gapNegative = std::abs(local[axis] + extent);
				if (gapPositive < bestGap) { bestGap = gapPositive; faceAxis = axis; faceDirection = 1.0f; }
				if (gapNegative < bestGap) { bestGap = gapNegative; faceAxis = axis; faceDirection = -1.0f; }
			}
			if (faceAxis >= 0 && bestGap < 10.0f)
			{
				m_boxFaceDrag.active = true;
				m_boxFaceDrag.collider = collider;
				m_boxFaceDrag.axis = faceAxis;
				m_boxFaceDrag.direction = faceDirection;
				m_boxFaceDrag.startPosition = collider->Position();
				m_boxFaceDrag.startScale = collider->Scale();
				const glm::vec3 axisVector(
					faceAxis == 0 ? 1.0f : 0.0f,
					faceAxis == 1 ? 1.0f : 0.0f,
					faceAxis == 2 ? 1.0f : 0.0f);
				const float alignment = glm::dot(axisVector, rayDirection);
				const float denominator = 1.0f - alignment * alignment;
				if (denominator <= 1e-6f)
				{
					m_boxFaceDrag.active = false;
					return;
				}
				const glm::vec3 offset = rayOrigin - m_boxFaceDrag.startPosition;
				const float rayProjection = glm::dot(rayDirection, offset);
				m_boxFaceDrag.startAxisCoordinate =
					(glm::dot(axisVector, offset) - alignment * rayProjection) / denominator;
				Root::Current().Debugger().SetSelectedLevelColliderFace(faceAxis, faceDirection);
				context.selection->levelColliderIndex = pickedLevelColliderIndex;
				context.selection->entityId = 0;
				context.selection->submeshIndex = -1;
				context.selection->submeshComponentEntityId = 0;
				context.selection->pointLightIndex = -1;
				context.selection->spotLightIndex = -1;
				context.selection->directionalLightSelected = false;
				return;
			}
		}
		return;
	}

	context.selection->skeletalSocketIndex = -1;
	if (context.cameraPath)
		context.cameraPath->SetMoveEntirePathGizmo(false);
	if (pickedCameraPointIndex >= 0 && cameraPointDistance < entityDistance &&
		cameraPointDistance < pointLightDistance && cameraPointDistance < spotLightDistance &&
		cameraPointDistance < levelColliderDistance)
	{
		context.cameraPath->SelectPoint(pickedCameraPointIndex);
		context.selection->entityId = 0;
		context.selection->submeshIndex = -1;
		context.selection->submeshComponentEntityId = 0;
		context.selection->pointLightIndex = -1;
		context.selection->spotLightIndex = -1;
		context.selection->levelColliderIndex = -1;
		context.selection->directionalLightSelected = false;
	}
	else if (pickedLevelColliderIndex >= 0 && levelColliderDistance < entityDistance &&
		levelColliderDistance < pointLightDistance && levelColliderDistance < spotLightDistance)
	{
		if (context.cameraPath) context.cameraPath->SelectPoint(-1);
		context.selection->entityId = 0;
		context.selection->submeshIndex = -1;
		context.selection->submeshComponentEntityId = 0;
		context.selection->pointLightIndex = -1;
		context.selection->spotLightIndex = -1;
		context.selection->levelColliderIndex = pickedLevelColliderIndex;
		context.selection->directionalLightSelected = false;
	}
	else if (pickedPointLightIndex >= 0 && pointLightDistance < entityDistance && pointLightDistance <= spotLightDistance)
	{
		if (context.cameraPath) context.cameraPath->SelectPoint(-1);
		context.selection->entityId = 0;
		context.selection->submeshIndex = -1;
		context.selection->submeshComponentEntityId = 0;
		context.selection->pointLightIndex = pickedPointLightIndex;
		context.selection->spotLightIndex = -1;
		context.selection->levelColliderIndex = -1;
		context.selection->directionalLightSelected = false;
		if (context.entityWindowOpen) *context.entityWindowOpen = true;
	}
	else if (pickedSpotLightIndex >= 0 && spotLightDistance < entityDistance && spotLightDistance < pointLightDistance)
	{
		if (context.cameraPath) context.cameraPath->SelectPoint(-1);
		context.selection->entityId = 0;
		context.selection->submeshIndex = -1;
		context.selection->submeshComponentEntityId = 0;
		context.selection->pointLightIndex = -1;
		context.selection->spotLightIndex = pickedSpotLightIndex;
		context.selection->levelColliderIndex = -1;
		context.selection->directionalLightSelected = false;
		if (context.entityWindowOpen) *context.entityWindowOpen = true;
	}
	else
	{
		if (context.cameraPath) context.cameraPath->SelectPoint(-1);
		context.selection->entityId = pickedEntity ? pickedEntity->Id() : 0;
		context.selection->submeshIndex = -1;
		context.selection->submeshComponentEntityId = 0;
		if (pickedEntity && pickedSubmesh >= 0)
		{
			Scene* scene = context.sceneManager->ActiveLevel();
			if (Entity* child = scene->EnsureSubmeshComponentEntity(*pickedEntity, pickedSubmesh))
			{
				context.selection->submeshIndex = pickedSubmesh;
				context.selection->submeshComponentEntityId = child->Id();
			}
		}
		context.selection->pointLightIndex = -1;
		context.selection->spotLightIndex = -1;
		context.selection->levelColliderIndex = -1;
		context.selection->directionalLightSelected = false;
	}
}
