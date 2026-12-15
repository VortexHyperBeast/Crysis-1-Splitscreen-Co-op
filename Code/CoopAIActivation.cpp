#include "StdAfx.h"
#include "CoopAIActivation.h"
#include "Game.h"
#include "Actor.h"
#include <IAgent.h>
#include <IGameObject.h>
#include <IMovementController.h>
#include <IPhysics.h>
#include <vector>

namespace
{
// A soldier wakes once a player comes within half again its sight range (never
// nearer than WakeMin), sees it unobstructed within ViewWakeMax, or engages it
// with gunfire/impacts/explosions/hits, and sleeps again past that plus SleepMargin.
constexpr float WakeMin = 100.0f;
constexpr float WakeMax = 300.0f;
constexpr float ViewWakeMax = 300.0f;
constexpr float ViewWakeCos = 0.64f; // ~50 deg half-angle (~100 deg cone)
constexpr float ViewHoldSeconds = 5.0f;
constexpr float AlertWakeMax = 300.0f;
constexpr float GroupWakeRadius = 60.0f;
constexpr float SleepMargin = 25.0f;
constexpr float Interval = 0.5f;

struct PlayerView
{
    Vec3 pos;
    Vec3 eye;
    Vec3 dir;
    IPhysicalEntity* physics;
};

bool CanWake(IActor* actor, bool wasAsleep)
{
    if (!actor || actor->IsPlayer() || actor->GetHealth() <= 0) return false;
    IEntity* entity = actor->GetEntity();
    if (!entity || entity->IsHidden() || actor->GetLinkedVehicle()) return false;
    IAIObject* ai = entity->GetAI();
    return ai && (wasAsleep || ai->IsEnabled());
}

float WakeRange(IEntity* entity, IAIObject* ai)
{
    float sight = 0;
    if (IAIActor* actorAI = ai ? ai->CastToIAIActor() : nullptr)
    {
        const AgentPerceptionParameters& params = actorAI->GetParameters().m_PerceptionParams;
        sight = max(params.sightRange, params.sightRangeVehicle);
    }
    if (sight <= 0)
    {
        SmartScriptTable properties, perception;
        if (IScriptTable* table = entity->GetScriptTable())
            if (table->GetValue("Properties", properties) && properties->GetValue("Perception", perception))
            {
                float vehicleSight = 0;
                perception->GetValue("sightrange", sight);
                if (perception->GetValue("sightrangeVehicle", vehicleSight) && vehicleSight > sight)
                    sight = vehicleSight;
            }
    }
    return clamp_tpl(sight * 1.5f, WakeMin, WakeMax);
}

bool VisibleToAnyPlayer(const Vec3& position, const std::vector<PlayerView>& players)
{
    const Vec3 target = position + Vec3(0, 0, 1.4f);
    for (const PlayerView& player : players)
    {
        const Vec3 offset = target - player.eye;
        const float distSq = offset.GetLengthSquared();
        if (distSq > ViewWakeMax * ViewWakeMax || distSq < 1.0f) continue;
        const float dist = sqrt_tpl(distSq);
        if (offset.Dot(player.dir) < dist * ViewWakeCos) continue;
        ray_hit hit;
        IPhysicalEntity* skip[1] = { player.physics };
        // Pierce foliage, glass and fences just like the renderer's visibility test.
        const int blocked = gEnv->pPhysicalWorld->RayWorldIntersection(
            player.eye, offset, ent_terrain | ent_static,
            rwi_pierceability0 | rwi_ignore_noncolliding | rwi_any_hit,
            &hit, 1, player.physics ? skip : nullptr, player.physics ? 1 : 0);
        if (!blocked) return true;
    }
    return false;
}
}

CCoopAIActivation* CCoopAIActivation::s_instance = nullptr;

CCoopAIActivation::CCoopAIActivation()
{
    s_instance = this;
}

