#include "TriggerSphereBallFbx.h"

#include "Engine/Core/Entity.h"

void TriggerSphereBallFbx::OnEntityEnter(Entity& triggerOwner, Entity& enteringEntity)
{
	// Add this trigger's entry behavior here.
	(void)triggerOwner;
	(void)enteringEntity;
}

void TriggerSphereBallFbx::OnEntityExit(Entity& triggerOwner, Entity& leavingEntity)
{
	// Add this trigger's exit behavior here.
	(void)triggerOwner;
	(void)leavingEntity;
}
