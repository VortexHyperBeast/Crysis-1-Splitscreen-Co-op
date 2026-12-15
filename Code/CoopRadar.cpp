#include "StdAfx.h"
#include "CoopRadar.h"
#include "CoopRules.h"
#include "CoopObjectives.h"
#include "Game.h"
#include "GameCVars.h"
#include "Actor.h"
#include "HUD/HUD.h"
#include "HUD/HUDRadar.h"
#include <IAISystem.h>
#include <IAgent.h>
#include <IVehicleSystem.h>

namespace
{
CCoopRules* Rules() { return static_cast<CCoopRules*>(g_pGame->GetGameRules()); }

// IAISystem::GetDetectionLevels reports only the AI system's one player (the
// first to join); the others' levels gather but are never read or reset. Each
// player's CAIActor keeps them as four floats (puppet exposure, puppet threat,
// vehicle exposure, vehicle threat) the enemies raise to their maximum, then the
// four the system snapshots for its player. Snapshot and reset them for every
// player, as the system does for its one (CryAISystem x64, Crysis 1.2).
const int DetectionOffset = 502;
bool s_detectionBroken = false;

bool ReadDetection(IAIObject* object, SAIDetectionLevels& levels)
{
    IAIActor* actor = object && object->GetAIType() == AIOBJECT_PLAYER ? object->CastToIAIActor() : nullptr;
    if (!actor || s_detectionBroken) return false;
    float* raw = reinterpret_cast<float*>(actor) + DetectionOffset;
    for (int i = 0; i < 8; ++i)
        if (!(raw[i] >= 0.0f && raw[i] <= 1.001f))
        {
            // A different AI build: leave its memory alone.
            s_detectionBroken = true;
            CryLogAlways("[CrysisCoop] RADAR detection levels unavailable value=%f index=%d", raw[i], i);
            return false;
        }
    // The system's own player was also snapshotted (and reset) by it.
    levels = SAIDetectionLevels(max(raw[0], raw[4]), max(raw[1], raw[5]), max(raw[2], raw[6]), max(raw[3], raw[7]));
    for (int i = 0; i < 4; ++i) raw[i] = 0.0f;
    return true;
}

uint8 Percent(float value) { return uint8(clamp_tpl(int(value * 100.0f + 0.5f), 0, 100)); }

// What CHUDRadar::UpdateRadarEntities reads from this AI object, for the players.
uint8 ReadState(IAIObject* object, IAIObject* player)
{
    uint8 state = CCoopRadar::Known;
    if (object->IsHostile(player, false)) state |= CCoopRadar::Hostile;
    if (IUnknownProxy* proxy = object->GetProxy())
        state |= uint8(clamp_tpl(proxy->GetAlertnessState(), 0, 2)) << CCoopRadar::AlertShift;
    return state;
}
}

bool CoopRadar::Remote() { return CoopObjectives::Active() && !gEnv->bServer && Rules(); }

bool CoopRadar::State(EntityId id, int& state) { return Remote() && Rules()->Radar().State(id, state); }

// SP: an aggressive (non-vehicle) AI near the player shows even when not yet scanned.
bool CoopRadar::UnknownEnemy(EntityId id)
{
    int state = 0;
    return State(id, state) && (state & CCoopRadar::Hostile) && !(state & CCoopRadar::Vehicle);
}

void CoopRadar::DetectionLevels(SAIDetectionLevels& levels)
{
    levels.Reset();
    if (Remote()) Rules()->Radar().DetectionLevels(levels);
}

bool CoopRadar::KeepsAggressors() { return !Remote() || Rules()->Radar().Difficulty() < 4; }

void CCoopRadar::AIParams::SerializeWith(TSerialize ser)
{
    uint8 count = uint8(ids.size());
    ser.Value("count", count, 'ui8');
    if (ser.IsReading())
    {
        ids.resize(count);
        states.resize(count);
    }
    for (int i = 0; i < count; ++i)
    {
        ser.Value("id", ids[i], 'eid');
        ser.Value("state", states[i], 'ui8');
    }
}