CCoopAIActivation::~CCoopAIActivation()
{
    if (s_instance == this) s_instance = nullptr;
}

void CCoopAIActivation::WakeNow(IActor* actor, float until)
{
    if (!actor) return;
    const EntityId id = actor->GetEntityId();
    const auto known = m_asleep.find(id);
    const bool wasAsleep = known != m_asleep.end() && known->second;
    if (!CanWake(actor, wasAsleep)) return;
    float& deadline = m_wakeUntil[id];
    if (until > deadline) deadline = until;
    if (wasAsleep)
    {
        known->second = false;
        actor->GetGameObject()->SetAIActivation(eGOAIAM_Always);
        if (IAIObject* ai = actor->GetEntity()->GetAI())
            if (!ai->IsEnabled()) ai->Event(AIEVENT_WAKEUP, nullptr);
    }
}

void CCoopAIActivation::WakeGroupNear(int groupId, const Vec3& anchor, float radius, float until)
{
    if (groupId <= 0) return;
    const float radiusSq = radius * radius;
    IActorIteratorPtr it = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
    while (IActor* actor = it->Next())
    {
        const auto known = m_asleep.find(actor->GetEntityId());
        const bool wasAsleep = known != m_asleep.end() && known->second;
        if (!CanWake(actor, wasAsleep)) continue;
        IAIObject* ai = actor->GetEntity()->GetAI();
        if (!ai || ai->GetGroupId() != groupId) continue;
        if ((actor->GetEntity()->GetWorldPos() - anchor).GetLengthSquared() <= radiusSq)
            WakeNow(actor, until);
    }
}

void CCoopAIActivation::WakeActor(EntityId id, float holdSeconds)
{
    if (!s_instance || !gEnv->bServer || !id) return;
    IActor* actor = g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(id);
    if (!actor || actor->IsPlayer()) return;
    IEntity* entity = actor->GetEntity();
    if (!entity || entity->IsHidden()) return;
    const float until = gEnv->pTimer->GetCurrTime() + holdSeconds;
    s_instance->WakeNow(actor, until);
    if (IAIObject* ai = entity->GetAI())
        s_instance->WakeGroupNear(ai->GetGroupId(), entity->GetWorldPos(), GroupWakeRadius, until);
}

void CCoopAIActivation::WakeAround(const Vec3& pos, float radius, float holdSeconds)
{
    if (!s_instance || !gEnv->bServer || radius <= 0) return;
    const float clamped = min(radius, 400.0f);
    const float radiusSq = clamped * clamped;
    const float until = gEnv->pTimer->GetCurrTime() + holdSeconds;
    std::vector<std::pair<int, Vec3>> groups;
    IActorIteratorPtr it = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
    while (IActor* actor = it->Next())
    {
        const auto known = s_instance->m_asleep.find(actor->GetEntityId());
        const bool wasAsleep = known != s_instance->m_asleep.end() && known->second;
        if (!CanWake(actor, wasAsleep)) continue;
        const Vec3 actorPos = actor->GetEntity()->GetWorldPos();
        if ((actorPos - pos).GetLengthSquared() > radiusSq) continue;
        s_instance->WakeNow(actor, until);
        if (IAIObject* ai = actor->GetEntity()->GetAI())
            if (ai->GetGroupId() > 0) groups.push_back({ ai->GetGroupId(), actorPos });
    }
    for (const auto& entry : groups)
        s_instance->WakeGroupNear(entry.first, entry.second, GroupWakeRadius, until);
}

