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
	Gameplay = 1
};

class TriggerSphere : public Component {
public:
	const char* Name() const override { return "TriggerSphere"; }
	void startUp(Entity& owner) override;
	void Update(Entity& owner, float deltaTime) override;

	void SetRadius(float radius);
	float Radius() const { return m_radius; }
	const glm::vec3& PositionOffset() const { return m_positionOffset; }
	void SetPositionOffset(const glm::vec3& offset) { m_positionOffset = offset; }
	glm::vec3 WorldPosition(Entity& owner) const;

	void SetEnabled(bool enabled) { m_enabled = enabled; }
	bool Enabled() const { return m_enabled; }
	TriggerSphereMode Mode() const { return m_mode; }
	void SetMode(Entity& owner, TriggerSphereMode mode);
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
	float m_radius = 90.0f;
	glm::vec3 m_positionOffset{0.0f};
	bool m_enabled = true;
	TriggerSphereMode m_mode = TriggerSphereMode::UI;
	bool m_triggered = false;
	std::string m_promptWidgetName = "interact";
	bool m_triggeringActorFilterEnabled = false;
	std::vector<std::string> m_triggeringActorNames;
	std::unordered_set<Entity*> m_overlapping;
};
