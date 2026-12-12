#include "TriggerSphereBallFbx.h"

#include "Engine/Core/Entity.h"
#include "PlayerController.h"

void TriggerSphereBallFbx::OnEntityEnter(Entity& triggerOwner, Entity& enteringEntity)
{
	if (PlayerController* player = enteringEntity.GetComponent<PlayerController>())
		player->SetPickupInRange(triggerOwner, true);
}

void TriggerSphereBallFbx::OnEntityExit(Entity& triggerOwner, Entity& leavingEntity)
{
	if (PlayerController* player = leavingEntity.GetComponent<PlayerController>())
		player->SetPickupInRange(triggerOwner, false);
}