void CCoopAIActivation::WakeNearRay(const Vec3& origin, const Vec3& dir, float range, float lateralRadius, float holdSeconds)
{
    if (!s_instance || !gEnv->bServer || range <= 0 || lateralRadius <= 0) return;
    const Vec3 unit = dir.GetNormalizedSafe(ZERO);
    if (unit.IsZero()) return;
    const float maxDist = min(range, 400.0f);
    const float lateralSq = lateralRadius * lateralRadius;
    const float until = gEnv->pTimer->GetCurrTime() + holdSeconds;
    std::vector<std::pair<int, Vec3>> groups;
    IActorIteratorPtr it = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
    while (IActor* actor = it->Next())
    {
        const auto known = s_instance->m_asleep.find(actor->GetEntityId());
        const bool wasAsleep = known != s_instance->m_asleep.end() && known->second;
        if (!CanWake(actor, wasAsleep)) continue;
        const Vec3 actorPos = actor->GetEntity()->GetWorldPos();
        const Vec3 toActor = actorPos - origin;
        const float along = toActor.Dot(unit);
        if (along < -lateralRadius || along > maxDist + lateralRadius) continue;
        const float clampedAlong = clamp_tpl(along, 0.0f, maxDist);
        const Vec3 closest = origin + unit * clampedAlong;
        if ((actorPos - closest).GetLengthSquared() > lateralSq) continue;
        s_instance->WakeNow(actor, until);
        if (IAIObject* ai = actor->GetEntity()->GetAI())
            if (ai->GetGroupId() > 0) groups.push_back({ ai->GetGroupId(), actorPos });
    }
    for (const auto& entry : groups)
        s_instance->WakeGroupNear(entry.first, entry.second, GroupWakeRadius, until);
}

bool CCoopAIActivation::IsAsleep(EntityId id)
{
    if (!s_instance) return false;
    const auto known = s_instance->m_asleep.find(id);
    return known != s_instance->m_asleep.end() && known->second;
}

bool CCoopAIActivation::IsAwake(EntityId id)
{
    if (!s_instance) return false;
    const auto known = s_instance->m_asleep.find(id);
    return known != s_instance->m_asleep.end() && !known->second;
}

