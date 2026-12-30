// AQUA_REGISTER_COMPONENT CharacterEditor CharacterEditor.h
#include "CharacterEditor.h"

#include "Engine/Core/Entity.h"
#include "Engine/Core/Debug.h"
#include "Engine/Core/EngineCamera.h"
#include "Engine/Core/Input.h"
#include "Engine/Core/PathedCamera.h"
#include "Engine/Core/PhysicsWorld.h"
#include "Engine/Core/RenderManager.h"
#include "Engine/Core/Root.h"
#include "Engine/Core/Scene.h"
#include "Engine/Core/SceneManager.h"
#include "Engine/Core/TriggerSphere.h"
#include "PlayerController.h"

#include <GLFW/glfw3.h>
#include <imgui.h>
#include <algorithm>
#include <cmath>

namespace
{
	void LogCharacterEditor(const std::string& message);
}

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
			LogCharacterEditor("copied player transform into configured player position and rotation");
		}
		else
			LogCharacterEditor("could not match player transform: no PlayerController entity in the active scene");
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
		LogCharacterEditor("copied engine camera transform into configured camera position and rotation");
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

namespace
{
	std::string VectorText(const glm::vec3& value)
	{
		return "(" + std::to_string(value.x) + ", " + std::to_string(value.y) + ", " + std::to_string(value.z) + ")";
	}

	void LogCharacterEditor(const std::string& message)
	{
		Root::Current().Debugger().LogMessage("CharacterEditor: " + message);
	}

	bool IsDresserTriggerEntity(const Entity& entity)
	{
		const bool dresserNamed = entity.Name().find("dresser") != std::string::npos
			|| entity.Name().find("drawer") != std::string::npos;
		const TriggerSphere* trigger = entity.GetComponent<TriggerSphere>();
		return dresserNamed && trigger && trigger->Enabled() && trigger->HasMode("Interact");
	}
}

void CharacterEditor::Update(Entity& owner, float deltaTime)
{
	(void)owner;
	(void)deltaTime;

	// Treat E as a press event, not a held action. This allows one press to open
	// the editor and a later press to close it without repeating either action.
	const bool ePressed = Root::Current().InputRef().KeyDown(GLFW_KEY_E);
	const bool eJustPressed = ePressed && !m_previousEPressed;
	m_previousEPressed = ePressed;
	if (eJustPressed)
		LogCharacterEditor("E pressed; current state=" + std::string(m_open ? "open" : "closed"));

	Scene* scene = Root::Current().Scenes().ActiveLevel();
	if (!scene)
	{
		if (eJustPressed)
			LogCharacterEditor("no active scene; cannot check the dresser trigger");
		SetOpen(false);
		return;
	}

	// Once open, the HUD owns the interaction state. Closing does not depend on
	// the player still overlapping the trigger or the trigger remaining enabled.
	if (m_open)
	{
		if (eJustPressed)
			SetOpen(false);
		return;
	}

	// Locate the player first, then select the overlapping Interact trigger on
	// the dresser or drawer. Some scenes author that trigger on the dresser parent
	// while others place it on the drawer submesh.
	Entity* player = nullptr;
	for (const auto& entity : scene->Objects())
	{
		if (!player && entity->GetComponent<PlayerController>())
			player = entity.get();
		if (player)
			break;
	}
	if (!player)
	{
		if (eJustPressed)
			LogCharacterEditor("missing PlayerController entity in scene '" + scene->Name() + "'");
		return;
	}
	Entity* dresserTrigger = nullptr;
	for (const auto& entity : scene->Objects())
	{
		if (!entity || !IsDresserTriggerEntity(*entity))
			continue;
		if (!dresserTrigger)
			dresserTrigger = entity.get();
		if (entity->GetComponent<TriggerSphere>()->IsOverlapping(*player))
		{
			dresserTrigger = entity.get();
			break;
		}
	}
	if (!dresserTrigger)
	{
		if (eJustPressed)
			LogCharacterEditor("no enabled Interact TriggerSphere found on a dresser or drawer in scene '" + scene->Name() + "'");
		return;
	}
	if (eJustPressed)
	{
		for (const auto& entity : scene->Objects())
		{
			if (!entity)
				continue;
			const TriggerSphere* candidate = entity->GetComponent<TriggerSphere>();
			if (!candidate || !candidate->Enabled() || !candidate->HasMode("Interact"))
				continue;
			LogCharacterEditor("Interact trigger candidate='" + entity->Name() + "', center="
				+ VectorText(candidate->WorldPosition(*entity)) + ", radius=" + std::to_string(candidate->Radius())
				+ ", overlapsPlayer=" + std::string(candidate->IsOverlapping(*player) ? "true" : "false")
				+ ", triggered=" + std::string(candidate->Triggered() ? "true" : "false"));
		}
	}

	const TriggerSphere* trigger = dresserTrigger->GetComponent<TriggerSphere>();
	if (!trigger)
	{
		if (eJustPressed)
			LogCharacterEditor("drawer entity '" + dresserTrigger->Name() + "' no longer has a TriggerSphere");
		return;
	}
	if (!trigger->Enabled())
	{
		if (eJustPressed)
			LogCharacterEditor("drawer TriggerSphere on '" + dresserTrigger->Name() + "' is disabled");
		return;
	}

	// Use the trigger's own overlap snapshot so this interaction follows the same
	// state as its Triggered bindable and accounts for the trigger's actor filter.
	const Entity* playerRoot = player->TransformRoot();
	const bool playerInside = trigger->IsOverlapping(*player);
	if (eJustPressed)
	{
		// Keep a one-shot raw query beside the tracked result for diagnostics. A
		// disagreement here indicates query timing or collider registration trouble.
		const auto overlapping = PhysicsWorld::Instance().QuerySphere(
			trigger->WorldPosition(*dresserTrigger), trigger->Radius(), dresserTrigger);
		LogCharacterEditor("scene='" + scene->Name() + "', player='" + player->Name() + "', trigger='" + dresserTrigger->Name()
			+ "', triggerCenter=" + VectorText(trigger->WorldPosition(*dresserTrigger))
			+ ", radius=" + std::to_string(trigger->Radius()) + ", rawQueryEntities=" + std::to_string(overlapping.size())
			+ ", triggerTrackedOverlap=" + std::string(trigger->IsOverlapping(*player) ? "true" : "false")
			+ ", triggerTriggered=" + std::string(trigger->Triggered() ? "true" : "false")
			+ ", playerInside=" + std::string(playerInside ? "true" : "false"));
		const glm::vec3 triggerCenter = trigger->WorldPosition(*dresserTrigger);
		LogCharacterEditor("player local position=" + VectorText(player->Position())
			+ ", world position=" + VectorText(player->WorldPosition())
			+ ", transform root='" + playerRoot->Name() + "'");
		std::size_t playerColliderCount = 0;
		for (const PhysicsCollider& collider : PhysicsWorld::Instance().Colliders())
		{
			if (!collider.owner || collider.owner->TransformRoot() != playerRoot)
				continue;
			++playerColliderCount;
			const bool broadPhaseOverlap = Physics::SphereAABBOverlap(
				triggerCenter, trigger->Radius(), collider.minBounds, collider.maxBounds);
			LogCharacterEditor("player collider owner='" + collider.owner->Name()
				+ "', enabled=" + std::string(collider.enabled ? "true" : "false")
				+ ", hitbox=" + std::string(collider.isHitbox ? "true" : "false")
				+ ", shape=" + std::to_string(static_cast<int>(collider.shape))
				+ ", min=" + VectorText(collider.minBounds) + ", max=" + VectorText(collider.maxBounds)
				+ ", sphereAABBOverlap=" + std::string(broadPhaseOverlap ? "true" : "false"));
		}
		LogCharacterEditor("enabled player-root collider count=" + std::to_string(playerColliderCount));
	}

	if (playerInside && eJustPressed)
		SetOpen(true);
}

