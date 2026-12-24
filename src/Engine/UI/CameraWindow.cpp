#include "Engine/UI/CameraWindow.h"

#include "Engine/Core/GLHeaders.h"
#include "Engine/Core/CameraPathData.h"
#include "Engine/Core/EngineCamera.h"
#include "Engine/Core/InteractionCapabilities.h"
#include "Engine/Core/PathedCamera.h"
#include "Engine/Core/RenderManager.h"
#include "Engine/Core/Root.h"
#include "Engine/Core/Scene.h"
#include "Engine/UI/CameraPathCreator.h"
#include "Engine/UI/EngineGuiWidgets.h"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <string>

namespace
{
	struct FollowSharpnessPreset
	{
		const char* label;
		float value;
	};

	constexpr std::array<FollowSharpnessPreset, 4> kFollowSharpnessPresets = {{
		{ "None", 0.0f },
		{ "Weak", 2.0f },
		{ "Moderate", 8.0f },
		{ "Strong", 20.0f }
	}};

	int ClosestFollowSharpnessPreset(float value)
	{
		int closest = 0;
		float closestDistance = std::abs(value - kFollowSharpnessPresets[0].value);
		for (int index = 1; index < static_cast<int>(kFollowSharpnessPresets.size()); ++index)
		{
			const float distance = std::abs(value - kFollowSharpnessPresets[index].value);
			if (distance < closestDistance)
			{
				closest = index;
				closestDistance = distance;
			}
		}
		return closest;
	}
}

void CameraWindow::Draw(CameraPathCreator& cameraPath, bool& open, bool& showCameraPath)
{
	if (!open)
	{
		m_engineCameraFollow = false;
		return;
	}

	EngineGuiWidgets::WindowScope window(
		"Camera",
		&open,
		ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_AlwaysAutoResize);
	if (!window) return;

	CameraPathData& path = cameraPath.Data();
	ImGui::TextUnformatted("Camera Path");
	ImGui::Checkbox("Show Camera Path", &showCameraPath);
	if (path.points.empty())
		m_engineCameraFollow = false;
	ImGui::BeginDisabled(path.points.empty());
	if (ImGui::Checkbox("Engine Camera Follow", &m_engineCameraFollow) && m_engineCameraFollow)
	{
		m_followSelectedPoint = cameraPath.SelectedPoint();
		m_followPathPosition = static_cast<float>(std::max(m_followSelectedPoint, 0));
	}
	ImGui::EndDisabled();
	if (m_engineCameraFollow && path.points.size() > 1)
	{
		float pointPosition = m_followPathPosition + 1.0f;
		if (ImGui::SliderFloat("Path Position", &pointPosition, 1.0f, static_cast<float>(path.points.size()), "%.2f"))
			m_followPathPosition = pointPosition - 1.0f;
	}
	PathedCamera& pathedCamera = Root::Current().Render().GetPathedCamera();
	int followSharpnessPreset = ClosestFollowSharpnessPreset(pathedCamera.FollowSharpness());
	if (ImGui::BeginCombo("Follow Sharpness", kFollowSharpnessPresets[followSharpnessPreset].label))
	{
		for (int index = 0; index < static_cast<int>(kFollowSharpnessPresets.size()); ++index)
		{
			const bool selected = followSharpnessPreset == index;
			if (ImGui::Selectable(kFollowSharpnessPresets[index].label, selected))
			{
				followSharpnessPreset = index;
				pathedCamera.SetFollowSharpness(kFollowSharpnessPresets[index].value);
			}
			if (selected)
			{
				ImGui::SetItemDefaultFocus();
			}
		}
		ImGui::EndCombo();
	}
	if (ImGui::Button("Add Point"))
	{
		cameraPath.AddPoint(Root::Current().Render().GetEngineCamera().GetPosition());
	}
	ImGui::SameLine();
	const int selectedPoint = cameraPath.SelectedPoint();
	if (ImGui::Button("Remove Point") && selectedPoint >= 0)
	{
		cameraPath.RemovePoint(static_cast<std::size_t>(selectedPoint));
		if (m_engineCameraFollow)
		{
			m_followPathPosition = static_cast<float>(std::max(cameraPath.SelectedPoint(), 0));
			if (path.points.empty())
				m_engineCameraFollow = false;
		}
	}
	ImGui::Separator();
	EngineGuiWidgets::Vector3Editor("Curve Offset", m_curveTranslation, 0.1f);
	if (ImGui::Button("Move Entire Curve"))
	{
		cameraPath.TranslateAll(m_curveTranslation);
		m_curveTranslation = glm::vec3(0.0f);
	}
	if (!path.points.empty())
	{
		const bool movingEntirePath = cameraPath.MoveEntirePathGizmo();
		if (ImGui::Button(movingEntirePath ? "Stop Moving Entire Path" : "Move Entire Path"))
			cameraPath.SetMoveEntirePathGizmo(!movingEntirePath);
		if (cameraPath.MoveEntirePathGizmo())
			ImGui::TextDisabled("Drag the scene translation gizmo to move every path point.");
	}

	for (std::size_t index = 0; index < path.points.size(); ++index)
	{
		const std::string label = "Point " + std::to_string(index + 1);
		if (ImGui::Selectable(label.c_str(), cameraPath.SelectedPoint() == static_cast<int>(index)))
		{
			cameraPath.SelectPoint(static_cast<int>(index));
			if (m_engineCameraFollow)
				m_followPathPosition = static_cast<float>(index);
		}
	}

	const int editedPoint = cameraPath.SelectedPoint();
	if (editedPoint >= 0 && editedPoint < static_cast<int>(path.points.size()))
	{
		CameraPathPoint& point = path.points[static_cast<std::size_t>(editedPoint)];
		ImGui::Separator();
		EngineGuiWidgets::Vector3Editor("Position", point.position, 0.1f);
		ImGui::Checkbox("Look At Player", &point.lookAtPlayer);
		if (!point.lookAtPlayer)
		{
			EngineGuiWidgets::Vector3Editor("Facing", point.facing, 0.01f);
			if (ImGui::Button("Capture Editor Camera Rotation"))
			{
				point.facing = Root::Current().Render().GetEngineCamera().GetFacing();
			}
		}
		ImGui::Checkbox("Island", &point.island);
		if (point.island)
		{
			bool cameraSelected = !cameraPath.TriggerSelected();
			bool triggerSelected = cameraPath.TriggerSelected();
			if (ImGui::Checkbox("Camera", &cameraSelected) && cameraSelected)
			{
				cameraPath.SelectCamera();
			}
			ImGui::SameLine();
			if (ImGui::Checkbox("Trigger", &triggerSelected) && triggerSelected)
			{
				cameraPath.SelectTrigger();
			}
			EngineGuiWidgets::Vector3Editor("Trigger Position", point.triggerPosition, 0.1f);
			float triggerRadius = point.triggerRadius;
			if (EngineGuiWidgets::LabeledFloat("Trigger Radius", triggerRadius, 0.1f, 0.0f, 10000.0f))
			{
				point.triggerRadius = triggerRadius;
			}
		}
		if (ImGui::Button("Capture Editor Camera Position"))
		{
			point.position = Root::Current().Render().GetEngineCamera().GetPosition();
		}
	}
}