void CCoopRadar::ThreatParams::SerializeWith(TSerialize ser)
{
    for (uint8& level : levels) ser.Value("level", level, 'ui8');
    ser.Value("difficulty", difficulty, 'ui8');
}

void CCoopRadar::JammerParams::SerializeWith(TSerialize ser)
{
    uint32 low = uint32(guid), high = uint32(guid >> 32);
    ser.Value("low", low);
    ser.Value("high", high);
    if (ser.IsReading()) guid = EntityGUID(high) << 32 | low;
    ser.Value("radius", radius);
}

void CCoopRadar::UpdateServer(CCoopRules& rules)
{
    IAISystem* ai = gEnv->pAISystem;
    const float now = gEnv->pTimer->GetCurrTime();
    if (!ai || now < m_nextUpdate) return;
    m_nextUpdate = now + 0.2f; // the radar's own scan rate

    // Every player is of the same species; any one stands for the team.
    IAIObject* player = nullptr;
    for (int channel : rules.Channels())
        if (CActor* actor = rules.GetActorByChannelId(channel))
            if (!player) player = actor->GetEntity()->GetAI();
    if (!player) return;

    std::map<EntityId, uint8> current;
    IActorIteratorPtr actors = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
    while (IActor* actor = actors->Next())
    {
        IEntity* entity = actor->GetEntity();
        IAIObject* object = entity ? entity->GetAI() : nullptr;
        if (actor->IsPlayer() || !object || object->GetAIType() == AIOBJECT_VEHICLE || entity->IsHidden() || actor->GetHealth() <= 0) continue;
        current[entity->GetId()] = ReadState(object, player);
    }
    IVehicleIteratorPtr vehicles = g_pGame->GetIGameFramework()->GetIVehicleSystem()->CreateVehicleIterator();
    while (IVehicle* vehicle = vehicles->Next())
    {
        IEntity* entity = vehicle->GetEntity();
        IAIObject* object = entity->GetAI();
        if (!object || object->GetAIType() != AIOBJECT_VEHICLE || entity->IsHidden()) continue;
        uint8 state = Known | Vehicle;
        // The radar judges a vehicle by its AI driver.
        if (IVehicleSeat* seat = vehicle->GetSeatById(1))
            if (seat->IsDriver())
                if (IEntity* driver = gEnv->pEntitySystem->GetEntity(seat->GetPassenger()))
                    if (IAIObject* driverAI = driver->GetAI())
                        state = (ReadState(driverAI, player) & ~Known) | Known | Vehicle | Driven;
        current[entity->GetId()] = state;
    }

    AIParams params;
    auto flush = [&]()
    {
        if (params.ids.empty()) return;
        rules.SendRadarAI(params);
        params.ids.clear();
        params.states.clear();
    };
    auto add = [&](EntityId id, uint8 state)
    {
        params.ids.push_back(id);
        params.states.push_back(state);
        if (params.ids.size() >= AIParams::MaxEntries) flush();
    };
    for (const auto& entry : current)
    {
        const auto sent = m_states.find(entry.first);
        if (sent == m_states.end() || sent->second != entry.second) add(entry.first, entry.second);
    }
    for (const auto& entry : m_states)
        if (!current.count(entry.first)) add(entry.first, 0);
    flush();
    m_states.swap(current);

    // The threat bar: how much each player is detected by the enemies.
    for (int channel : rules.Channels())
    {
        CActor* actor = rules.GetActorByChannelId(channel);
        IAIObject* object = actor ? actor->GetEntity()->GetAI() : nullptr;
        ThreatParams threat;
        threat.difficulty = uint8(clamp_tpl(g_pGameCVars->g_difficultyLevel, 0, 255));
        SAIDetectionLevels levels;
        // Read (and reset) while dead too: a revived player starts clear.
        if (ReadDetection(object, levels) && actor->GetHealth() > 0)
        {
            threat.levels[0] = Percent(levels.puppetExposure);
            threat.levels[1] = Percent(levels.puppetThreat);
            threat.levels[2] = Percent(levels.vehicleExposure);
            threat.levels[3] = Percent(levels.vehicleThreat);
        }
        ThreatParams& sent = m_sentThreat[channel];
        if (sent == threat) continue;
        if (!sent.levels[1] != !threat.levels[1] || !sent.levels[0] != !threat.levels[0])
            CryLogAlways("[CrysisCoop] RADAR threat channel=%d exposure=%d threat=%d vehicleExposure=%d vehicleThreat=%d",
                channel, threat.levels[0], threat.levels[1], threat.levels[2], threat.levels[3]);
        sent = threat;
        rules.SendRadarThreat(threat, channel);
    }
}

