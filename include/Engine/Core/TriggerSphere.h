#pragma once

#include "Engine/Core/Component.h"

#include <glm/glm.hpp>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

class Entity;

class TriggerSphere : public Component {
public:
	const char* Name() const override { return "TriggerSphere"; }
	// Refresh overlap bindings before the owner's state machine evaluates them.
	int ExecutionOrder() const override { return -10; }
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
	void SetDebugDrawEnabled(bool enabled) { m_debugDrawEnabled = enabled; }
	bool DebugDrawEnabled() const { return m_debugDrawEnabled; }
	bool HasMode(const std::string& mode) const;
	// Tests the trigger's latest overlap snapshot against an entity or any of
	// its transform descendants. This lets gameplay code share the trigger's
	// authoritative overlap result instead of issuing a second sphere query.
	bool IsOverlapping(const Entity& actor) const;
	const std::vector<std::string>& Modes() const { return m_modes; }
	void AddMode(std::string mode);
	void RemoveMode(const std::string& mode);
	void SetModes(std::vector<std::string> modes);
	bool Triggered() const { return m_triggered; }
	const std::string& ActorComponentFilter() const { return m_actorComponentFilter; }
	void SetActorComponentFilter(std::string componentName) { m_actorComponentFilter = std::move(componentName); }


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
	bool m_debugDrawEnabled = false;
	std::vector<std::string> m_modes;
	bool m_triggered = false;
	std::string m_actorComponentFilter;
	std::unordered_set<Entity*> m_overlapping;
};