bool CameraWindow::UpdateEngineCameraFollow(const CameraPathCreator& cameraPath, const Scene* scene, EngineCamera& camera)
{
	const CameraPathData& path = cameraPath.Data();
	if (!m_engineCameraFollow || path.points.empty())
		return false;

	const int selectedPoint = cameraPath.SelectedPoint();
	const std::size_t lastPoint = path.points.size() - 1;
	if (selectedPoint != m_followSelectedPoint)
	{
		m_followSelectedPoint = selectedPoint;
		if (selectedPoint >= 0 && static_cast<std::size_t>(selectedPoint) <= lastPoint)
			m_followPathPosition = static_cast<float>(selectedPoint);
	}
	m_followPathPosition = glm::clamp(m_followPathPosition, 0.0f, static_cast<float>(lastPoint));
	const std::size_t pointIndex = static_cast<std::size_t>(m_followPathPosition);
	const float fraction = m_followPathPosition - static_cast<float>(pointIndex);
	const CameraPathPoint& first = path.points[pointIndex];
	const CameraPathPoint& next = path.points[std::min(pointIndex + 1, lastPoint)];
	const glm::vec3 position = fraction > 0.0f
		? EvaluateCameraPathSegment(path, pointIndex, fraction)
		: first.position;

	Entity* player = nullptr;
	if (scene && (first.lookAtPlayer || next.lookAtPlayer))
	{
		for (const auto& entity : scene->Objects())
		{
			if (entity && entity->GetCapability<IPlayerControlled>())
			{
				player = entity.get();
				break;
			}
		}
	}
	const glm::vec3 playerPosition = player ? player->WorldCenterPosition() : glm::vec3(0.0f);
	const auto directionAt = [&](const CameraPathPoint& point)
	{
		if (point.lookAtPlayer && player)
		{
			const glm::vec3 direction = playerPosition - position;
			if (glm::dot(direction, direction) > 1e-8f)
				return glm::normalize(direction);
		}
		return glm::dot(point.facing, point.facing) > 1e-8f
			? glm::normalize(point.facing)
			: camera.GetFacing();
	};
	const glm::vec3 firstFacing = directionAt(first);
	const glm::vec3 facing = glm::mix(firstFacing, directionAt(next), fraction);
	camera.SetPose(position, glm::dot(facing, facing) > 1e-8f ? facing : firstFacing);
	return true;
}
