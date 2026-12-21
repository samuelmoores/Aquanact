#pragma once

#include "Engine/Core/Component.h"
#include "Engine/Core/InteractionCapabilities.h"

class PressureDoor final : public Component
{
public:
	const char* Name() const override { return "PressureDoor"; }
	std::vector<ComponentProperty> Properties() const override;
	void startUp(Entity& owner) override;
	void OnTriggerActorEnter(Entity& actor) override;
	void Update(Entity& owner, float dt) override;

private:
	bool m_startsOpen = false;
	float m_openAngle = 90.0f;
	float m_openTime = 0.5f;
	std::string m_requiredKey;
	bool m_open = false;
	float m_fraction = 0.0f;
	glm::vec3 m_closedRotation{0.0f};
};

class DoorKey final : public Component, public IKeyAccess
{
public:
	const char* Name() const override { return "DoorKey"; }
	std::vector<ComponentProperty> Properties() const override;
	bool HasKey(std::string_view key) const override { return m_key == key; }

private:
	std::string m_key = "maintenance";
};