void CCoopAIActivation::UpdateServer(float frameTime)
{
    // For comparison runs: every soldier stays awake, as before.
    static const bool disabled = gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_noaiactivation") != nullptr;
    if (disabled || (m_timer -= frameTime) > 0) return;
    m_timer = Interval;
    const bool reassert = ++m_ticks % 4 == 0;
    if (ICVar* always = gEnv->pConsole->GetCVar("ai_UpdateAllAlways"))
        if (!always->GetIVal()) return;
    IActorSystem* actors = g_pGame->GetIGameFramework()->GetIActorSystem();
    std::vector<PlayerView> players;
    IActorIteratorPtr it = actors->CreateActorIterator();
    while (IActor* actor = it->Next())
        if (actor->IsPlayer() && actor->GetHealth() > 0 && !static_cast<CActor*>(actor)->GetSpectatorMode())
        {
            const Vec3 pos = actor->GetEntity()->GetWorldPos();
            Vec3 eye = pos + Vec3(0, 0, 1.6f);
            Vec3 dir = actor->GetEntity()->GetWorldRotation().GetColumn1();
            if (IMovementController* mc = actor->GetMovementController())
            {
                SMovementState state;
                mc->GetMovementState(state);
                if (!state.eyePosition.IsZero()) eye = state.eyePosition;
                if (state.eyeDirection.GetLengthSquared() > 0.01f) dir = state.eyeDirection.GetNormalized();
            }
            players.push_back({ pos, eye, dir, actor->GetEntity()->GetPhysics() });
        }
    // A team between death and respawn changes nothing.
    if (players.empty()) return;
    const float now = gEnv->pTimer->GetCurrTime();
    // Forget actors that are gone, dead or hidden; hiding already disables their AI.
    for (auto known = m_asleep.begin(); known != m_asleep.end();)
    {
        IActor* actor = actors->GetActor(known->first);
        if (!actor || actor->GetHealth() <= 0 || actor->GetEntity()->IsHidden() || actor->GetLinkedVehicle())
        {
            if (actor && known->second) actor->GetGameObject()->SetAIActivation(eGOAIAM_Always);
            m_wakeUntil.erase(known->first);
            known = m_asleep.erase(known);
        }
        else ++known;
    }
    for (auto hold = m_wakeUntil.begin(); hold != m_wakeUntil.end();)
    {
        IActor* actor = actors->GetActor(hold->first);
        if (!actor || actor->GetHealth() <= 0 || actor->GetEntity()->IsHidden() || now >= hold->second)
            hold = m_wakeUntil.erase(hold);
        else ++hold;
    }
    unsigned awake = 0, asleep = 0, stale = 0, always = 0, hidden = 0, skipped = 0;
    it = actors->CreateActorIterator();
    while (IActor* actor = it->Next())
    {
        IEntity* entity = actor->GetEntity();
        IAIObject* ai = entity->GetAI();
        if (actor->IsPlayer()) continue;
        if (!ai || actor->GetHealth() <= 0 || entity->IsHidden() || actor->GetLinkedVehicle())
        {
            // Hidden: the level has not brought it in yet (or has put it away).
            ++(entity->IsHidden() ? hidden : skipped);
            continue;
        }
        IUnknownProxy* proxy = ai->GetProxy();
        const auto known = m_asleep.find(entity->GetId());
        if (!proxy || proxy->IsUpdateAlways())
        {
            ++always;
            // Opted out since (AI.AutoDisable 0, AI:AutoDisable): awake for good.
            if (known != m_asleep.end())
            {
                if (known->second) actor->GetGameObject()->SetAIActivation(eGOAIAM_Always);
                m_asleep.erase(known);
            }
            continue;
        }
        const Vec3 position = entity->GetWorldPos();
        float nearest = FLT_MAX;
        for (const PlayerView& player : players) nearest = min(nearest, (player.pos - position).GetLengthSquared());
        const int alertness = proxy->GetAlertnessState();
        // Once alerted/engaged a soldier holds on to its fight out to AlertWakeMax.
        float range = WakeRange(entity, ai);
        if (alertness >= 1) range = max(range, AlertWakeMax);
        const bool wasAsleep = known != m_asleep.end() && known->second;
        // The engine's own update test (CGameObject) for one put to sleep earlier.
        if (wasAsleep && proxy->IfShouldUpdate()) ++stale;
        const float limit = wasAsleep ? range : range + SleepMargin;
        const auto hold = m_wakeUntil.find(entity->GetId());
        bool wake = nearest <= limit * limit || (hold != m_wakeUntil.end() && now < hold->second);
        if (!wake && nearest <= ViewWakeMax * ViewWakeMax && VisibleToAnyPlayer(position, players))
        {
            wake = true;
            float& deadline = m_wakeUntil[entity->GetId()];
            if (now + ViewHoldSeconds > deadline) deadline = now + ViewHoldSeconds;
        }
        if (known == m_asleep.end() || wake == wasAsleep || (!wake && reassert))
        {
            actor->GetGameObject()->SetAIActivation(wake ? eGOAIAM_Always : eGOAIAM_Never);
            if (wake && wasAsleep && !ai->IsEnabled()) ai->Event(AIEVENT_WAKEUP, nullptr);
        }
        m_asleep[entity->GetId()] = !wake;
        ++(wake ? awake : asleep);
    }
    // At most every ten seconds: a log line stalls the frame it lands on.
    if ((m_logTimer -= Interval) > 0) return;
    const uint64 signature = ((((uint64(awake) * 1000 + asleep) * 1000 + stale) * 1000 + always) * 1000 + hidden) * 1000 + skipped;
    if (signature != m_logged)
    {
        m_logged = signature;
        m_logTimer = 10.0f;
        CryLogAlways("[CrysisCoop] AI activation awake=%u asleep=%u stale=%u always=%u hidden=%u skipped=%u players=%u",
            awake, asleep, stale, always, hidden, skipped, unsigned(players.size()));
    }
}
