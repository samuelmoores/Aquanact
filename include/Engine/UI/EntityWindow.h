#pragma once

#include "Engine/UI/EngineGuiContext.h"
#include "Engine/UI/EntityStateMachineWindow.h"

#include <string>
#include <array>

class Entity;
class Component;
class Mesh;

struct EntityComponentHeaderResult
{
	bool expanded = false;
	bool removeRequested = false;
};

struct EntityWindowResult
{
	EntityStateMachine* stateMachineToDraw = nullptr;
	bool openStateMachine = false;
	bool entityDeleted = false;
};

class EntityWindow
{
public:
	EntityWindowResult Draw(const EngineGuiFrameContext& context, bool& open) const;
	void DrawTransform(Entity& entity) const;
	void DrawSelectedSubmesh(Entity& entity, int selectedSubmeshIndex, const EngineGuiFrameContext& context) const;
	void DrawSkeletalSockets(Entity& entity, Mesh& mesh, const EngineGuiFrameContext& context) const;
	void DrawPhysics(Entity& entity, Entity& selectedComponentOwner) const;
	bool DrawStateMachineButton() const;
	bool DrawEntityMedia(Entity& owner, bool allowRemoval = false) const;
	void DrawComponentControls(Component& component) const;
	void DrawAddComponent(Entity& entity, Entity& animationOwner, bool cutscene, const EngineGuiFrameContext& context) const;
	void DrawTriggerSphereCodePopup(const EngineGuiFrameContext& context) const;
	bool DrawDeletePopup(const Entity& entity) const;
	static bool DrawRemoveComponentPopup(const Entity& entity, const Component& component, const char* popupId);
	EntityComponentHeaderResult DrawComponentHeader(Component& component) const;

	mutable std::string m_pendingTriggerClassName;
	mutable std::string m_triggerCodeStatusMessage;
	mutable unsigned int m_pendingTriggerEntityId = 0;
	mutable bool m_openTriggerCodePopupRequested = false;
	mutable const void* m_materialPathMesh = nullptr;
	mutable int m_materialPathSubmesh = -1;
	mutable std::array<char, 1024> m_baseColorPathInput{};
	mutable std::array<char, 1024> m_roughnessPathInput{};
	mutable bool m_materialPathError = false;
	mutable std::array<char, 128> m_newSocketName{};
	mutable std::string m_newSocketBoneName;

private:
	mutable EntityStateMachineMediaUiState m_stateMachineMedia;
};
