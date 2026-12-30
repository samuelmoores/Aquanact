// AQUA_REGISTER_COMPONENT PlayerController PlayerController.h
#include "PlayerController.h"

#include "Engine/Core/EntityStateMachine.h"
#include "Engine/Core/Entity.h"
#include "Engine/Core/EventManager.h"
#include "Engine/Core/Pickup.h"
#include "Engine/Core/Scene.h"
#include "Engine/Core/SceneManager.h"
#include "Engine/Core/Debug.h"
#include "Engine/Core/Root.h"
#include "Engine/Core/InputManager.h"
#include "Engine/Core/RenderManager.h"
#include "Engine/Core/MathUtils.h"

#include <algorithm>
#include <glm/gtc/matrix_transform.hpp>
#include <cmath>

namespace
{
	Entity* FindSceneEntity(unsigned int entityId)
	{
		if (entityId == 0)
			return nullptr;
		Scene* scene = Root::Current().Scenes().ActiveLevel();
		if (!scene)
			return nullptr;
		for (const std::unique_ptr<Entity>& entity : scene->Objects())
			if (entity && entity->Id() == entityId)
				return entity.get();
		return nullptr;
	}

	// Build a normalized camera-relative movement basis. If the camera is in a
	// degenerate orientation, fall back to world axes so movement still works.
	glm::vec3 CameraForwardVector()
	{
		glm::vec3 forward = Root::Current().Render().GetPathedCamera().GetFacing();
		forward.y = 0.0f;
		if (glm::length(forward) <= 0.0001f)
		{
			return glm::vec3(0.0f, 0.0f, 1.0f);
		}
		return glm::normalize(forward);
	}

	glm::vec3 CameraRightVector(const glm::vec3& forward)
	{
		glm::vec3 right = glm::cross(forward, glm::vec3(0.0f, 1.0f, 0.0f));
		if (glm::length(right) <= 0.0001f)
		{
			return glm::vec3(1.0f, 0.0f, 0.0f);
		}
		return glm::normalize(right);
	}

	glm::vec3 BuildWorldMovement(const glm::vec2& move2D, const glm::vec3& forward)
	{
		const glm::vec3 right = CameraRightVector(forward);

		glm::vec3 movement = forward * move2D.y + right * move2D.x;
		movement.y = 0.0f;
		return movement;
	}

	void FaceMovementDirection(Entity& owner, const glm::vec3& direction,
		float modelForwardYawOffset, float turnSpeed, float dt)
	{
		// Rotation follows live input both on the ground and in the air.
		if (turnSpeed <= 0.0f)
		{
			return;
		}

		const float targetYaw = std::atan2(direction.x, direction.z) - modelForwardYawOffset;
		const float currentYaw = owner.Rotation().y;
		const float yawDelta = MathUtils::ShortestAngleDelta(currentYaw, targetYaw);
		const float maxStep = std::max(0.0f, turnSpeed) * dt;
		const float nextYaw = currentYaw + std::clamp(yawDelta, -maxStep, maxStep);
		owner.SetRotation(glm::vec3(owner.Rotation().x, nextYaw, owner.Rotation().z));
	}

}

void PlayerController::SetPickupInRange(Entity& pickup, bool inRange)
{
	const Pickup* pickupComponent = pickup.GetComponent<Pickup>();
	if (inRange)
	{
		if (!pickupComponent || !pickupComponent->Enabled())
			return;
		if (std::find(m_pickupsInRangeEntityIds.begin(), m_pickupsInRangeEntityIds.end(), pickup.Id())
			== m_pickupsInRangeEntityIds.end())
			m_pickupsInRangeEntityIds.push_back(pickup.Id());
	}
	else
		m_pickupsInRangeEntityIds.erase(std::remove(m_pickupsInRangeEntityIds.begin(),
			m_pickupsInRangeEntityIds.end(), pickup.Id()), m_pickupsInRangeEntityIds.end());
}

