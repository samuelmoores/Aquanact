#pragma once

#include "Engine/Core/TriggerSphere.h"

class Entity;

class TriggerSphereBallFbx final : public TriggerSphere
{
public:
	const char* Name() const override { return "TriggerSphereBallFbx"; }
	void OnEntityEnter(Entity& triggerOwner, Entity& enteringEntity) override;
	void OnEntityExit(Entity& triggerOwner, Entity& leavingEntity) override;
};
