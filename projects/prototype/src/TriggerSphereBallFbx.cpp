#include "TriggerSphereBallFbx.h"

#include "Engine/Core/Entity.h"
#include "PlayerController.h"

void TriggerSphereBallFbx::OnEntityEnter(Entity& triggerOwner, Entity& enteringEntity)
{
	(void)triggerOwner;
	if (PlayerController* player = enteringEntity.GetComponent<PlayerController>())
		player->SetBallInRange(true);
}

void TriggerSphereBallFbx::OnEntityExit(Entity& triggerOwner, Entity& leavingEntity)
{
	(void)triggerOwner;
	if (PlayerController* player = leavingEntity.GetComponent<PlayerController>())
		player->SetBallInRange(false);
}
