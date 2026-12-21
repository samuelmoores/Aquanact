#include "Engine/Core/TriggerSphere.h"
#include "Engine/Core/Entity.h"
#include "Engine/Core/Debug.h"
#include "Engine/Core/FrontEndManager.h"
#include "Engine/Core/PhysicsWorld.h"
#include "Engine/Core/Root.h"
#include "Engine/UI/GameGUI.h"
#include "Engine/UI/GameGUIManager.h"

#include <algorithm>
#include <cmath>

namespace
{
	std::string InteractionSource(const Entity& triggerOwner, const Entity& actor)
	{
		return "trigger:" + std::to_string(triggerOwner.Id()) + ":actor:" + std::to_string(actor.Id());
	}

	void SetPrompt(Entity& triggerOwner, const std::string& widgetName,
		const std::string& source, bool visible)
	{
		if (widgetName.empty() || !Root::HasCurrent())
			return;
		if (visible)
			Root::Current().Debugger().LogTagged("Trigger UI",
				"activate widget=" + widgetName + " trigger=" + triggerOwner.Name()
				+ " triggerId=" + std::to_string(triggerOwner.Id())
				+ " actorSource=" + source);
		GameGUI* gui = Root::Current().FrontEnd().RuntimeGUI().Runtime();
		if (!gui)
		{
			if (visible)
				Root::Current().Debugger().LogTagged("Trigger UI",
					"no runtime GUI for widget=" + widgetName);
			return;
		}
		if (visible)
		{
			gui->SetRuntimeWidgetVisible(widgetName, true, source);
			gui->SetRuntimeWidgetWorldAnchor(widgetName, triggerOwner, source);
		}
		else
		{
			gui->ClearRuntimeWidgetWorldAnchor(widgetName, source);
			gui->SetRuntimeWidgetVisible(widgetName, false, source);
		}
	}
}

void TriggerSphere::startUp(Entity& owner)
{
	ClearOverlaps(owner, false);
	m_triggered = false;
}

void TriggerSphere::OnEntityEnter(Entity& triggerOwner, Entity& enteringEntity)
{
	(void)triggerOwner;
	(void)enteringEntity;
	// Add shared trigger-entry gameplay here, or override this hook in a subclass.
}

void TriggerSphere::OnEntityExit(Entity& triggerOwner, Entity& leavingEntity)
{
	(void)triggerOwner;
	(void)leavingEntity;
	// Add shared trigger-exit gameplay here, or override this hook in a subclass.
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
			owner.RecordPhysicsEvent(Entity::PhysicsEvent::OverlapEnd, actor);
		if (HasMode(TriggerSphereMode::UI))
			SetPrompt(owner, m_promptWidgetName, InteractionSource(owner, *actor), false);
	}
	DetachSocketAttachedActors(owner);
	m_overlapping.clear();
}

