#include "StdAfx.h"
#include "CoopNavigation.h"
#include "CoopGrunt.h"
#include "CoopMode.h"
#include "Player.h"
#include <IAgent.h>

namespace
{
// Use the supporting surface, not just terrain: a bridge or a pier above deep
// water is walkable. The downward ray cannot select a roof above the actor.
float WaterDepth(IEntity* entity, const Vec3& point, float maxDepth)
{
    float water = gEnv->p3DEngine->GetWaterLevel(&point);
    if (water == WATER_LEVEL_UNKNOWN) return WATER_LEVEL_UNKNOWN;
    // Navigation uses the water plane, not the animated ocean surface. A wave
    // trough must not let a walker advance past its exported depth limit.
    pe_params_buoyancy buoyancy;
    Vec3 gravity(ZERO);
    gEnv->pPhysicalWorld->CheckAreas(Vec3(point.x, point.y, water - 0.1f), gravity, &buoyancy);
    if (!is_unused(buoyancy.waterPlane.origin) && !is_unused(buoyancy.waterPlane.n) && fabs_tpl(buoyancy.waterPlane.n.z) > 0.01f)
    {
        const Vec3& normal = buoyancy.waterPlane.n;
        const Vec3& origin = buoyancy.waterPlane.origin;
        water = origin.z - ((point.x - origin.x) * normal.x + (point.y - origin.y) * normal.y) / normal.z;
    }
    const float terrain = gEnv->p3DEngine->GetTerrainElevation(point.x, point.y);
    const float top = point.z + 0.4f;
    if (water - terrain <= maxDepth && terrain <= top) return water - terrain;
    // Terrain above the feet can be a cave roof, not the supporting floor.
    if (terrain > top && water < point.z - 0.4f) return water - point.z;
    const float bottom = min(terrain, water - maxDepth) - 0.1f;
    ray_hit hit;
    if (top > bottom && gEnv->pPhysicalWorld->RayWorldIntersection(Vec3(point.x, point.y, top),
        Vec3(0, 0, bottom - top), ent_terrain | ent_static | ent_rigid | ent_sleeping_rigid,
        rwi_stop_at_pierceable | (geom_colltype_player << rwi_colltype_bit), &hit, 1, entity->GetPhysics()))
        return water - hit.pt.z;
    return terrain <= top ? water - terrain : maxDepth + 1;
}

bool ValidStep(IEntity* entity, const AgentMovementAbility& ability, float radius, float clearance, const Vec3& from, const Vec3& to)
{
    IAISystem* ai = gEnv->pAISystem;
    IAISystem::ENavigationType type = IAISystem::NAV_UNSET;
    Vec3 checked = to;
    if (!ai->IsSegmentValid(ability.pathfindingProperties.navCapMask, radius, from, checked, type)) return false;
    // IsSegmentValid may slide its endpoint along an obstacle. Here we are
    // testing a prefix of the actual velocity, so that endpoint must agree.
    if (Vec2(checked - to).GetLength2() > 0.0001f) return false;
    const AgentPathfindingProperties& properties = ability.pathfindingProperties;
    const Vec3 direction = Vec3(to.x - from.x, to.y - from.y, 0).GetNormalizedSafe();
    // Test the feet as well as the stopping margin. The latter alone could
    // look across a narrow water channel and find land on its other side.
    for (const float offset : { 0.0f, clearance })
    {
        const float depth = WaterDepth(entity, to + direction * offset, properties.maxWaterDepth);
        if (depth == WATER_LEVEL_UNKNOWN)
        {
            if (properties.minWaterDepth > 0) return false;
            continue;
        }
        if (depth >= properties.minWaterDepth && depth <= properties.maxWaterDepth) continue;
        // A scripted placement or a shove may start outside navigation. Permit
        // escape towards shallower water instead of trapping the actor there.
        const float previous = WaterDepth(entity, from + direction * offset, properties.maxWaterDepth);
        if (!(previous > properties.maxWaterDepth && depth < previous - 0.001f)) return false;
    }
    return true;
}
}

