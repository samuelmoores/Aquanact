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
	PathedCamera& pathedCamera = Root::Current().Render().GetPathedCamera();

	if (ImGui::CollapsingHeader("Transform"))
	{
		ImGui::Indent();
		if (ImGui::Button("Add Point"))
			cameraPath.AddPoint(Root::Current().Render().GetEngineCamera().GetPosition());
		const bool entirePathSelected = cameraPath.MoveEntirePathGizmo();
		const int selectedPointBeforeTransform = cameraPath.SelectedPoint();
		const char* selectionLabel = entirePathSelected ? "Entire Path" : "<Select Point>";
		if (!entirePathSelected && selectedPointBeforeTransform >= 0 &&
			selectedPointBeforeTransform < static_cast<int>(path.points.size()))
		{
			const std::string& name = path.points[static_cast<std::size_t>(selectedPointBeforeTransform)].name;
			selectionLabel = name.empty() ? "Point" : name.c_str();
		}
		ImGui::SetNextItemWidth(220.0f);
		ImGui::BeginDisabled(path.points.empty());
		if (ImGui::BeginCombo("Selection", selectionLabel))
		{
			const bool selectedEntirePath = cameraPath.MoveEntirePathGizmo();
			if (ImGui::Selectable("Entire Path", selectedEntirePath))
				cameraPath.SetMoveEntirePathGizmo(true);
			if (selectedEntirePath)
				ImGui::SetItemDefaultFocus();
			for (std::size_t index = 0; index < path.points.size(); ++index)
			{
				const CameraPathPoint& point = path.points[index];
				const std::string pointLabel = (point.name.empty() ? "Point " + std::to_string(index + 1) : point.name)
					+ "##CameraPathPoint" + std::to_string(index);
				const bool selected = !cameraPath.MoveEntirePathGizmo() &&
					cameraPath.SelectedPoint() == static_cast<int>(index);
				if (ImGui::Selectable(pointLabel.c_str(), selected))
				{
					cameraPath.SelectPoint(static_cast<int>(index));
					if (m_engineCameraFollow)
						m_followPathPosition = static_cast<float>(index);
				}
				if (selected)
					ImGui::SetItemDefaultFocus();
			}
			ImGui::EndCombo();
		}
		ImGui::EndDisabled();

		if (!cameraPath.MoveEntirePathGizmo() && cameraPath.SelectedPoint() >= 0 && cameraPath.SelectedPoint() < static_cast<int>(path.points.size()))
		{
			CameraPathPoint& point = path.points[static_cast<std::size_t>(cameraPath.SelectedPoint())];
			EngineGuiWidgets::Vector3Editor("Position", point.position, 0.1f);
			if (ImGui::Button("Capture Editor Position"))
				point.position = Root::Current().Render().GetEngineCamera().GetPosition();
		}
		ImGui::Unindent();
	}
	if (ImGui::CollapsingHeader("Preview"))
	{
		ImGui::Indent();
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
		int followSharpnessPreset = ClosestFollowSharpnessPreset(pathedCamera.FollowSharpness());
		if (ImGui::BeginCombo("Follow Sharpness", kFollowSharpnessPresets[followSharpnessPreset].label))
		{
			for (int index = 0; index < static_cast<int>(kFollowSharpnessPresets.size()); ++index)
			{
				const bool selected = followSharpnessPreset == index;
				if (ImGui::Selectable(kFollowSharpnessPresets[index].label, selected))
					pathedCamera.SetFollowSharpness(kFollowSharpnessPresets[index].value);
				if (selected)
					ImGui::SetItemDefaultFocus();
			}
			ImGui::EndCombo();
		}
		ImGui::Unindent();
	}

	int selectedPoint = cameraPath.SelectedPoint();
	if (!cameraPath.MoveEntirePathGizmo() && selectedPoint >= 0 && selectedPoint < static_cast<int>(path.points.size()))
	{
		CameraPathPoint& point = path.points[static_cast<std::size_t>(selectedPoint)];
		if (ImGui::CollapsingHeader("Point"))
		{
			ImGui::Indent();
			if (m_nameEditPoint != selectedPoint)
			{
				m_nameEditPoint = selectedPoint;
				std::snprintf(m_pointNameBuffer.data(), m_pointNameBuffer.size(), "%s", point.name.c_str());
			}
			if (ImGui::InputText("Name", m_pointNameBuffer.data(), m_pointNameBuffer.size(), ImGuiInputTextFlags_EnterReturnsTrue))
				cameraPath.RenamePoint(static_cast<std::size_t>(selectedPoint), m_pointNameBuffer.data());
			if (ImGui::Button("Delete Point"))
			{
				cameraPath.RemovePoint(static_cast<std::size_t>(selectedPoint));
				m_nameEditPoint = -1;
				if (m_engineCameraFollow)
				{
					m_followPathPosition = static_cast<float>(std::max(cameraPath.SelectedPoint(), 0));
					if (path.points.empty())
						m_engineCameraFollow = false;
				}
				ImGui::Unindent();
				return;
			}

			ImGui::Checkbox("Look At Player", &point.lookAtPlayer);
			if (!point.lookAtPlayer)
			{
				EngineGuiWidgets::Vector3Editor("Direction", point.facing, 0.01f);
				if (ImGui::Button("Capture Editor Rotation"))
					point.facing = Root::Current().Render().GetEngineCamera().GetFacing();
			}
			ImGui::Separator();
			ImGui::Checkbox("Island Camera Point", &point.island);
			if (point.island)
			{
				bool cameraSelected = !cameraPath.TriggerSelected();
				bool triggerSelected = cameraPath.TriggerSelected();
				if (ImGui::Checkbox("Move Camera Point", &cameraSelected) && cameraSelected)
					cameraPath.SelectCamera();
				ImGui::SameLine();
				if (ImGui::Checkbox("Move Trigger", &triggerSelected) && triggerSelected)
					cameraPath.SelectTrigger();
				EngineGuiWidgets::Vector3Editor("Trigger Position", point.triggerPosition, 0.1f);
				float triggerRadius = point.triggerRadius;
				if (EngineGuiWidgets::LabeledFloat("Trigger Radius", triggerRadius, 0.1f, 0.0f, 10000.0f))
					point.triggerRadius = triggerRadius;
			}
			ImGui::Unindent();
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
