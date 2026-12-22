#include "StdAfx.h"
#include "CoopObjectives.h"
#include "CoopRules.h"
#include "CoopMode.h"
#include "Game.h"
#include "HUD/HUD.h"
#include "HUD/HUDRadar.h"
#include <set>

namespace
{
CCoopRules* Rules() { return static_cast<CCoopRules*>(g_pGame->GetGameRules()); }
}

bool CoopObjectives::Active() { return gEnv->bMultiplayer && CoopMode::Ai(); }

bool CoopObjectives::SetStatus(const char* id, int status, bool silent)
{
    if (!Active()) return false;
    if (gEnv->bServer && Rules()) Rules()->Objectives().SetStatus(*Rules(), id, status, silent);
    return true;
}

bool CoopObjectives::SetEntity(const char* id, EntityId entity)
{
    if (!Active()) return false;
    if (gEnv->bServer && Rules()) Rules()->Objectives().SetEntity(*Rules(), id, entity);
    return true;
}

bool CoopObjectives::SetMain(const char* id, bool goal)
{
    if (!Active()) return false;
    if (gEnv->bServer && Rules()) Rules()->Objectives().SetMain(*Rules(), id, goal);
    return true;
}

int CoopObjectives::GetStatus(const char* id) { return Rules() ? Rules()->Objectives().GetStatus(id) : 0; }
const char* CoopObjectives::GetMain() { return Rules() ? Rules()->Objectives().GetMain() : ""; }

void CCoopObjectives::Params::SerializeWith(TSerialize ser)
{
    ser.Value("kind", kind, 'ui8');
    ser.Value("status", status, 'ui8');
    ser.Value("id", id);
    // MissionObjective entities are client-only: their numeric entity IDs are
    // different on each peer and cannot be serialized as network entity IDs.
    uint32 low = uint32(targetGuid), high = uint32(targetGuid >> 32);
    ser.Value("guidLow", low);
    ser.Value("guidHigh", high);
    if (ser.IsReading()) targetGuid = EntityGUID(high) << 32 | low;
    ser.Value("target", targetName);
    ser.Value("silent", silent);
}

void CCoopObjectives::SetStatus(CCoopRules& rules, const char* id, int status, bool silent)
{
    if (!id || !*id || status < CHUDMissionObjective::FIRST || status > CHUDMissionObjective::LAST) return;
    State& state = m_states[id];
    if (state.value.status == status) return;
    if (gEnv->bServer && state.value.status == 1 && status == 3 && gEnv->pScriptSystem)
    {
        // A finished objective that becomes active again: show who asked (the Lua call chain).
        const char* code = "if debug and debug.traceback then System.LogAlways('[CrysisCoop] OBJECTIVE reverted from Lua: '..debug.traceback('',2)) end";
        gEnv->pScriptSystem->ExecuteBuffer(code, strlen(code));
        // A late or repeated activation (a dialog that ends after the players are already in the zone)
        // must not undo it: a finished objective stays finished for two minutes.
        if (gEnv->pTimer->GetCurrTime() - state.doneAt < 120)
        {
            CryLogAlways("[CrysisCoop] OBJECTIVE id=%s kept completed (activation %.0f s after completion ignored)", id, gEnv->pTimer->GetCurrTime() - state.doneAt);
            return;
        }
    }
    if (status == 1) state.doneAt = gEnv->pTimer->GetCurrTime();
    state.value.id = id;
    state.value.status = status;
    state.value.silent = silent;
    rules.SendObjective(state.value);
    CryLogAlways("[CrysisCoop] OBJECTIVE server id=%s status=%d target=%s silent=%d", id, status, state.value.targetName.c_str(), silent);
}

void CCoopObjectives::SetEntity(CCoopRules& rules, const char* id, EntityId entity)
{
    if (!id || !*id) return;
    IEntity* target = gEnv->pEntitySystem->GetEntity(entity);
    State& state = m_states[id];
    const EntityGUID guid = target ? target->GetGuid() : 0;
    const string name = target ? target->GetName() : "";
    if (state.value.targetGuid == guid && state.value.targetName == name) return;
    state.value.id = id;
    state.value.targetGuid = guid;
    state.value.targetName = name;
    Params params = state.value;
    params.silent = true;
    rules.SendObjective(params);
}

void CCoopObjectives::SetMain(CCoopRules& rules, const char* id, bool goal)
{
    if (!id || !*id) return;
    string& current = goal ? m_goal : m_main;
    if (current == id) return;
    current = id;
    Params params;
    params.kind = goal ? Params::Goal : Params::Main;
    params.id = id;
    rules.SendObjective(params);
}

int CCoopObjectives::GetStatus(const char* id) const
{
    const auto found = m_states.find(id ? id : "");
    return found != m_states.end() ? found->second.value.status : CHUDMissionObjective::DEACTIVATED;
}

void CCoopObjectives::SetRadar(CCoopRules& rules, IEntity* entity, int bit, bool enabled)
{
    if (!entity || (bit != 1 && bit != 2)) return;
    string id;
    if (entity->GetGuid()) id.Format("%llx", entity->GetGuid());
    else id = entity->GetName();
    State& state = m_radar[id];
    Params& value = state.value;
    const int status = enabled ? value.status | bit : value.status & ~bit;
    if (!value.id.empty() && value.status == status) return;
    value.kind = Params::Radar;
    value.id = id;
    value.status = status;
    value.targetGuid = entity->GetGuid();
    value.targetName = entity->GetName();
    rules.SendObjective(value);
    CryLogAlways("[CrysisCoop] RADAR server target=%s forced=%d teammate=%d", value.targetName.c_str(), status & 1, (status >> 1) & 1);
}

