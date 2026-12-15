#include "StdAfx.h"
#include "CoopSleep.h"
#include <IEntity.h>
#include <IPhysics.h>
#include <map>

namespace CoopSleep
{
namespace
{
// The fall-and-play body of each sleeping actor, or null when StandUp's host is not the living
// body it fell from. Only compared, never dereferenced.
std::map<EntityId, IPhysicalEntity*> s_bodies;
EntityId s_wokeWithout = 0;
}

void Fell(IEntity* entity, bool fromLiving)
{
    IPhysicalEntity* body = entity->GetPhysics();
    s_bodies[entity->GetId()] = fromLiving && body && body->GetType() == PE_ARTICULATED ? body : nullptr;
}

bool CanStandUp(IEntity* entity)
{
    IPhysicalEntity* body = entity->GetPhysics();
    IPhysicalEntity* fallen = nullptr;
    const auto it = s_bodies.find(entity->GetId());
    if (it != s_bodies.end())
    {
        fallen = it->second;
        s_bodies.erase(it);
    }
    // Never fell (a sleep in a vehicle seat): the host is the current living body.
    if (body && body->GetType() == PE_LIVING) return true;
    if (fallen && body == fallen) return true;
    s_wokeWithout = entity->GetId();
    CryLogAlways("[CrysisCoop] ACTOR wake without stand-up name=%s server=%d physics=%d",
        entity->GetName(), gEnv->bServer ? 1 : 0, body ? int(body->GetType()) : -1);
    return false;
}

void Upright(IEntity* entity)
{
    const Matrix34& tm = entity->GetWorldTM();
    const float yaw = Ang3::GetAnglesXYZ(Matrix33(tm)).z;
    entity->SetWorldTM(Matrix34::Create(entity->GetScale(), Quat::CreateRotationZ(yaw), tm.GetTranslation()));
}

bool WokeWithoutStandUp(EntityId id)
{
    if (!id || s_wokeWithout != id) return false;
    s_wokeWithout = 0;
    return true;
}
}