Camera* CharacterEditor::RuntimeCameraOverride()
{
	if (!m_open && !m_cameraRestorePending)
	{
		m_loggedCameraOverride = false;
		return nullptr;
	}

	PathedCamera& camera = Root::Current().Render().GetPathedCamera();
	if (m_cameraRestorePending)
	{
		camera.SetPose(m_returnCameraPosition, m_returnCameraFacing, m_returnCameraUp);
		LogCharacterEditor("restored camera pose after leaving CharacterEditor; position="
			+ VectorText(m_returnCameraPosition) + ", facing=" + VectorText(m_returnCameraFacing)
			+ ", up=" + VectorText(m_returnCameraUp));
		m_cameraRestorePending = false;
		m_hasReturnCameraPose = false;
		m_loggedCameraOverride = false;
		return &camera;
	}

	glm::vec3 position;
	glm::vec3 facing;
	glm::vec3 up;
	GetEditorCameraPose(position, facing, up);
	camera.SetPose(position, facing, up);
	if (!m_loggedCameraOverride)
	{
		LogCharacterEditor("runtime camera override active; position=" + VectorText(position)
			+ ", facing=" + VectorText(facing) + ", up=" + VectorText(up));
		m_loggedCameraOverride = true;
	}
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
		LogCharacterEditor("opening");
		LogCharacterEditor("configured player position=" + VectorText(m_playerPosition));
		LogCharacterEditor("configured player rotation degrees=" + VectorText(m_playerRotation));
		LogCharacterEditor("configured camera position=" + VectorText(m_cameraPosition));
		LogCharacterEditor("configured camera rotation degrees=" + VectorText(m_cameraRotation));
		Scene* scene = Root::Current().Scenes().ActiveLevel();
		if (scene)
		{
			for (const auto& entity : scene->Objects())
			{
				if (entity && entity->GetComponent<PlayerController>())
				{
					LogCharacterEditor("moving player '" + entity->Name() + "' from " + VectorText(entity->Position())
						+ " to " + VectorText(m_playerPosition));
					entity->Move(m_playerPosition - entity->Position());
					entity->SetRotation(glm::radians(m_playerRotation));
					PhysicsWorld::Instance().Update(*entity);
					LogCharacterEditor("player transform applied; current position=" + VectorText(entity->Position()));
					break;
				}
			}
		}
	}
	else
	{
		m_loggedCameraOverride = false;
		LogCharacterEditor("closed; IsOpen bindable changed to false");
	}
	DispatchBindableValueChanged("IsOpen");
	if (m_open)
		LogCharacterEditor("IsOpen bindable changed to true; GameGUI bindings can now show the CharacterEditor widget and hide the interact widget");
}
