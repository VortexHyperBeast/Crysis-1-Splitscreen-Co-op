#pragma once
#include <IEntity.h>

// Guards the fall-and-play wake-up (eAP_Sleep -> eAP_Alive, patched into CActor::SetAspectProfile
// by cmake/PatchActor.cmake). CSkeletonPose::StandUp revives the living entity the skeleton hung
// on when it fell, which the engine keeps as a raw pointer. If the actor was not living when it
// fell (a client applying Ragdoll and then Sleep during a level load) or its body was rebuilt
// while asleep, that entity is gone and StandUp reads freed memory inside CryPhysics.
namespace CoopSleep
{
// After CActor's eAP_Sleep physicalization; fromLiving: the physics before it was PE_LIVING.
void Fell(IEntity* entity, bool fromLiving);
// At the wake-up: false when StandUp's host may no longer exist. The caller then rebuilds the
// living body as a revive from a ragdoll does.
bool CanStandUp(IEntity* entity);
// Before that rebuild: upright at the body's place and heading.
void Upright(IEntity* entity);
// After CPlayer::SetAspectProfile: whether this wake-up skipped StandUp. CPlayer then marks the
// actor as standing up, a state only StandUp's skeleton timer ends; the caller clears it.
bool WokeWithoutStandUp(EntityId id);
}