void TriggerSphere::ForgetOverlappingActor(Entity& owner, Entity& actor)
{
	if (!m_overlapping.erase(&actor))
		return;
	owner.RecordPhysicsEvent(Entity::PhysicsEvent::OverlapEnd);
	if (HasMode(TriggerSphereMode::UI))
		SetPrompt(owner, m_promptWidgetName, InteractionSource(owner, actor), false);
	m_socketAttachedActorIds.erase(actor.Id());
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
	if (m_triggeringActorFilterEnabled)
		current.erase(std::remove_if(current.begin(), current.end(), [this](const Entity* actor)
		{
			return !actor || std::find(m_triggeringActorNames.begin(), m_triggeringActorNames.end(),
				actor->Name()) == m_triggeringActorNames.end();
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
		if (HasMode(TriggerSphereMode::UI))
			SetPrompt(owner, m_promptWidgetName, InteractionSource(owner, *entity), true);
		if (HasMode(TriggerSphereMode::Attach)
			&& entity->AttachToSocket(owner, m_attachSocketName))
			m_socketAttachedActorIds.insert(entity->Id());
		OnEntityEnter(owner, *entity);
		if (m_overlapping.contains(entity))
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
		if (HasMode(TriggerSphereMode::UI))
			SetPrompt(owner, m_promptWidgetName, InteractionSource(owner, *entity), false);
		OnEntityExit(owner, *entity);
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

bool TriggerSphere::HasMode(TriggerSphereMode mode) const
{
	return std::find(m_modes.begin(), m_modes.end(), mode) != m_modes.end();
}

void TriggerSphere::AddMode(Entity& owner, TriggerSphereMode mode)
{
	if (mode != TriggerSphereMode::UI && mode != TriggerSphereMode::Gameplay
		&& mode != TriggerSphereMode::Attach)
		return;
	if (HasMode(mode))
		return;
	m_modes.push_back(mode);
	if (mode == TriggerSphereMode::UI)
	{
		for (Entity* actor : m_overlapping)
			if (actor)
				SetPrompt(owner, m_promptWidgetName, InteractionSource(owner, *actor), true);
	}
	else if (mode == TriggerSphereMode::Attach)
		AttachOverlappingActors(owner);
}

void TriggerSphere::RemoveMode(Entity& owner, TriggerSphereMode mode)
{
	const auto found = std::find(m_modes.begin(), m_modes.end(), mode);
	if (found == m_modes.end())
		return;
	if (mode == TriggerSphereMode::UI)
	{
		for (Entity* actor : m_overlapping)
			if (actor)
				SetPrompt(owner, m_promptWidgetName, InteractionSource(owner, *actor), false);
	}
	else if (mode == TriggerSphereMode::Attach)
		DetachSocketAttachedActors(owner);
	m_modes.erase(found);
}

void TriggerSphere::SetModes(Entity& owner, std::vector<TriggerSphereMode> modes)
{
	for (TriggerSphereMode mode : m_modes)
	{
		if (mode == TriggerSphereMode::UI)
			for (Entity* actor : m_overlapping)
				if (actor)
					SetPrompt(owner, m_promptWidgetName, InteractionSource(owner, *actor), false);
		if (mode == TriggerSphereMode::Attach)
			DetachSocketAttachedActors(owner);
	}
	m_modes.clear();
	for (TriggerSphereMode mode : modes)
		AddMode(owner, mode);
}

void TriggerSphere::SetMode(Entity& owner, TriggerSphereMode mode)
{
	SetModes(owner, { mode });
}

void TriggerSphere::SetAttachSocketName(Entity& owner, std::string socketName)
{
	if (socketName == m_attachSocketName)
		return;
	if (HasMode(TriggerSphereMode::Attach))
		DetachSocketAttachedActors(owner);
	m_attachSocketName = std::move(socketName);
	if (HasMode(TriggerSphereMode::Attach))
		AttachOverlappingActors(owner);
}

void TriggerSphere::AttachOverlappingActors(Entity& owner)
{
	if (m_attachSocketName.empty())
		return;
	for (Entity* actor : m_overlapping)
		if (actor && actor->AttachToSocket(owner, m_attachSocketName))
			m_socketAttachedActorIds.insert(actor->Id());
}

void TriggerSphere::DetachSocketAttachedActors(Entity& owner)
{
	const std::vector<Entity*> children = owner.Children();
	for (Entity* child : children)
		if (child && m_socketAttachedActorIds.contains(child->Id())
			&& child->ParentSocketName() == m_attachSocketName)
			child->Detach(true);
	m_socketAttachedActorIds.clear();
}

void TriggerSphere::SetPromptWidgetName(Entity& owner, std::string widgetName)
{
	if (widgetName == m_promptWidgetName)
		return;
	for (Entity* actor : m_overlapping)
		if (actor)
			SetPrompt(owner, m_promptWidgetName, InteractionSource(owner, *actor), false);
	m_promptWidgetName = std::move(widgetName);
	if (HasMode(TriggerSphereMode::UI))
	{
		for (Entity* actor : m_overlapping)
			if (actor)
				SetPrompt(owner, m_promptWidgetName, InteractionSource(owner, *actor), true);
	}
}

void TriggerSphere::SetTriggeringActorNames(std::vector<std::string> actorNames)
{
	actorNames.erase(std::remove_if(actorNames.begin(), actorNames.end(),
		[](const std::string& name) { return name.empty(); }), actorNames.end());
	std::sort(actorNames.begin(), actorNames.end());
	actorNames.erase(std::unique(actorNames.begin(), actorNames.end()), actorNames.end());
	m_triggeringActorNames = std::move(actorNames);
}

void TriggerSphere::SetTriggeringActorAllowed(const std::string& actorName, bool allowed)
{
	if (actorName.empty())
		return;
	auto actor = std::find(m_triggeringActorNames.begin(), m_triggeringActorNames.end(), actorName);
	if (allowed && actor == m_triggeringActorNames.end())
	{
		m_triggeringActorNames.push_back(actorName);
		std::sort(m_triggeringActorNames.begin(), m_triggeringActorNames.end());
	}
	else if (!allowed && actor != m_triggeringActorNames.end())
		m_triggeringActorNames.erase(actor);
}