void CCoopRadar::SendSnapshot(CCoopRules& rules, int channel)
{
    AIParams params;
    for (const auto& entry : m_states)
    {
        params.ids.push_back(entry.first);
        params.states.push_back(entry.second);
        if (params.ids.size() >= AIParams::MaxEntries)
        {
            rules.SendRadarAI(params, channel);
            params.ids.clear();
            params.states.clear();
        }
    }
    if (!params.ids.empty()) rules.SendRadarAI(params, channel);
    m_sentThreat.erase(channel);
    if (m_jammer.guid) rules.SendRadarJammer(m_jammer, channel);
    for (EntityId id : m_tagged) rules.SendTag(id, channel);
}

void CCoopRadar::SetJammer(CCoopRules& rules, IEntity* entity, float radius)
{
    m_jammer.guid = entity ? entity->GetGuid() : 0;
    m_jammer.radius = entity ? radius : 0;
    rules.SendRadarJammer(m_jammer);
    CryLogAlways("[CrysisCoop] RADAR jammer server entity=%s radius=%.1f", entity ? entity->GetName() : "", m_jammer.radius);
}

// Binoculars tag: permanent as in the campaign, and on every player's radar.
void CCoopRadar::Tag(CCoopRules& rules, EntityId target)
{
    if (!target || !m_tagged.insert(target).second) return;
    for (int channel : rules.Channels()) rules.SendTag(target, channel);
}

void CCoopRadar::Receive(const AIParams& params)
{
    for (size_t i = 0; i < params.ids.size(); ++i)
    {
        if (!params.ids[i]) continue;
        if (params.states[i]) m_states[params.ids[i]] = params.states[i];
        else m_states.erase(params.ids[i]);
    }
}

bool CCoopRadar::State(EntityId id, int& state) const
{
    const auto found = m_states.find(id);
    if (found == m_states.end()) return false;
    state = found->second;
    return true;
}

void CCoopRadar::DetectionLevels(SAIDetectionLevels& levels) const
{
    levels = SAIDetectionLevels(m_threat.levels[0] / 100.0f, m_threat.levels[1] / 100.0f, m_threat.levels[2] / 100.0f, m_threat.levels[3] / 100.0f);
}

void CCoopRadar::UpdateClient(CHUD* hud)
{
    if (!hud || !hud->GetRadar()) return;
    if (m_hud != hud)
    {
        m_hud = hud;
        m_jammerDirty = m_jammer.guid != 0;
    }
    if (!m_jammerDirty) return;
    if (!m_jammer.guid)
    {
        hud->GetRadar()->SetJammer(0);
        m_jammerDirty = false;
        CryLogAlways("[CrysisCoop] RADAR jammer applied entity= radius=0");
        return;
    }
    // The entity may still be streaming in.
    IEntity* entity = gEnv->pEntitySystem->GetEntity(gEnv->pEntitySystem->FindEntityByGuid(m_jammer.guid));
    if (!entity) return;
    hud->GetRadar()->SetJammer(entity->GetId(), m_jammer.radius);
    m_jammerDirty = false;
    CryLogAlways("[CrysisCoop] RADAR jammer applied entity=%s radius=%.1f", entity->GetName(), m_jammer.radius);
}
