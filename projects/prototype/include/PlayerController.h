#pragma once

#include "Engine/Core/Controller.h"
#include "Engine/Core/InteractionCapabilities.h"

#include <algorithm>
#include <vector>

class Input;
class InputManager;
class EntityStateMachine;

// Game-specific input controller for the player-controlled entity.
class PlayerController final : public Controller, public IPlayerControlled
{
public:
	PlayerController() = default;

	// Component identity and runtime entry points.
	const char* Name() const override { return "PlayerController"; }
	int TeamId() const override { return 1; }
	void startUp(Entity& owner) override;
	void FirstFrame(Entity& owner) override;
	void Update(Entity& owner, float dt) override;

	// Editor-facing tuning values.
	float TurnSpeed() const { return m_turnSpeed; }
	void SetTurnSpeed(float turnSpeed) { m_turnSpeed = turnSpeed; }
	float MaxSlopeAngle() const { return m_maxSlopeAngle; }
	void SetMaxSlopeAngle(float angle) { m_maxSlopeAngle = std::clamp(angle, 0.0f, 89.0f); }
	bool WantsToMove() const { return m_wantsToMove; }
	bool IsHolding() const { return m_isHolding; }
	void SetHolding(bool holding) { m_isHolding = holding; }
	void SetPickupInRange(Entity& pickup, bool inRange);
	void OnTriggerEnter(Entity& triggerOwner) override;
	void OnTriggerExit(Entity& triggerOwner) override;
	bool MovementLocked() const { return m_movementLocked; }
	void SetMovementLocked(bool locked) { m_movementLocked = locked; }

	// Bindable player-controller settings shown in the editor.
	// Keep this list limited to stable gameplay tuning values that are useful to inspect or edit.
	#define PLAYER_CONTROLLER_BINDABLES(VALUE, FUNCTION) \
		FUNCTION(IsMoving) \
		FUNCTION(WantsToMove) \
		FUNCTION(IsHolding) \
		FUNCTION(IsGrounded) \
		FUNCTION(IsRising) \
		VALUE(m_moveSpeed) \
		VALUE(m_turnSpeed) \
		VALUE(m_maxSlopeAngle) 
	AQUA_DECLARE_BINDABLES(PLAYER_CONTROLLER_BINDABLES)
	#undef PLAYER_CONTROLLER_BINDABLES

	// Cached references to the systems this controller reads from every frame.
	void SetInputDevice(const Input& input) { m_inputDevice = &input; }
	const Input* InputDevice() const { return m_inputDevice; }
	void SetInputActions(const InputManager& inputActions) { m_inputActions = &inputActions; }
	const InputManager* InputActions() const { return m_inputActions; }
	void PreserveCameraDirection(const glm::vec3& direction) override;
	std::vector<ComponentProperty> Properties() const override;
	bool RestoreLegacyProperties(const std::vector<std::string>& fields) override;

private:
	float GravityScale() const override;
	float MaxWalkableSlopeAngle() const override { return m_maxSlopeAngle; }

	void TryJump(const InputManager& input);
	void Move(Entity& owner, const glm::vec2& move2D, float dt);

	// Trigger

	// External input sources.
	const Input* m_inputDevice = nullptr;
	const InputManager* m_inputActions = nullptr;
	EntityStateMachine* m_entityState = nullptr;
	bool m_wantsToMove = false;
	bool m_isHolding = false;
	std::vector<unsigned int> m_pickupsInRangeEntityIds;
	unsigned int m_heldPickupEntityId = 0;
	bool m_movementLocked = false;
	glm::vec3 m_cameraDirectionOverride{0.0f};
	bool m_hasCameraDirectionOverride = false;

	// Player-specific tuning.
	float m_modelForwardYawOffset = 0.0f;
	float m_turnSpeed = 8.0f;
	float m_jumpSpeed = 840.0f;
	float m_maxSlopeAngle = 45.0f;
};

