#pragma once

#include "Engine/Core/Component.h"

// Project-specific character customization interaction. It opens when the
// player presses the interaction key near the configured drawer trigger, then
// publishes IsOpen so the GameGUI can show or hide the character editor UI.
//
// The player transform is applied when the editor opens. The camera transform
// is exposed as an editor camera pose so it can be selected while authoring a
// GameGUI or camera preview; it does not replace the runtime camera.
class CharacterEditor final : public Component
{
public:
	// IsOpen is a bindable value for GameGUI visibility rules and other project
	// behaviors that need to react to the character editor's open state.
	#define CHARACTER_EDITOR_BINDABLES(VALUE, FUNCTION) \
		FUNCTION(IsOpen)
	AQUA_DECLARE_BINDABLES(CHARACTER_EDITOR_BINDABLES)
	#undef CHARACTER_EDITOR_BINDABLES

	// Stable component type name used by the project component registry and
	// serialized scene data. Keep this string unchanged for existing projects.
	const char* Name() const override { return "CharacterEditor"; }

	// Checks the active scene for the player and drawer trigger, detects a fresh
	// interaction press, and opens or closes the editor state.
	void Update(Entity& owner, float deltaTime) override;

	// Current interaction state, also exposed through the IsOpen bindable above.
	bool IsOpen() const { return m_open; }

	// Values displayed and saved by the component inspector. Position values are
	// in world units; rotation values are authored in degrees.
	std::vector<ComponentProperty> Properties() const override;
	// Draws editable transform fields with shortcuts for copying the current
	// engine camera or player transform into the configured values.
	bool DrawEditorProperties() override;

	// Returns the configured camera position and a facing direction derived from
	// the camera Euler rotation. The editor can list this as an authored pose.
	bool GetEditorCameraPose(glm::vec3& position, glm::vec3& facing, glm::vec3& up) const override;

	// While the editor is open in gameplay, reapplies the configured pose after
	// the path camera updates and returns it as the active runtime camera.
	Camera* RuntimeCameraOverride() override;

private:
	// Changes state only when needed, applies the configured player transform on
	// opening, refreshes its physics registration, and notifies bindable listeners.
	void SetOpen(bool open);

	// Runtime/editor interaction state. The previous key state is used to detect
	// a press edge, so holding the key does not repeatedly toggle the editor.
	bool m_open = false;
	bool m_previousEPressed = false;
	bool m_loggedCameraOverride = false;
	bool m_hasReturnCameraPose = false;
	bool m_cameraRestorePending = false;

	// Player transform applied when opening the editor. Entity rotations are
	// stored internally in radians, so the implementation converts these degrees
	// when applying the rotation.
	glm::vec3 m_playerPosition{0.0f};
	glm::vec3 m_playerRotation{0.0f};

	// Camera transform offered to the editor camera pose selector. Rotation uses
	// Euler degrees; the returned pose uses a normalized facing vector and world-up.
	glm::vec3 m_cameraPosition{0.0f};
	glm::vec3 m_cameraRotation{0.0f};

	// Gameplay camera pose captured just before opening the editor, restored for
	// the first frame after closing the editor's runtime camera override.
	glm::vec3 m_returnCameraPosition{0.0f};
	glm::vec3 m_returnCameraFacing{0.0f, 0.0f, 1.0f};
	glm::vec3 m_returnCameraUp{0.0f, 1.0f, 0.0f};
};
