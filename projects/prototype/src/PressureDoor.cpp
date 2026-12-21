// AQUA_REGISTER_COMPONENT PressureDoor PressureDoor.h
// AQUA_REGISTER_COMPONENT DoorKey PressureDoor.h
#include "PressureDoor.h"

#include "Engine/Core/Entity.h"
#include "Engine/Core/PhysicsWorld.h"

#include <algorithm>

std::vector<ComponentProperty> PressureDoor::Properties() const
{
	return {
		EditableProperty("startsOpen", "Starts Open", &PressureDoor::m_startsOpen),
		EditableProperty("openAngle", "Open Angle (degrees)", &PressureDoor::m_openAngle, {{0.0f, 180.0f}}),
		EditableProperty("openTime", "Open Time (seconds)", &PressureDoor::m_openTime, {{0.05f, 10.0f}}),
		EditableProperty("requiredKey", "Required Key", &PressureDoor::m_requiredKey)
	};
}

void PressureDoor::startUp(Entity& owner)
{
	m_closedRotation = owner.Rotation();
	m_open = m_startsOpen;
	m_fraction = 0.0f;
	if (m_startsOpen)
		Update(owner, m_openTime);
}

void PressureDoor::OnTriggerActorEnter(Entity& actor)
{
	const auto* access = actor.GetCapability<IKeyAccess>();
	if (m_requiredKey.empty() || (access && access->HasKey(m_requiredKey)))
		m_open = true;
}

void PressureDoor::Update(Entity& owner, float dt)
{
	if (!m_open || m_fraction >= 1.0f)
		return;
	m_fraction = std::min(1.0f, m_fraction + std::max(dt, 0.0f) / m_openTime);
	auto rotation = m_closedRotation;
	rotation.y += glm::radians(m_openAngle) * m_fraction;
	owner.SetRotation(rotation);
	PhysicsWorld::Instance().Update(owner);
}

std::vector<ComponentProperty> DoorKey::Properties() const
{
	return { EditableProperty("key", "Key", &DoorKey::m_key) };
}