void PlayerController::OnTriggerEnter(Entity& triggerOwner)
{
	SetPickupInRange(triggerOwner, true);
}

void PlayerController::OnTriggerExit(Entity& triggerOwner)
{
	SetPickupInRange(triggerOwner, false);
}

std::vector<ComponentProperty> PlayerController::Properties() const
{
	return {
		EditableProperty("moveSpeed", "Move Speed", &PlayerController::m_moveSpeed),
		EditableProperty("turnSpeed", "Turn Speed", &PlayerController::m_turnSpeed),
		EditableProperty("maxSlopeAngle", "Max Slope Angle (degrees)", &PlayerController::m_maxSlopeAngle, {{0.0f, 89.0f}})
	};
}

bool PlayerController::RestoreLegacyProperties(const std::vector<std::string>& fields)
{
	try
	{
		if (fields.size() > 1) SetMoveSpeed(std::stof(fields[1]));
		if (fields.size() > 2) SetTurnSpeed(std::stof(fields[2]));
		return true;
	}
	catch (const std::exception&)
	{
		return false;
	}
}

void PlayerController::PreserveCameraDirection(const glm::vec3& direction)
{
	glm::vec3 horizontalDirection = direction;
	horizontalDirection.y = 0.0f;
	if (std::isfinite(horizontalDirection.x) && std::isfinite(horizontalDirection.z) &&
		glm::dot(horizontalDirection, horizontalDirection) > 1e-8f)
	{
		m_cameraDirectionOverride = glm::normalize(horizontalDirection);
		m_hasCameraDirectionOverride = true;
	}
}

float PlayerController::GravityScale() const
{
	// Increase gravity during both halves of the jump so the full arc completes
	// faster. The stronger downward scale still makes the descent decisive.
	return m_velocity.y > 0.0f ? 1.875f : 5.0f;
}

void PlayerController::TryJump(const InputManager& input)
{
	// Step 1: accept only a new Jump press while grounded. This prevents held
	// input from creating repeated jumps and leaves landing to the physics code.
	if (!input.WasPressed("Jump"))
	{
		return;
	}

	// Leave the grounded state before applying vertical launch velocity. The
	// physics controller owns the authoritative grounded result; animation state
	// names must not veto a valid jump impulse.
	// MoveWithPhysics() clears vertical velocity while grounded, so this order is
	// required for the jump impulse to survive the movement step.
	m_grounded = false;
	m_velocity.y = m_jumpSpeed;

}

bool PlayerController::InteractPressed() const
{
	const InputManager& input = m_inputActions ? *m_inputActions : Root::Current().InputActions();
	return input.WasPressed("Interact");
}

void PlayerController::startUp(Entity& owner)
{
	Controller::startUp(owner);
	m_wantsToMove = false;
	m_isHolding = false;
	m_pickupsInRangeEntityIds.clear();
	m_heldPickupEntityId = 0;
	m_movementLocked = false;
	// The mesh's authored facing can be rotated relative to local +Z. Capture
	// that X/Z correction once so yaw turns align the visible model with travel.
	const glm::vec3 authoredRotation = owner.Rotation();
	glm::mat4 authoredFacing(1.0f);
	authoredFacing = glm::rotate(authoredFacing, authoredRotation.x, glm::vec3(1.0f, 0.0f, 0.0f));
	authoredFacing = glm::rotate(authoredFacing, authoredRotation.z, glm::vec3(0.0f, 0.0f, 1.0f));
	const glm::vec3 modelForward = glm::vec3(authoredFacing * glm::vec4(0.0f, 0.0f, 1.0f, 0.0f));
	if (glm::dot(glm::vec2(modelForward.x, modelForward.z), glm::vec2(modelForward.x, modelForward.z)) > 1e-8f)
		m_modelForwardYawOffset = std::atan2(modelForward.x, modelForward.z);
	m_inputActions = &Root::Current().InputActions();
}


