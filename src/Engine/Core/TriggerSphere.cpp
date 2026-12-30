#include "Engine/Core/TriggerSphere.h"
#include "Engine/Core/Entity.h"
#include "Engine/Core/PhysicsWorld.h"

#include <algorithm>
#include <cmath>

void TriggerSphere::startUp(Entity& owner)
{
	ClearOverlaps(owner, false);
	m_triggered = false;
}

glm::vec3 TriggerSphere::WorldPosition(Entity& owner) const
{
	const glm::vec3 worldOffset = glm::vec3(owner.BuildModelMatrix()
		* glm::vec4(m_positionOffset, 0.0f));
	return owner.WorldCenterPosition() + worldOffset;
}

void TriggerSphere::ClearOverlaps(Entity& owner, bool reportEnd)
{
	for (Entity* actor : m_overlapping)
	{
		if (!actor)
			continue;
		if (reportEnd)
		{
			owner.RecordPhysicsEvent(Entity::PhysicsEvent::OverlapEnd, actor);
			for (Component* component : owner.Components())
				component->OnTriggerActorExit(*actor);
			actor->OnTriggerExit(owner);
		}
	}
	m_overlapping.clear();
}

void TriggerSphere::ForgetOverlappingActor(Entity& owner, Entity& actor)
{
	if (!m_overlapping.erase(&actor))
		return;
	owner.RecordPhysicsEvent(Entity::PhysicsEvent::OverlapEnd);
	for (Component* component : owner.Components())
		component->OnTriggerActorExit(actor);
	actor.OnTriggerExit(owner);
}

void TriggerSphere::Update(Entity& owner, float deltaTime)
{
	// A disabled trigger should not retain stale occupants. If it is enabled
	// again later, entities already inside must be treated as fresh entries.
	if (!m_enabled)
	{
		ClearOverlaps(owner, true);
		if (m_triggered)
		{
			m_triggered = false;
			DispatchBindableValueChanged("Triggered");
		}
		return;
	}

	// Query the physics world rather than duplicating collider overlap math here.
	// The owner is excluded so a trigger never enters itself.
	std::vector<Entity*> current = PhysicsWorld::Instance().QuerySphere(
		WorldPosition(owner), m_radius, &owner);
	if (owner.IsSubmeshComponentOwner() && owner.Parent())
		current.erase(std::remove(current.begin(), current.end(), owner.Parent()), current.end());
	if (!m_actorComponentFilter.empty())
		current.erase(std::remove_if(current.begin(), current.end(), [this](const Entity* actor)
		{
			if (!actor)
				return true;
			if (actor->GetComponentByName(m_actorComponentFilter))
				return false;
			const Entity* root = actor->TransformRoot();
			return !root || !root->GetComponentByName(m_actorComponentFilter);
		}), current.end());

	// Convert the query result to a set so membership checks are constant-time
	// and each entity can produce at most one enter callback per update.
	std::unordered_set<Entity*> currentSet(current.begin(), current.end());

	// Gather changes before invoking callbacks, which may despawn occupants.
	std::vector<Entity*> entering;
	std::vector<Entity*> leaving;
	for (Entity* entity : m_overlapping)
		if (!currentSet.contains(entity))
			leaving.push_back(entity);
	for (Entity* entity : current)
		if (m_overlapping.insert(entity).second)
			entering.push_back(entity);

	for (Entity* entity : entering)
	{
		if (!m_overlapping.contains(entity))
			continue;
		owner.RecordPhysicsEvent(Entity::PhysicsEvent::Overlap, entity);
		for (Component* component : owner.Components())
			if (m_overlapping.contains(entity))
				component->OnTriggerActorEnter(*entity);
		if (m_overlapping.contains(entity))
			entity->OnTriggerEnter(owner);
	}
	for (Entity* entity : leaving)
	{
		if (!m_overlapping.contains(entity))
			continue;
		owner.RecordPhysicsEvent(Entity::PhysicsEvent::OverlapEnd, entity);
		for (Component* component : owner.Components())
			if (m_overlapping.contains(entity))
				component->OnTriggerActorExit(*entity);
		if (m_overlapping.erase(entity))
			entity->OnTriggerExit(owner);
	}

	const bool triggered = !m_overlapping.empty();
	if (triggered != m_triggered)
	{
		m_triggered = triggered;
		DispatchBindableValueChanged("Triggered");
	}

	(void)deltaTime;
}

void TriggerSphere::SetRadius(float radius)
{
	if (std::isfinite(radius))
	{
		m_radius = std::max(radius, 0.0f);
	}
}

bool TriggerSphere::HasMode(const std::string& mode) const
{
	return std::find(m_modes.begin(), m_modes.end(), mode) != m_modes.end();
}

bool TriggerSphere::IsOverlapping(const Entity& actor) const
{
	const Entity* actorRoot = actor.TransformRoot();
	return std::any_of(m_overlapping.begin(), m_overlapping.end(), [actorRoot](const Entity* overlapping)
	{
		return overlapping && overlapping->TransformRoot() == actorRoot;
	});
}

void TriggerSphere::AddMode(std::string mode)
{
	const auto first = mode.find_first_not_of(" \t\r\n");
	if (first == std::string::npos)
		return;
	const auto last = mode.find_last_not_of(" \t\r\n");
	mode = mode.substr(first, last - first + 1);
	if (HasMode(mode))
		return;
	m_modes.push_back(std::move(mode));
}

void TriggerSphere::RemoveMode(const std::string& mode)
{
	const auto found = std::find(m_modes.begin(), m_modes.end(), mode);
	if (found == m_modes.end())
		return;
	m_modes.erase(found);
}

void TriggerSphere::SetModes(std::vector<std::string> modes)
{
	m_modes.clear();
	for (std::string& mode : modes)
		AddMode(std::move(mode));
}
