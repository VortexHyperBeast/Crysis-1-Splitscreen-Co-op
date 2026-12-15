#include "StdAfx.h"
#include "AIProbe.h"
#include "CoopGame.h"
#include "CoopNavigation.h"
#include "Player.h"
#include <IAgent.h>
#include <ICryPak.h>
#include <IStatObj.h>

namespace
{
void Check(const char* name, bool valid)
{
    CryLogAlways("[CrysisCoop] NAV check name=%s valid=%d", name, valid ? 1 : 0);
}

Vec3 Ground(float x, float y)
{
    return Vec3(x, y, gEnv->p3DEngine->GetTerrainElevation(x, y) + 0.05f);
}

// Use a real rock the original level forbids, including its collision surface.
// A texture/name alone does not decide what the campaign permits walking on.
bool RockFixture(const Vec3& origin, Vec3& from, Vec3& to)
{
    IPhysicalEntity** physicalObjects = nullptr;
    const int count = gEnv->pPhysicalWorld->GetEntitiesInBox(
        Vec3(origin.x - 256, origin.y - 256, 0), Vec3(origin.x + 256, origin.y + 256, 4096), physicalObjects, ent_static);
    std::set<IRenderNode*> objects;
    for (int index = 0; index < count; ++index)
        if (IRenderNode* object = static_cast<IRenderNode*>(physicalObjects[index]->GetForeignData(PHYS_FOREIGN_ID_STATIC)))
            objects.insert(object);
    CryLogAlways("[CrysisCoop] NAV rock static=%d nodes=%u origin=%.2f,%.2f", count, unsigned(objects.size()), origin.x, origin.y);
    int rocks = 0, physical = 0, forbidden = 0;
    for (IRenderNode* object : objects)
    {
        IStatObj* geometry = object->GetEntityStatObj(0);
        if (!geometry) continue;
        string name = geometry->GetFilePath();
        name.MakeLower();
        if (name.find("rock") == string::npos || Vec2(object->GetPos() - origin).GetLength() > 512) continue;
        ++rocks;
        const AABB bounds = object->GetBBox();
        const Vec3 center = bounds.GetCenter();
        ray_hit hit;
        const Vec3 ray(center.x, center.y, bounds.max.z + 1);
        if (!gEnv->pPhysicalWorld->RayWorldIntersection(ray, Vec3(0,0,bounds.min.z - ray.z - 1),
            ent_static, rwi_stop_at_pierceable | (geom_colltype_player << rwi_colltype_bit), &hit, 1)) continue;
        ++physical;
        to = hit.pt + Vec3(0,0,0.05f);
        if (!gEnv->pAISystem->IsPointInForbiddenRegion(to)) continue;
        ++forbidden;
        for (const Vec3& direction : { Vec3(1,0,0), Vec3(-1,0,0), Vec3(0,1,0), Vec3(0,-1,0) })
        {
            const float distance = (fabs_tpl(direction.x) > 0 ? bounds.GetSize().x : bounds.GetSize().y) * 0.5f + 2;
            if (distance > 12) continue;
            from = Ground(center.x + direction.x * distance, center.y + direction.y * distance);
            if (to.z - from.z < 0.8f || from.z < gEnv->p3DEngine->GetWaterLevel() + 0.2f ||
                gEnv->pAISystem->IsPointInForbiddenRegion(from)) continue;
            CryLogAlways("[CrysisCoop] NAV rock model=%s from=%.3f,%.3f,%.3f top=%.3f,%.3f,%.3f",
                geometry->GetFilePath(), from.x, from.y, from.z, to.x, to.y, to.z);
            return true;
        }
    }
    CryLogAlways("[CrysisCoop] NAV rock candidates=%d physical=%d forbidden=%d", rocks, physical, forbidden);
    return false;
}

// Check every original exported forbidden area, not a map-specific name.
void CheckAreas(const char* level)
{
    string path;
    path.Format("%s/areasmission0.bai", level);
    FILE* file = gEnv->pCryPak->FOpen(path.c_str(), "rb");
    unsigned version = 0, count = 0, found = 0;
    bool valid = file && gEnv->pCryPak->FRead(&version, 1, file) == 1 && version == 18 &&
        gEnv->pCryPak->FRead(&count, 1, file) == 1 && count > 0 && count < 1000000;
    for (unsigned index = 0; valid && index < count; ++index)
    {
        unsigned length = 0, points = 0;
        char name[1024] = {};
        valid = gEnv->pCryPak->FRead(&length, 1, file) == 1 && length > 1 && length < sizeof(name) &&
            gEnv->pCryPak->FRead(name, length, file) == length &&
            gEnv->pCryPak->FRead(&points, 1, file) == 1 && points >= 3 && points < 1000000;
        if (!valid) break;
        std::vector<Vec3> polygon(points);
        valid = gEnv->pCryPak->FRead(polygon.data(), points, file) == points;
        if (!valid) break;
        bool present = gEnv->pAISystem->DoesNavigationShapeExists(name, AREATYPE_FORBIDDEN);
        for (unsigned edge = 0; !present && edge < points; ++edge)
        {
            const Vec3& a = polygon[edge];
            const Vec3& b = polygon[(edge + 1) % points];
            const Vec3 normal = Vec3(b.y - a.y, a.x - b.x, 0).GetNormalizedSafe();
            if (normal.GetLengthSquared() < 0.5f) continue;
            const Vec3 middle = (a + b) * 0.5f;
            Vec3 intersection;
            present = gEnv->pAISystem->IntersectsForbidden(middle - normal * 0.1f, middle + normal * 0.1f, intersection);
        }
        if (present) ++found;
    }
    if (file) gEnv->pCryPak->FClose(file);
    CryLogAlways("[CrysisCoop] NAV areas exported=%u loaded=%u", count, found);
    Check("OriginalForbiddenAreas", valid && found == count);
}
}

