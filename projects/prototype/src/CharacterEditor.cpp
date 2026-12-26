// AQUA_REGISTER_COMPONENT CharacterEditor CharacterEditor.h
#include "CharacterEditor.h"

#include "Engine/Core/Entity.h"
#include "Engine/Core/Input.h"
#include "Engine/Core/PhysicsWorld.h"
#include "Engine/Core/Root.h"
#include "Engine/Core/Scene.h"
#include "Engine/Core/SceneManager.h"
#include "Engine/Core/TriggerSphere.h"
#include "PlayerController.h"

#include <GLFW/glfw3.h>
#include <algorithm>

namespace
{
	bool IsDresserTriggerEntity(const Entity& entity)
	{
		return entity.Name().find("drawer") != std::string::npos
			&& entity.GetComponent<TriggerSphere>() != nullptr;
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

	Scene* scene = Root::Current().Scenes().ActiveLevel();
	if (!scene)
	{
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

	// Locate the player and drawer trigger in the active scene. The trigger is
	// attached to the drawer submesh, so this component does not need to own it.
	Entity* player = nullptr;
	Entity* dresserTrigger = nullptr;
	for (const auto& entity : scene->Objects())
	{
		if (!entity)
			continue;
		if (!player && entity->GetComponent<PlayerController>())
			player = entity.get();
		if (!dresserTrigger && IsDresserTriggerEntity(*entity))
			dresserTrigger = entity.get();
		if (player && dresserTrigger)
			break;
	}
	if (!player || !dresserTrigger)
		return;

	const TriggerSphere* trigger = dresserTrigger->GetComponent<TriggerSphere>();
	if (!trigger || !trigger->Enabled())
		return;

	// Query from the trigger's authored center and accept any collider whose
	// transform root belongs to the player, including player submesh colliders.
	const auto overlapping = PhysicsWorld::Instance().QuerySphere(
		trigger->WorldPosition(*dresserTrigger), trigger->Radius(), dresserTrigger);
	const Entity* playerRoot = player->TransformRoot();
	const bool playerInside = std::any_of(overlapping.begin(), overlapping.end(),
		[playerRoot](const Entity* entity)
		{
			return entity && entity->TransformRoot() == playerRoot;
		});

	if (playerInside && eJustPressed)
		SetOpen(true);
}

void CharacterEditor::SetOpen(bool open)
{
	if (m_open == open)
		return;

	m_open = open;
	DispatchBindableValueChanged("IsOpen");
}