void CCoopObjectives::SendSnapshot(CCoopRules& rules, int channel) const
{
    for (const auto& entry : m_states)
    {
        Params params = entry.second.value;
        if (params.id.empty()) continue;
        params.silent = true;
        rules.SendObjective(params, channel);
    }
    for (int kind : { Params::Main, Params::Goal })
    {
        Params params;
        params.kind = kind;
        params.id = kind == Params::Main ? m_main : m_goal;
        if (!params.id.empty()) rules.SendObjective(params, channel);
    }
    for (const auto& entry : m_radar) rules.SendObjective(entry.second.value, channel);
    CryLogAlways("[CrysisCoop] OBJECTIVE snapshot channel=%d count=%u", channel, unsigned(m_states.size()));
}

void CCoopObjectives::Receive(const Params& params)
{
    if (params.id.empty()) return;
    if (params.kind == Params::Main) { m_main = params.id; m_mainDirty = true; }
    else if (params.kind == Params::Goal) { m_goal = params.id; m_goalDirty = true; }
    else if (params.kind == Params::Radar)
    {
        State& state = m_radar[params.id];
        state.value = params;
        state.dirty = true;
    }
    else if (params.kind == Params::Objective && params.status >= CHUDMissionObjective::FIRST && params.status <= CHUDMissionObjective::LAST)
    {
        State& state = m_states[params.id];
        // An entity-only change must not repeat an activation notification.
        if (state.value.status != params.status) state.notify = !params.silent;
        state.value = params;
        state.dirty = true;
    }
}

void CCoopObjectives::UpdateClient(CHUD* hud)
{
    if (!hud || !hud->GetRadar() || !g_pGame->GetIGameFramework()->IsGameStarted()) return;
    if (m_hud != hud)
    {
        m_hud = hud;
        for (auto& entry : m_states) entry.second.dirty = true;
        for (auto& entry : m_radar) entry.second.dirty = true;
        m_mainDirty = m_goalDirty = true;
    }
    auto& system = hud->GetMissionObjectiveSystem();
    for (auto& entry : m_radar)
    {
        State& state = entry.second;
        if (!state.dirty) continue;
        const Params& value = state.value;
        IEntity* target = value.targetGuid ? gEnv->pEntitySystem->GetEntity(gEnv->pEntitySystem->FindEntityByGuid(value.targetGuid)) :
            gEnv->pEntitySystem->FindEntityByName(value.targetName.c_str());
        // The entity may still be streaming in when a join snapshot arrives.
        if (!target) continue;
        if (value.status & 1) hud->GetRadar()->AddEntityToRadar(target->GetId());
        else hud->GetRadar()->RemoveFromRadar(target->GetId());
        hud->GetRadar()->SetTeamMate(target->GetId(), (value.status & 2) != 0);
        state.dirty = false;
        CryLogAlways("[CrysisCoop] RADAR applied target=%s forced=%d teammate=%d", value.targetName.c_str(), value.status & 1, (value.status >> 1) & 1);
    }
    std::set<EntityId> touched;
    for (auto& entry : m_states)
    {
        State& state = entry.second;
        const Params& value = state.value;
        CHUDMissionObjective* objective = system.GetMissionObjective(value.id.c_str());
        // Loading the level/HUD can finish after receipt of the RMI.
        if (!objective) continue;
        IEntity* target = value.targetGuid ? gEnv->pEntitySystem->GetEntity(gEnv->pEntitySystem->FindEntityByGuid(value.targetGuid)) : nullptr;
        // Names are only a fallback for runtime entities without a GUID. The
        // campaign can place several entities with the same name.
        if (!value.targetGuid && !value.targetName.empty()) target = gEnv->pEntitySystem->FindEntityByName(value.targetName.c_str());
        const EntityId tracked = target ? target->GetId() : 0;
        const bool statusChanged = objective->GetStatus() != value.status;
        if (!state.dirty && !statusChanged && objective->GetTrackedEntity() == tracked) continue;
        touched.insert(objective->GetTrackedEntity());
        touched.insert(tracked);
        objective->SetTrackedEntity(tracked);
        objective->SetSilent(!state.notify);
        if (statusChanged) objective->SetStatus(static_cast<CHUDMissionObjective::HUDMissionStatus>(value.status));
        else hud->UpdateObjective(objective);
        objective->SetSilent(false);
        state.notify = false;
        state.dirty = false;
        CryLogAlways("[CrysisCoop] OBJECTIVE applied id=%s status=%d target=%s entity=%u secondary=%d", value.id.c_str(), value.status,
            value.targetName.c_str(), tracked, objective->IsSecondary());
    }
    // Two objectives may track the same actor or vehicle. Completing either
    // must not remove the other's marker; rebuild only the affected targets.
    if (!touched.empty())
    {
        for (EntityId id : touched) hud->GetRadar()->UpdateMissionObjective(id, false, "", false);
        for (bool secondary : { false, true })
            for (const auto& entry : m_states)
                if (CHUDMissionObjective* objective = system.GetMissionObjective(entry.first.c_str()))
                    if (objective->IsActivated() && objective->IsSecondary() == secondary && touched.count(objective->GetTrackedEntity()))
                        hud->GetRadar()->UpdateMissionObjective(objective->GetTrackedEntity(), true, objective->GetMapLabel(), secondary);
    }
    if (m_mainDirty && !m_main.empty() && system.GetMissionObjective(m_main.c_str()))
    {
        hud->SetMainObjective(m_main.c_str(), false);
        m_mainDirty = false;
    }
    if (m_goalDirty && !m_goal.empty() && system.GetMissionObjective(m_goal.c_str()))
    {
        hud->SetMainObjective(m_goal.c_str(), true);
        m_goalDirty = false;
    }
}
