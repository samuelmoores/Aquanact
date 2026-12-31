#include "Engine/UI/EditorSceneInteraction.h"
#include "Engine/UI/CameraPathCreator.h"

#include "Engine/Core/Debug.h"
#include "Engine/Core/Entity.h"
#include "Engine/Core/LightingManager.h"
#include "Engine/Core/Mesh.h"
#include "Engine/Core/RenderManager.h"
#include "Engine/Core/Root.h"
#include "Engine/Core/Scene.h"
#include "Engine/Core/SceneManager.h"
#include "Engine/Core/LevelCollider.h"
#include "Engine/Core/PhysicsWorld.h"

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

		glm::mat4 gizmoMatrix = selectedEntity
			? selectedEntity->BuildModelMatrix()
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
			gizmoMatrix = glm::translate(glm::mat4(1.0f), selectedLevelCollider->Position());
			gizmoMatrix = glm::rotate(gizmoMatrix, selectedLevelCollider->Rotation().z, glm::vec3(0.0f, 0.0f, 1.0f));
			gizmoMatrix = glm::rotate(gizmoMatrix, selectedLevelCollider->Rotation().y, glm::vec3(0.0f, 1.0f, 0.0f));
			gizmoMatrix = glm::rotate(gizmoMatrix, selectedLevelCollider->Rotation().x, glm::vec3(1.0f, 0.0f, 0.0f));
			gizmoMatrix = glm::scale(gizmoMatrix, selectedLevelCollider->Scale());
		}
		if (selectedEntity)
		{
			// Keep the gizmo at the visible mesh center while preserving the entity's
			// orientation and scale for the axis display.
			gizmoMatrix[3] = glm::vec4(selectedEntity->WorldCenterPosition(), 1.0f);
		}
		glm::mat4 socketParentTransform(1.0f);
		if (selectedSocket && selectedEntity->GetMesh())
		{
			glm::mat4 boneTransform(1.0f);
			if (selectedEntity->GetMesh()->BoneTransform(selectedSocket->boneName, boneTransform,
				selectedEntity->EditorPreviewSkeleton()))
			{
				socketParentTransform = selectedEntity->BuildModelMatrix() * boneTransform;
				if (selectedSocket->worldSpace)
				{
					gizmoMatrix = glm::translate(glm::mat4(1.0f), glm::vec3(socketParentTransform[3]) + selectedSocket->worldPosition);
					gizmoMatrix = glm::rotate(gizmoMatrix, selectedSocket->worldRotation.y, glm::vec3(0,1,0));
					gizmoMatrix = glm::rotate(gizmoMatrix, selectedSocket->worldRotation.x, glm::vec3(1,0,0));
					gizmoMatrix = glm::rotate(gizmoMatrix, selectedSocket->worldRotation.z, glm::vec3(0,0,1));
				}
				else
				{
					gizmoMatrix = socketParentTransform * glm::translate(glm::mat4(1.0f), selectedSocket->localPosition);
					gizmoMatrix = glm::rotate(gizmoMatrix, selectedSocket->localRotation.y, glm::vec3(0,1,0));
					gizmoMatrix = glm::rotate(gizmoMatrix, selectedSocket->localRotation.x, glm::vec3(1,0,0));
					gizmoMatrix = glm::rotate(gizmoMatrix, selectedSocket->localRotation.z, glm::vec3(0,0,1));
				}
			}
			else selectedSocket = nullptr;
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
		const bool gizmoEnabled = gizmoOperationFlags != 0;
		const glm::mat4 originalGizmoMatrix = gizmoMatrix;
		const bool manipulated = gizmoEnabled && ImGuizmo::Manipulate(
			glm::value_ptr(viewMatrix),
			glm::value_ptr(projectionMatrix),
			static_cast<ImGuizmo::OPERATION>(gizmoOperationFlags),
			selectedSocket && !selectedSocket->worldSpace ? ImGuizmo::LOCAL : ImGuizmo::WORLD,
			glm::value_ptr(gizmoMatrix));

		if (manipulated)
		{
			if (selectedSocket)
			{
				if (selectedSocket->worldSpace)
				{
					selectedSocket->worldPosition = glm::vec3(gizmoMatrix[3]) - glm::vec3(socketParentTransform[3]);
					if (selectedSocket->rotationGizmoEnabled)
						glm::extractEulerAngleYXZ(gizmoMatrix,
							selectedSocket->worldRotation.y, selectedSocket->worldRotation.x, selectedSocket->worldRotation.z);
				}
				else
				{
					const glm::mat4 localSocketTransform = glm::inverse(socketParentTransform) * gizmoMatrix;
					selectedSocket->localPosition = glm::vec3(localSocketTransform[3]);
					if (selectedSocket->rotationGizmoEnabled)
						glm::extractEulerAngleYXZ(localSocketTransform,
							selectedSocket->localRotation.y, selectedSocket->localRotation.x, selectedSocket->localRotation.z);
				}
			}
			else if (selectedEntity && submeshParent)
			{
				const glm::mat4 local = glm::inverse(submeshParent->BuildModelMatrix()) * gizmoMatrix;
				const glm::vec3 position(local[3]);
				if (std::isfinite(position.x) && std::isfinite(position.y) && std::isfinite(position.z))
				{
					selectedEntity->Translate(position - selectedEntity->Position());
					if (glm::mat3(gizmoMatrix) != glm::mat3(originalGizmoMatrix))
					{
						glm::vec3 scale, translation, skew;
						glm::vec4 perspective;
						glm::quat rotation;
						if (glm::decompose(local, scale, rotation, translation, skew, perspective))
						{
							glm::vec3 angles;
							glm::extractEulerAngleYXZ(glm::mat4_cast(rotation), angles.y, angles.x, angles.z);
							if (context.gizmoRotate && *context.gizmoRotate)
								selectedEntity->SetRotation(angles);
							if (context.gizmoScale && *context.gizmoScale)
								selectedEntity->SetScale(scale);
						}
					}
					PhysicsWorld::Instance().Update(*submeshParent);
				}
			}
			else if (selectedEntity)
			{
				const glm::vec3 translation = glm::vec3(gizmoMatrix[3]);
				const glm::vec3 delta = translation - selectedEntity->WorldCenterPosition();
				selectedEntity->Translate(delta);
				if (context.gizmoRotate && *context.gizmoRotate || context.gizmoScale && *context.gizmoScale)
				{
					float componentsTranslation[3];
					float rotationDegrees[3];
					float scaleValues[3];
					ImGuizmo::DecomposeMatrixToComponents(glm::value_ptr(gizmoMatrix), componentsTranslation, rotationDegrees, scaleValues);
					if (context.gizmoRotate && *context.gizmoRotate)
						selectedEntity->SetRotation(glm::radians(glm::vec3(rotationDegrees[0], rotationDegrees[1], rotationDegrees[2])));
					if (context.gizmoScale && *context.gizmoScale)
						selectedEntity->SetScale(glm::vec3(scaleValues[0], scaleValues[1], scaleValues[2]));
				}
				PhysicsWorld::Instance().Update(*selectedEntity);
			}
			else if (selectedPointLight)
			{
				selectedPointLight->position = glm::vec3(gizmoMatrix[3]);
			}
			else if (selectedSpotLight)
			{
				selectedSpotLight->position = glm::vec3(gizmoMatrix[3]);
				if (context.gizmoRotate && *context.gizmoRotate)
				{
					float translation[3];
					float rotationDegrees[3];
					float scaleValues[3];
					ImGuizmo::DecomposeMatrixToComponents(glm::value_ptr(gizmoMatrix), translation, rotationDegrees, scaleValues);
					const glm::quat orientation(glm::radians(
						glm::vec3(rotationDegrees[0], rotationDegrees[1], rotationDegrees[2])));
					selectedSpotLight->direction = glm::normalize(orientation * glm::vec3(0.0f, 0.0f, -1.0f));
				}
			}
			else if (selectedLevelCollider)
			{
				selectedLevelCollider->SetPosition(glm::vec3(gizmoMatrix[3]));
				if (context.gizmoRotate && *context.gizmoRotate || context.gizmoScale && *context.gizmoScale)
				{
					float translation[3];
					float rotationDegrees[3];
					float scaleValues[3];
					ImGuizmo::DecomposeMatrixToComponents(glm::value_ptr(gizmoMatrix), translation, rotationDegrees, scaleValues);
					if (context.gizmoRotate && *context.gizmoRotate)
						selectedLevelCollider->SetRotation(glm::radians(glm::vec3(rotationDegrees[0], rotationDegrees[1], rotationDegrees[2])));
					if (context.gizmoScale && *context.gizmoScale)
						selectedLevelCollider->SetScale(glm::vec3(scaleValues[0], scaleValues[1], scaleValues[2]));
				}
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
