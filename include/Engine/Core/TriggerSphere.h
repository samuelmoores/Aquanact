#pragma once

#include "Engine/Core/Component.h"

#include <glm/glm.hpp>
#include <string>
#include <unordered_set>
#include <vector>

class Entity;

enum class TriggerSphereMode : int
{
	UI = 0,
	Gameplay = 1,
	Attach = 2
};

class TriggerSphere : public Component {
public:
	const char* Name() const override { return "TriggerSphere"; }
	void startUp(Entity& owner) override;
	void Update(Entity& owner, float deltaTime) override;
	void ClearOverlaps(Entity& owner, bool reportEnd);
	void ForgetOverlappingActor(Entity& owner, Entity& actor);

	void SetRadius(float radius);
	float Radius() const { return m_radius; }
	const glm::vec3& PositionOffset() const { return m_positionOffset; }
	void SetPositionOffset(const glm::vec3& offset) { m_positionOffset = offset; }
	glm::vec3 WorldPosition(Entity& owner) const;

	void SetEnabled(bool enabled) { m_enabled = enabled; }
	bool Enabled() const { return m_enabled; }
	bool HasMode(TriggerSphereMode mode) const;
	const std::vector<TriggerSphereMode>& Modes() const { return m_modes; }
	void AddMode(Entity& owner, TriggerSphereMode mode);
	void RemoveMode(Entity& owner, TriggerSphereMode mode);
	void SetModes(Entity& owner, std::vector<TriggerSphereMode> modes);
	void SetMode(Entity& owner, TriggerSphereMode mode);
	const std::string& AttachSocketName() const { return m_attachSocketName; }
	void SetAttachSocketName(Entity& owner, std::string socketName);
	bool Triggered() const { return m_triggered; }
	const std::string& PromptWidgetName() const { return m_promptWidgetName; }
	void SetPromptWidgetName(Entity& owner, std::string widgetName);
	bool TriggeringActorFilterEnabled() const { return m_triggeringActorFilterEnabled; }
	void SetTriggeringActorFilterEnabled(bool enabled) { m_triggeringActorFilterEnabled = enabled; }
	const std::vector<std::string>& TriggeringActorNames() const { return m_triggeringActorNames; }
	void SetTriggeringActorNames(std::vector<std::string> actorNames);
	void SetTriggeringActorAllowed(const std::string& actorName, bool allowed);

	// Override these in a specialized trigger class, or implement the base
	// methods in TriggerSphere.cpp for behavior shared by all trigger spheres.
	virtual void OnEntityEnter(Entity& triggerOwner, Entity& enteringEntity);
	virtual void OnEntityExit(Entity& triggerOwner, Entity& leavingEntity);

	#define TRIGGER_SPHERE_BINDABLES(VALUE, FUNCTION) \
		VALUE(m_radius) \
		VALUE(m_enabled) \
		FUNCTION(Triggered)
	AQUA_DECLARE_BINDABLES(TRIGGER_SPHERE_BINDABLES)
	#undef TRIGGER_SPHERE_BINDABLES

private:
	void AttachOverlappingActors(Entity& owner);
	void DetachSocketAttachedActors(Entity& owner);
	float m_radius = 90.0f;
	glm::vec3 m_positionOffset{0.0f};
	bool m_enabled = true;
	std::vector<TriggerSphereMode> m_modes;
	bool m_triggered = false;
	std::string m_promptWidgetName = "interact";
	std::string m_attachSocketName;
	bool m_triggeringActorFilterEnabled = false;
	std::vector<std::string> m_triggeringActorNames;
	std::unordered_set<Entity*> m_overlapping;
	std::unordered_set<unsigned int> m_socketAttachedActorIds;
};