void CAIProbe::UpdateNavigation(CCoopGame& game, float now, bool sample)
{
    auto* framework = game.GetIGameFramework();
    auto* actors = framework->GetIActorSystem();
    if (m_navigationPhase < 0)
    {
        if (now < 3) return;
        CheckAreas(framework->GetILevelSystem()->GetCurrentLevel()->GetLevelInfo()->GetPath());
        // Freeze decisions only in this explicit test. Movement still traverses
        // the production controller, player movement, AnimatedCharacter and physics.
        if (ICVar* update = gEnv->pConsole->GetCVar("ai_systemupdate")) update->Set(0);
        if (ICVar* idle = gEnv->pConsole->GetCVar("g_enableIdleCheck")) idle->Set(0);
        CPlayer* actor = nullptr;
        Vec3 origin(ZERO);
        unsigned groundActors = 0;
        IActorIteratorPtr it = actors->CreateActorIterator();
        while (IActor* candidate = it->Next())
            if (!candidate->IsPlayer() && candidate->GetHealth() > 0 && !candidate->GetEntity()->IsHidden() &&
                !candidate->GetLinkedVehicle() && candidate->GetEntity()->GetAI() &&
                stricmp(candidate->GetEntity()->GetClass()->GetName(), "Grunt") == 0)
            {
                if (!actor) actor = static_cast<CPlayer*>(candidate);
                origin += candidate->GetEntity()->GetWorldPos();
                ++groundActors;
            }
        if (!actor) { Check("Actor", false); gEnv->pSystem->Quit(); return; }
        m_navigationActor = actor->GetEntityId();
        actor->GetEntity()->GetAI()->Event(AIEVENT_DISABLE, nullptr);
        const IAIActor* ai = CastToIAIActorSafe(actor->GetEntity()->GetAI());
        const float waterLimit = ai->GetMovementAbility().pathfindingProperties.maxWaterDepth;
        Check("OriginalWaterLimit", waterLimit == 0.5f);
        bool found[3] = {};
        const Vec3 directions[] = { Vec3(1,0,0), Vec3(-1,0,0), Vec3(0,1,0), Vec3(0,-1,0) };
        origin /= float(groundActors);
        for (int y = int(origin.y) - 512; y < int(origin.y) + 512 && !(found[0] && found[1] && found[2]); y += 8)
            for (int x = int(origin.x) - 512; x < int(origin.x) + 512 && !(found[0] && found[1] && found[2]); x += 8)
            {
                const Vec3 from = Ground(float(x), float(y));
                const float depth = gEnv->p3DEngine->GetWaterLevel() - from.z;
                if (depth > 0.05f || gEnv->pAISystem->IsPointInForbiddenRegion(from)) continue;
                for (const Vec3& direction : directions)
                {
                    const Vec3 to = Ground(from.x + direction.x * 8, from.y + direction.y * 8);
                    const float toDepth = gEnv->p3DEngine->GetWaterLevel() - to.z;
                    int phase = -1;
                    if (!found[0] && depth < -1 && toDepth < -1 && fabs_tpl(from.z - to.z) < 0.5f)
                    {
                        Vec3 checked = to;
                        IAISystem::ENavigationType type;
                        if (gEnv->pAISystem->IsSegmentValid(ai->GetMovementAbility().pathfindingProperties.navCapMask,
                            ai->GetParameters().m_fPassRadius, from, checked, type) && (checked - to).GetLength() < 0.01f) phase = 0;
                    }
                    if (!found[1] && depth > -0.8f && toDepth > waterLimit + 1)
                    {
                        bool gentle = true;
                        Vec3 previous = from;
                        for (int step = 1; step <= 16 && gentle; ++step)
                        {
                            const Vec3 point = Ground(from.x + direction.x * step * 0.5f, from.y + direction.y * step * 0.5f);
                            gentle = fabs_tpl(point.z - previous.z) <= 0.2f;
                            previous = point;
                        }
                        if (gentle) phase = 1;
                    }
                    if (!found[2] && depth < -1 && toDepth < -1 && fabs_tpl(from.z - to.z) < 1 &&
                        gEnv->pAISystem->IsPointInForbiddenRegion(to)) phase = 2;
                    if (phase < 0) continue;
                    m_navigationFrom[phase] = from;
                    m_navigationTo[phase] = to;
                    found[phase] = true;
                    CryLogAlways("[CrysisCoop] NAV fixture phase=%d from=%.3f,%.3f,%.3f to=%.3f,%.3f,%.3f",
                        phase, from.x, from.y, from.z, to.x, to.y, to.z);
                }
            }
        Check("Fixtures", found[0] && found[1] && found[2]);
        if (!(found[0] && found[1] && found[2])) { gEnv->pSystem->Quit(); return; }
        const bool rock = RockFixture(origin, m_navigationFrom[3], m_navigationTo[3]);
        Check("RockFixture", rock);
        if (!rock) { gEnv->pSystem->Quit(); return; }
        m_navigationPhase = 0;
        m_navigationStarted = now;
        actor->GetEntity()->SetPos(m_navigationFrom[0]);
        actor->SetViewRotation(Quat::CreateRotationVDir((m_navigationTo[0] - m_navigationFrom[0]).GetNormalizedSafe()));
    }
    CPlayer* actor = static_cast<CPlayer*>(actors->GetActor(m_navigationActor));
    if (!actor) { Check("ActorSurvived", false); gEnv->pSystem->Quit(); return; }
    const int phase = m_navigationPhase;
    const Vec3 position = actor->GetEntity()->GetWorldPos();
    const float moved = Vec2(position - m_navigationFrom[phase]).GetLength();
    m_navigationMoved = max(m_navigationMoved, moved);
    // The exported navigation uses the water plane; waves may temporarily
    // cover a stationary actor by another 10-20 cm without it moving at all.
    const float depth = gEnv->p3DEngine->GetWaterLevel() - position.z;
    if (phase == 1) m_navigationValid = m_navigationValid && depth < 0.55f;
    if (phase == 2) m_navigationValid = m_navigationValid && !gEnv->pAISystem->IsPointInForbiddenRegion(position);
    if (phase == 3) m_navigationValid = m_navigationValid && !gEnv->pAISystem->IsPointInForbiddenRegion(position) &&
        position.z < m_navigationTo[3].z - 0.3f;
    CMovementRequest request;
    request.SetMoveTarget(m_navigationTo[phase]);
    request.SetDesiredSpeed(2.0f);
    request.SetStance(STANCE_STAND);
    request.SetAllowStrafing(true);
    actor->GetMovementController()->RequestMovement(request);
    if (sample)
        CryLogAlways("[CrysisCoop] NAV motion phase=%d moved=%.3f depth=%.3f valid=%d pos=%.3f,%.3f,%.3f",
            phase, moved, depth, m_navigationValid ? 1 : 0, position.x, position.y, position.z);
    if (now - m_navigationStarted < 8) return;
    const char* names[] = { "WalkOnLand", "StopAtShore", "StopAtForbiddenArea", "StopAtRock" };
    Check(names[phase], m_navigationValid && m_navigationMoved > (phase == 0 ? 2.0f : 0.1f) &&
        (phase == 0 || moved < 7.5f));
    if (++m_navigationPhase == 4)
    {
        CryLogAlways("[CrysisCoop] NAV complete");
        gEnv->pSystem->Quit();
        return;
    }
    m_navigationStarted = now;
    m_navigationMoved = 0;
    m_navigationValid = true;
    actor->GetEntity()->SetPos(m_navigationFrom[m_navigationPhase]);
    actor->SetViewRotation(Quat::CreateRotationVDir((m_navigationTo[m_navigationPhase] - m_navigationFrom[m_navigationPhase]).GetNormalizedSafe()));
}