void PlayerController::FirstFrame(Entity& owner)
{
	m_entityState = owner.GetComponent<EntityStateMachine>();
	if (!m_entityState || m_entityState->FindAnimationIndex("sam_die.fbx") < 0)
		return;

	const bool hasDeathState = std::any_of(
		m_entityState->States().begin(), m_entityState->States().end(),
		[](const EntityStateMachine::State& state) { return state.name == "death"; });
	if (!hasDeathState)
	{
		const int deathClipIndex = m_entityState->FindAnimationIndex("sam_die.fbx");
		m_entityState->AddState(
			"death",
			m_entityState->AnimationNames()[static_cast<std::size_t>(deathClipIndex)],
			true,
			true,
			false,
			{},
			true,
			false);
	}
}

void PlayerController::Move(Entity& owner, const glm::vec2& move2D, float dt)
{
	const glm::vec3 cameraForward = m_hasCameraDirectionOverride
		? m_cameraDirectionOverride
		: CameraForwardVector();
	const glm::vec3 worldMovement = BuildWorldMovement(move2D, cameraForward);
	const bool hasMovement = glm::length(worldMovement) > 0.0001f;

	if (hasMovement)
	{
		FaceMovementDirection(owner, worldMovement, m_modelForwardYawOffset, m_turnSpeed, dt);
	}

	// Controller::Move expects a horizontal X/Z vector. Convert the
	// camera-relative world direction back into that shared representation.
	Controller::Move(owner, glm::vec2(worldMovement.x, worldMovement.z), dt);
}


void PlayerController::Update(Entity& owner, float dt)
{
	const InputManager& input = m_inputActions ? *m_inputActions : Root::Current().InputActions();
	if (InteractPressed())
	{
		Root::Current().Events().Dispatch("Player.InteractPressed");
		if (m_heldPickupEntityId != 0)
		{
			const std::vector<Entity*> children = owner.Children();
			for (Entity* child : children)
				if (child && child->Id() == m_heldPickupEntityId)
				{
					child->Detach(true);
					break;
				}
			m_heldPickupEntityId = 0;
			m_isHolding = false;
		}
		else
		{
			Entity* pickupEntity = nullptr;
			const Pickup* pickup = nullptr;
			for (unsigned int pickupId : m_pickupsInRangeEntityIds)
			{
				Entity* candidate = FindSceneEntity(pickupId);
				const Pickup* candidatePickup = candidate ? candidate->GetComponent<Pickup>() : nullptr;
				if (candidatePickup && candidatePickup->Enabled())
				{
					pickupEntity = candidate;
					pickup = candidatePickup;
					break;
				}
			}
			if (pickupEntity && pickup
				&& pickupEntity->AttachToSocket(owner, pickup->AttachmentSocketName(),
					pickup->AttachmentPositionOffset(), pickup->AttachmentRotationOffset()))
			{
				m_heldPickupEntityId = pickupEntity->Id();
				m_isHolding = true;
			}
		}
	}
	const glm::vec2 move2D = input.VectorValue("Move");
	m_wantsToMove = glm::length(move2D) > 0.0001f;
	if (!m_wantsToMove)
	{
		m_hasCameraDirectionOverride = false;
	}
	if (m_movementLocked)
	{
		m_wantsToMove = false;
		m_hasCameraDirectionOverride = false;
		Controller::Update(owner, dt);
		Move(owner, glm::vec2(0.0f), dt);
		return;
	}

	if (m_entityState && m_entityState->CurrentStateBlocksMovement())
	{
		// Blocking locomotion must not block gravity, ground probing, or landing.
		// Otherwise Jump/Landing/Punch can freeze the controller's last grounded
		// value and leave the animation state machine stuck in an airborne state.
		Controller::Update(owner, dt);
		Move(owner, glm::vec2(0.0f), dt);
		return;
	}

	// A jump can only be requested after state-based movement blocking has been
	// handled. This prevents attacks or other blocking states from launching.
	TryJump(input);
	Controller::Update(owner, dt);
	// Use live input for horizontal movement and facing throughout the jump.
	Move(owner, move2D, dt);
}