void CoopNavigation::ConstrainMovement(CPlayer& actor, SCharacterMoveRequest& request, float frameTime)
{
    if (!gEnv->bServer || !gEnv->bMultiplayer || !gEnv->pAISystem || actor.IsPlayer() || actor.GetHealth() <= 0 ||
        !IsCoopGrunt(actor.GetEntity()) ||
        (!CoopMode::Ai() && !gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_aiprobe")) ||
        actor.GetLinkedVehicle() || actor.GetActorStats()->mountedWeaponID || frameTime <= 0 ||
        (request.type != eCMT_Normal && request.type != eCMT_Fly) || request.jumping || actor.GetActorStats()->isRagDoll ||
        static_cast<SPlayerStats*>(actor.GetActorStats())->isOnLadder || actor.GetActorStats()->inZeroG)
        return;
    IAIActor* ai = CastToIAIActorSafe(actor.GetEntity()->GetAI());
    if (!ai) return;
    const AgentMovementAbility& ability = ai->GetMovementAbility();
    if (ability.b3DMove || !ability.bUsePathfinder) return;
    const Vec3 from = actor.GetEntity()->GetWorldPos();
    const Vec3 delta(request.velocity.x * frameTime, request.velocity.y * frameTime, 0);
    const float distance = delta.GetLength();
    if (distance < 0.0001f) return;
    // The AI's own pathfinder planned its route with this agent's navigation,
    // pass radius and water limits, and single player follows it unchecked.
    // The segment query rejects legitimate steps on it: into a building's
    // waypoint navigation and inside it (Exodus' Prophet at the cafe door), so
    // the actor would stall and the AI slow to a crawl. Check only movement no
    // path accounts for: direct approaches, shoves and explicit requests.
    const SOBJECTSTATE* state = ai->GetState();
    if (actor.GetEntity()->GetAI()->IsEnabled() && state && !state->remainingPath.empty() && state->fDistanceToPathEnd > 0)
    {
        const Vec2 along = Vec2(state->vMoveDir.x, state->vMoveDir.y).GetNormalizedSafe(Vec2(0, 0));
        if (along.x * delta.x + along.y * delta.y > 0.7f * distance) return;
    }
    const float radius = ai->GetParameters().m_fPassRadius;
    const float speed = distance / frameTime;
    // Keep the feet and their stopping distance on the supporting surface;
    // checking only the next root position lets physics carry it over an edge.
    const float clearance = radius + speed * speed / (2 * max(ability.maxDecel, 0.1f));
    // Substeps also cover long frames without skipping a thin forbidden area.
    const int steps = max(1, int(ceil_tpl(distance / 0.2f)));
    float accepted = 0;
    for (int step = 1; step <= steps; ++step)
    {
        const float fraction = float(step) / steps;
        if (ValidStep(actor.GetEntity(), ability, radius, clearance, from + delta * accepted, from + delta * fraction))
        {
            accepted = fraction;
            continue;
        }
        float high = fraction;
        for (int iteration = 0; iteration < 8; ++iteration)
        {
            const float middle = (accepted + high) * 0.5f;
            if (ValidStep(actor.GetEntity(), ability, radius, clearance, from + delta * accepted, from + delta * middle)) accepted = middle;
            else high = middle;
        }
        const float scale = max(0.0f, accepted - 0.02f / distance);
        request.velocity.x *= scale;
        request.velocity.y *= scale;
        if (request.type == eCMT_Normal) request.velocity.z *= scale;
        if (gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_navigationprobe"))
            CryLogAlways("[CrysisCoop] NAV constrained name=%s scale=%.3f pos=%.3f,%.3f,%.3f",
                actor.GetEntity()->GetName(), scale, from.x, from.y, from.z);
        return;
    }
}
