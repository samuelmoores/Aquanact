// AQUA_REGISTER_COMPONENT CharacterEditor CharacterEditor.h
#include "CharacterEditor.h"

#include "Engine/Core/Entity.h"
#include "Engine/Core/EngineCamera.h"
#include "Engine/Core/EventManager.h"
#include "Engine/Core/PathedCamera.h"
#include "Engine/Core/PhysicsWorld.h"
#include "Engine/Core/RenderManager.h"
#include "Engine/Core/Root.h"
#include "Engine/Core/Scene.h"
#include "Engine/Core/SceneManager.h"
#include "Engine/Core/TriggerSphere.h"
#include "PlayerController.h"

#include <imgui.h>
#include <algorithm>
#include <cmath>

std::vector<ComponentProperty> CharacterEditor::Properties() const
{
	return {
		// Keep the existing serialized key so previously authored CharacterEditor
		// placement data continues to load into the new transform control.
		EditableProperty("playerOffset", "Player Position", &CharacterEditor::m_playerPosition),
		EditableProperty("playerRotation", "Player Rotation (degrees)", &CharacterEditor::m_playerRotation),
		EditableProperty("cameraPosition", "Camera Position", &CharacterEditor::m_cameraPosition),
		EditableProperty("cameraRotation", "Camera Rotation (degrees)", &CharacterEditor::m_cameraRotation)
	};
}

bool CharacterEditor::DrawEditorProperties()
{
	ImGui::InputFloat3("Player Position", &m_playerPosition.x);
	ImGui::InputFloat3("Player Rotation (degrees)", &m_playerRotation.x);
	if (ImGui::Button("Match Player Transform"))
	{
		Scene* scene = Root::Current().Scenes().ActiveLevel();
		Entity* player = nullptr;
		if (scene)
		{
			for (const auto& entity : scene->Objects())
			{
				if (entity && entity->GetComponent<PlayerController>())
				{
					player = entity.get();
					break;
				}
			}
		}
		if (player)
		{
			m_playerPosition = player->Position();
			m_playerRotation = glm::degrees(player->Rotation());
		}
	}

	ImGui::Separator();
	ImGui::InputFloat3("Camera Position", &m_cameraPosition.x);
	ImGui::InputFloat3("Camera Rotation (degrees)", &m_cameraRotation.x);
	if (ImGui::Button("Match Engine Camera Transform"))
	{
		const EngineCamera& camera = Root::Current().Render().GetEngineCamera();
		const glm::vec3 facing = glm::normalize(camera.GetFacing());
		m_cameraPosition = camera.GetPosition();
		m_cameraRotation = glm::vec3(
			glm::degrees(std::asin(glm::clamp(facing.y, -1.0f, 1.0f))),
			glm::degrees(std::atan2(facing.z, facing.x)),
			0.0f);
	}
	return true;
}

bool CharacterEditor::GetEditorCameraPose(glm::vec3& position, glm::vec3& facing, glm::vec3& up) const
{
	const float pitch = glm::radians(m_cameraRotation.x);
	const float yaw = glm::radians(m_cameraRotation.y);
	const float roll = glm::radians(m_cameraRotation.z);
	facing = glm::normalize(glm::vec3(
		std::cos(pitch) * std::cos(yaw),
		std::sin(pitch),
		std::cos(pitch) * std::sin(yaw)));
	position = m_cameraPosition;
	glm::vec3 referenceUp(0.0f, 1.0f, 0.0f);
	glm::vec3 right = glm::cross(facing, referenceUp);
	if (glm::dot(right, right) <= 1e-8f)
	{
		referenceUp = glm::vec3(0.0f, 0.0f, 1.0f);
		right = glm::cross(facing, referenceUp);
	}
	right = glm::normalize(right);
	const glm::vec3 zeroRollUp = glm::normalize(glm::cross(right, facing));
	up = glm::normalize(zeroRollUp * std::cos(roll) + right * std::sin(roll));
	return true;
}


void CharacterEditor::startUp(Entity& owner)
{
	if (Scene* scene = Root::Current().Scenes().ActiveLevel())
	{
		for (const auto& entity : scene->Objects())
		{
			if (entity && entity->GetComponent<PlayerController>())
			{
				m_player = entity.get();
				break;
			}
		}
	}

	if (TriggerSphere* trigger = owner.GetComponent<TriggerSphere>())
	{
		m_triggered = trigger->Triggered();
		Root::Current().Events().GetEvent(trigger->BindableValueChannel("Triggered")).Subscribe(this,
			[this, trigger]() { m_triggered = trigger->Triggered(); });
	}
	Root::Current().Events().GetEvent("Player.InteractPressed").Subscribe(this,
		[this]() { OnInteractPressed(); });
}

void CharacterEditor::OnInteractPressed()
{
	if (m_open)
		SetOpen(false);
	else if (m_triggered && m_player)
		SetOpen(true);
}

Camera* CharacterEditor::RuntimeCameraOverride()
{
	if (!m_open && !m_cameraRestorePending)
		return nullptr;

	PathedCamera& camera = Root::Current().Render().GetPathedCamera();
	if (m_cameraRestorePending)
	{
		camera.SetPose(m_returnCameraPosition, m_returnCameraFacing, m_returnCameraUp);
		m_cameraRestorePending = false;
		m_hasReturnCameraPose = false;
		return &camera;
	}

	glm::vec3 position;
	glm::vec3 facing;
	glm::vec3 up;
	GetEditorCameraPose(position, facing, up);
	camera.SetPose(position, facing, up);
	return &camera;
}

void CharacterEditor::SetOpen(bool open)
{
	if (m_open == open)
		return;

	if (open)
	{
		PathedCamera& camera = Root::Current().Render().GetPathedCamera();
		m_returnCameraPosition = camera.GetPosition();
		m_returnCameraFacing = camera.GetFacing();
		m_returnCameraUp = camera.GetUp();
		m_hasReturnCameraPose = true;
		m_cameraRestorePending = false;
	}
	else
	{
		m_cameraRestorePending = m_hasReturnCameraPose;
	}
	m_open = open;
	if (m_open)
	{
		if (m_player)
		{
			m_player->Move(m_playerPosition - m_player->Position());
			m_player->SetRotation(glm::radians(m_playerRotation));
			PhysicsWorld::Instance().Update(*m_player);
		}
	}
	DispatchBindableValueChanged("IsOpen");
}
