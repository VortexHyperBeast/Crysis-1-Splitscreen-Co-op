#include "StdAfx.h"
#include "CoopVisibility.h"
#include "CoopRules.h"
#include "CoopMode.h"
#include "Game.h"
#include <IActorSystem.h>
#include <IVehicleSystem.h>
#include <IItemSystem.h>
#include <ILevelSystem.h>
#include <IMovieSystem.h>
#include <IAgent.h>
#include <ScriptHelpers.h>
#include <algorithm>
#include <set>

namespace
{
// Purely visual and audible entities that live on the clients, as the level
// generator's ClientEntities: each event sent to one reaches them there.
const char* const ClientClasses[] = { "ParticleEffect", "Light", "VolumeObject", "Cloud", "FogVolume", "SoundEventSpot",
    "AmbientVolume", "RandomSoundVolume", "WindArea", "MissionObjective", "InteractiveEntity", "MusicThemeSelector",
    "MusicMoodSelector", "MusicPlayPattern", "MusicEndTheme", "MusicLogicTrigger", "Lightning" };

bool Destroyed(IEntity* entity)
{
    if (strcmp(entity->GetClass()->GetName(), "DestroyableObject") != 0) return false;
    auto* script = static_cast<IEntityScriptProxy*>(entity->GetProxy(ENTITY_PROXY_SCRIPT));
    return script && script->IsInState("Dead");
}

void ApplyDestruction(IEntity* entity, bool destroyed, bool snapshot)
{
    if (strcmp(entity->GetClass()->GetName(), "DestroyableObject") != 0) return;
    bool exploded = false;
    if (IScriptTable* script = entity->GetScriptTable()) script->GetValue("exploded", exploded);
    if (exploded == destroyed) return;
    if (IScriptTable* script = entity->GetScriptTable())
        Script::CallMethod(script, "CoopApplyDestruction", destroyed, snapshot);
    CryLogAlways("[CrysisCoop] DESTRUCTION applied entity=%s destroyed=%d snapshot=%d", entity->GetName(), destroyed, snapshot);
}

bool CurrentLevel(string& name, bool started)
{
    IGameFramework* framework = g_pGame->GetIGameFramework();
    ILevel* level = framework->GetILevelSystem()->GetCurrentLevel();
    if (!level || (started && !framework->IsGameStarted())) return false;
    name = level->GetLevelInfo()->GetName();
    return true;
}
}

void CCoopVisibility::Params::SerializeWith(TSerialize ser)
{
    ser.Value("kind", kind, 'ui8');
    uint8 count = uint8(guids.size());
    ser.Value("count", count, 'ui8');
    if (ser.IsReading())
    {
        guids.resize(count);
        hidden.resize(count);
        destroyed.resize(count);
    }
    for (int i = 0; i < count; ++i)
    {
        uint32 low = uint32(guids[i]), high = uint32(guids[i] >> 32);
        bool value = hidden[i];
        bool dead = destroyed[i];
        ser.Value("low", low);
        ser.Value("high", high);
        ser.Value("hidden", value, 'bool');
        ser.Value("destroyed", dead, 'bool');
        if (ser.IsReading())
        {
            guids[i] = EntityGUID(high) << 32 | low;
            hidden[i] = value;
            destroyed[i] = dead;
        }
    }
}

// Only what the level placed has the same GUID on every peer.
bool CCoopVisibility::Tracked(IEntity* entity)
{
    if (!entity || !entity->GetGuid() || (entity->GetFlags() & (ENTITY_FLAG_CLIENT_ONLY | ENTITY_FLAG_SERVER_ONLY)))
        return false;
    const char* name = entity->GetClass()->GetName();
    for (const char* client : ClientClasses)
        if (stricmp(name, client) == 0) return false;
    IGameFramework* framework = g_pGame->GetIGameFramework();
    // A player's body and the items in hands follow their own owners.
    if (stricmp(name, "Player") == 0 || framework->GetIItemSystem()->GetItem(entity->GetId())) return false;
    IActor* actor = framework->GetIActorSystem()->GetActor(entity->GetId());
    return !actor || !actor->IsPlayer();
}

void CCoopVisibility::Track(const string& level)
{
    m_level = level;
    m_known.clear();
    int hidden = 0;
    IEntityItPtr entities = gEnv->pEntitySystem->GetEntityIterator();
    while (!entities->IsEnd())
        if (IEntity* entity = entities->Next())
            if (Tracked(entity))
            {
                m_known.push_back({ entity->GetId(), entity->GetGuid(), entity->IsHidden(), Destroyed(entity), strcmp(entity->GetClass()->GetName(), "DestroyableObject") == 0 });
                hidden += entity->IsHidden() ? 1 : 0;
            }
    CryLogAlways("[CrysisCoop] VISIBILITY tracking level=%s entities=%u hidden=%d", level.c_str(), unsigned(m_known.size()), hidden);
}

void CCoopVisibility::UpdateServer(CCoopRules& rules)
{
    string level;
    if (!CurrentLevel(level, true)) return;
    if (level != m_level) Track(level);
    Params changes;
    for (Known& known : m_known)
    {
        IEntity* entity = gEnv->pEntitySystem->GetEntity(known.id);
        if (!entity || entity->GetGuid() != known.guid) continue;
        const bool destroyed = known.breaks && Destroyed(entity);   // thousands of entities, every frame
        if (entity->IsHidden() == known.hidden && destroyed == known.destroyed) continue;
        known.hidden = entity->IsHidden();
        known.destroyed = destroyed;
        changes.guids.push_back(known.guid);
        changes.hidden.push_back(known.hidden);
        changes.destroyed.push_back(destroyed);
        CryLogAlways("[CrysisCoop] VISIBILITY changed entity=%s hidden=%d", entity->GetName(), known.hidden ? 1 : 0);
        if (changes.guids.size() == Params::MaxEntries)
        {
            rules.SendVisibility(changes);
            changes = Params();
        }
    }
    if (!changes.guids.empty()) rules.SendVisibility(changes);
}

void CCoopVisibility::SendSnapshot(CCoopRules& rules, int channel)
{
    // The changes that follow are measured from this same state.
    string level;
    if (CurrentLevel(level, false) && level != m_level) Track(level);
    Params params;
    params.kind = Params::eSnapshot;
    int hidden = 0;
    IEntityItPtr entities = gEnv->pEntitySystem->GetEntityIterator();
    while (!entities->IsEnd())
    {
        IEntity* entity = entities->Next();
        if (!entity || !Tracked(entity)) continue;
        const bool destroyed = Destroyed(entity);
        if (!entity->IsHidden() && !destroyed) continue;
        params.guids.push_back(entity->GetGuid());
        params.hidden.push_back(entity->IsHidden());
        params.destroyed.push_back(destroyed);
        hidden += entity->IsHidden() ? 1 : 0;
        if (params.guids.size() == Params::MaxEntries)
        {
            rules.SendVisibility(params, channel);
            params = Params();
            params.kind = Params::eSnapshot;
        }
    }
    params.kind = Params::eSnapshotEnd;
    rules.SendVisibility(params, channel);
    CryLogAlways("[CrysisCoop] VISIBILITY snapshot sent channel=%d hidden=%d", channel, hidden);
}

void CCoopVisibility::Receive(const Params& params)
{
    if (gEnv->bServer) return;
    if (params.kind == Params::eChanges)
    {
        for (size_t i = 0; i < params.guids.size(); ++i)
        {
            IEntity* entity = gEnv->pEntitySystem->GetEntity(gEnv->pEntitySystem->FindEntityByGuid(params.guids[i]));
            if (params.destroyed[i])
                CryLogAlways("[CrysisCoop] DESTRUCTION received guid=%llx entity=%s tracked=%d flags=%x state=%d", params.guids[i],
                    entity ? entity->GetName() : "missing", Tracked(entity), entity ? entity->GetFlags() : 0, entity ? Destroyed(entity) : 0);
            if (!Tracked(entity)) continue;
            ApplyDestruction(entity, params.destroyed[i], false);
            // The latest word from the server replaces one still waiting.
            m_pending.erase(std::remove_if(m_pending.begin(), m_pending.end(),
                [entity](const Pending& pending) { return pending.id == entity->GetId(); }), m_pending.end());
            if (entity->IsHidden() == params.hidden[i])
            {
                m_clientHidden[entity->GetGuid()] = params.hidden[i];
                continue;
            }
            const float ahead = SceneKeyAhead(entity, params.hidden[i]);
            if (ahead >= 0)
            {
                m_pending.push_back({ entity->GetId(), params.hidden[i], gEnv->pTimer->GetCurrTime() + ahead + 0.5f });
                CryLogAlways("[CrysisCoop] VISIBILITY deferred entity=%s hidden=%d sceneAhead=%.2f",
                    entity->GetName(), params.hidden[i] ? 1 : 0, ahead);
                continue;
            }
            Apply(entity, params.hidden[i]);
            CryLogAlways("[CrysisCoop] VISIBILITY applied entity=%s hidden=%d", entity->GetName(), params.hidden[i] ? 1 : 0);
        }
        return;
    }
    m_pending.clear();
    for (size_t i = 0; i < params.guids.size(); ++i)
    {
        if (params.hidden[i]) m_snapshot.push_back(params.guids[i]);
        IEntity* entity = gEnv->pEntitySystem->GetEntity(gEnv->pEntitySystem->FindEntityByGuid(params.guids[i]));
        if (Tracked(entity)) ApplyDestruction(entity, params.destroyed[i], true);
    }
    if (params.kind != Params::eSnapshotEnd) return;
    const std::set<EntityGUID> hidden(m_snapshot.begin(), m_snapshot.end());
    m_snapshot.clear();
    m_clientHidden.clear();
    int hiddenNow = 0, shownNow = 0;
    // Record the whole snapshot before applying parents, regardless of entity order.
    IEntityItPtr entities = gEnv->pEntitySystem->GetEntityIterator();
    while (!entities->IsEnd())
        if (IEntity* entity = entities->Next())
            if (Tracked(entity)) m_clientHidden[entity->GetGuid()] = hidden.count(entity->GetGuid()) != 0;
    entities = gEnv->pEntitySystem->GetEntityIterator();
    while (!entities->IsEnd())
    {
        IEntity* entity = entities->Next();
        if (!Tracked(entity)) continue;
        const bool hide = hidden.count(entity->GetGuid()) != 0;
        if (entity->IsHidden() == hide) continue;
        Apply(entity, hide);
        ++(hide ? hiddenNow : shownNow);
    }
    CryLogAlways("[CrysisCoop] VISIBILITY snapshot applied hidden=%u newlyHidden=%d newlyShown=%d",
        unsigned(hidden.size()), hiddenNow, shownNow);
}

void CCoopVisibility::Apply(IEntity* entity, bool hidden)
{
    m_clientHidden[entity->GetGuid()] = hidden;
    entity->Hide(hidden);
    RestoreChildren(entity);
}

void CCoopVisibility::RestoreChildren(IEntity* parent)
{
    for (int i = 0; i < parent->GetChildCount(); ++i)
        if (IEntity* child = parent->GetChild(i))
        {
            const auto known = m_clientHidden.find(child->GetGuid());
            if (known != m_clientHidden.end() && child->IsHidden() != known->second)
                child->Hide(known->second);
            RestoreChildren(child);
        }
}

float CCoopVisibility::SceneKeyAhead(IEntity* entity, bool hide)
{
    if (!gEnv->pMovieSystem) return -1;
    float ahead = -1;
    ISequenceIt* sequences = gEnv->pMovieSystem->GetSequences(true, false);
    for (IAnimSequence* sequence = sequences ? sequences->first() : nullptr; sequence; sequence = sequences->next())
    {
        const float now = gEnv->pMovieSystem->GetPlayingTime(sequence);
        for (int i = 0; i < sequence->GetNodeCount(); ++i)
        {
            IAnimNode* node = sequence->GetNode(i);
            IAnimBlock* block = node && node->GetEntity() == entity ? node->GetAnimBlock() : nullptr;
            IAnimTrack* track = block ? block->GetTrack(APARAM_EVENT) : nullptr;
            for (int k = 0; track && k < track->GetNumKeys(); ++k)
            {
                IEventKey key;
                track->GetKey(k, &key);
                // Only a change a few seconds off: a later key is another moment of the scene.
                if (stricmp(key.event, hide ? "Hide" : "UnHide") == 0 && key.time >= now && key.time - now < 3.0f &&
                    (ahead < 0 || key.time - now < ahead))
                    ahead = key.time - now;
            }
        }
    }
    if (sequences) sequences->Release();
    return ahead;
}

void CCoopVisibility::UpdateClient()
{
    const float now = gEnv->pTimer->GetCurrTime();
    for (auto it = m_pending.begin(); it != m_pending.end(); )
    {
        IEntity* entity = gEnv->pEntitySystem->GetEntity(it->id);
        // The scene made the change itself.
        if (!entity) { it = m_pending.erase(it); continue; }
        if (entity->IsHidden() == it->hidden)
        {
            m_clientHidden[entity->GetGuid()] = it->hidden;
            it = m_pending.erase(it);
            continue;
        }
        if (now < it->due) { ++it; continue; }
        Apply(entity, it->hidden);
        CryLogAlways("[CrysisCoop] VISIBILITY applied entity=%s hidden=%d late=1", entity->GetName(), it->hidden ? 1 : 0);
        it = m_pending.erase(it);
    }
}

void CCoopSceneEvents::Add(XmlNodeRef sequence, float start, bool triggers, bool report)
{
    float first = 0;
    sequence->getAttr("StartTime", first);
    XmlNodeRef nodes = sequence->findChild("Nodes");
    for (int i = 0; nodes && i < nodes->getChildCount(); ++i)
    {
        XmlNodeRef node = nodes->getChild(i);
        const EntityGUID guid = _strtoui64(node->getAttr("EntityGUID"), nullptr, 16);
        IEntity* entity = guid ? gEnv->pEntitySystem->GetEntity(gEnv->pEntitySystem->FindEntityByGuid(guid)) : nullptr;
        if (!entity) continue;
        // A particle effect's events drive the scene's graph as a dummy trigger's do: Awakening's
        // explosion makes the guards flinch, each suit's zap kills its wearer.
        // So do a vehicle's: VehiclePool's Event_Enable shows it and its Enable output drives
        // the graph (Assault's Gauss tank takes its driver, then fires on the tunnel).
        const bool trigger = triggers && (strcmp(entity->GetClass()->GetName(), "AreaTrigger") == 0 ||
            strcmp(entity->GetClass()->GetName(), "ParticleEffect") == 0 || IsVehicle(entity->GetId()));
        // Only a placed prop, which the network does not move (its clients' movies do).
        // TrackView moves an NPC as it moves a prop (Ascension's chasing Scout); a
        // headless server has no movies, so its AI would stay where the scene began
        // and the network would hold every client's copy there too.
        IActor* actor = g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(entity->GetId());
        const bool npc = gEnv->bServer && actor && !actor->IsPlayer();
        // RECKONING's Warrior is such a prop as well: a script-moved entity the network does not
        // carry, whose server copy carries its turrets, cannons and hatch.
        const bool prop = strcmp(entity->GetClass()->GetName(), "BasicEntity") == 0 || npc ||
            (gEnv->bServer && strcmp(entity->GetClass()->GetName(), "Warrior") == 0) ||
            (gEnv->bServer && CoopMode::Ascension() && strcmp(entity->GetClass()->GetName(), "US_vtol") == 0);
        Mover mover = { entity->GetId(), npc };
        for (int j = 0; j < node->getChildCount(); ++j)
        {
            XmlNodeRef track = node->getChild(j);
            int param = -1;
            if (prop && track->isTag("Track") && track->getAttr("ParamId", param) && (param == APARAM_POS || param == APARAM_ROT))
                for (int k = 0; k < track->getChildCount(); ++k)
                {
                    // TrackView stores a position as x,y,z and a rotation as w,x,y,z, in the parent's space.
                    float time = 0, v[4] = {};
                    const int count = sscanf(track->getChild(k)->getAttr("value"), "%f,%f,%f,%f", &v[0], &v[1], &v[2], &v[3]);
                    if (!track->getChild(k)->getAttr("time", time)) continue;
                    time = start + time - first;
                    if (param == APARAM_POS && count >= 3) mover.positions.push_back({ time, Vec3(v[0], v[1], v[2]) });
                    else if (param == APARAM_ROT && count == 4) mover.rotations.push_back({ time, Quat(v[0], v[1], v[2], v[3]).GetNormalized() });
                }
            if (!track->isTag("Track") || !track->getAttr("ParamId", param) || param != APARAM_EVENT) continue;
            for (int k = 0; k < track->getChildCount(); ++k)
            {
                float time = 0;
                string name = track->getChild(k)->getAttr("event");
                // An actor's events, which the level generator keeps from the clients (Coop:Disable).
                const bool actor = strncmp(name.c_str(), "Coop:", 5) == 0;
                if (actor) name = name.substr(5);
                if ((trigger || actor || name == "Hide" || name == "UnHide") && track->getChild(k)->getAttr("time", time))
                    m_events.push_back({ start + time - first, entity->GetId(), name, actor });
            }
        }
        if (!mover.positions.empty() || !mover.rotations.empty())
        {
            if (report) CryLogAlways("[CrysisCoop] SCENE mover entity=%s positions=%u rotations=%u", entity->GetName(),
                unsigned(mover.positions.size()), unsigned(mover.rotations.size()));
            m_movers.push_back(std::move(mover));
        }
    }
    std::stable_sort(m_events.begin(), m_events.end(), [](const Event& a, const Event& b) { return a.time < b.time; });
    Move(start);
}

namespace
{
// A track's value at `now`: its first key before it starts and its last after it ends.
template<class T, class Blend>
T TrackValue(const std::vector<std::pair<float, T>>& keys, float now, Blend blend)
{
    if (now <= keys.front().first) return keys.front().second;
    for (size_t i = 1; i < keys.size(); ++i)
        if (now < keys[i].first)
        {
            const float span = keys[i].first - keys[i - 1].first;
            return blend(keys[i - 1].second, keys[i].second, span > 0 ? (now - keys[i - 1].first) / span : 1.0f);
        }
    return keys.back().second;
}
}

void CCoopSceneEvents::Move(float now)
{
    for (Mover& mover : m_movers)
    {
        IEntity* entity = gEnv->pEntitySystem->GetEntity(mover.entity);
        if (!entity) continue;
        // A dead NPC falls as its ragdoll does.
        IActor* actor = mover.actor ? g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(mover.entity) : nullptr;
        if (mover.actor && (!actor || actor->GetHealth() <= 0)) continue;
        bool moved = false;
        if (!mover.positions.empty())
        {
            const Vec3 position = TrackValue(mover.positions, now, [](const Vec3& a, const Vec3& b, float t) { return a + (b - a) * t; });
            if (!mover.actor || !mover.positioned || !position.IsEquivalent(mover.position, 0.0005f))
            {
                mover.position = position;
                mover.positioned = true;
                if (!position.IsEquivalent(entity->GetPos(), 0.0005f)) { entity->SetPos(position); moved = true; }
            }
        }
        if (!mover.rotations.empty())
        {
            const Quat rotation = TrackValue(mover.rotations, now, [](const Quat& a, const Quat& b, float t) { Quat q; q.SetSlerp(a, b, t); return q; });
            if (!mover.actor || !mover.rotated || fabs_tpl(rotation | mover.rotation) < 0.999999f)
            {
                mover.rotation = rotation;
                mover.rotated = true;
                if (fabs_tpl(rotation | entity->GetRotation()) < 0.999999f) { entity->SetRotation(rotation); moved = true; }
            }
        }
        // Ascension's allied VTOLs follow TrackView, including on the server
        // where marines board them. Gravity must not accumulate between keys.
        // An NPC's physics must not carry speed from one key to the next either;
        // between keys its AI moves it again.
        const bool vtol = CoopMode::Ascension() && strcmp(entity->GetClass()->GetName(), "US_vtol") == 0;
        if ((vtol || (mover.actor && moved)) && entity->GetPhysics())
        {
            pe_action_set_velocity velocity;
            velocity.v = velocity.w = Vec3(ZERO);
            entity->GetPhysics()->Action(&velocity);
        }
    }
}

std::set<EntityId> CCoopSceneEvents::s_undrawn;

void CCoopSceneEvents::UpdateUndrawn()
{
    for (auto it = s_undrawn.begin(); it != s_undrawn.end(); )
    {
        IEntity* entity = gEnv->pEntitySystem->GetEntity(*it);
        IAIObject* ai = entity ? entity->GetAI() : nullptr;
        if (entity && (!ai || !ai->IsEnabled())) { ++it; continue; }
        if (entity)
        {
            string guid;
            guid.Format("%llx", entity->GetGuid());
            if (auto* rules = static_cast<CCoopRules*>(g_pGame->GetGameRules()))
                rules->SendFlowEvent(CCoopRules::eFlow_EntityEvent, guid, "CoopDraw");
            CryLogAlways("[CrysisCoop] SCENE actor enabled entity=%s draw=1", entity->GetName());
        }
        it = s_undrawn.erase(it);
    }
}

void CCoopSceneEvents::Update(float now)
{
    Move(now);
    // An event may start a graph that adds or clears scene events; take each one out first.
    while (!m_events.empty() && m_events.front().time <= now)
    {
        const Event due = m_events.front();
        m_events.erase(m_events.begin());
        Fire(due);
    }
}

void CCoopSceneEvents::Finish()
{
    // The props rest where the scene's last frame leaves them.
    Move(FLT_MAX);
    m_movers.clear();
    const std::vector<Event> rest = std::move(m_events);
    m_events.clear();
    for (const Event& event : rest)
        if (event.actor || event.name == "Hide" || event.name == "UnHide" || IsVehicle(event.entity)) Fire(event);
}

bool CCoopSceneEvents::IsVehicle(EntityId entity)
{
    IVehicleSystem* vehicles = g_pGame->GetIGameFramework()->GetIVehicleSystem();
    return vehicles && vehicles->GetVehicle(entity);
}

void CCoopSceneEvents::Fire(const Event& due)
{
    IEntity* entity = gEnv->pEntitySystem->GetEntity(due.entity);
    if (!entity) return;
    if (due.name == "Hide" || due.name == "UnHide")
    {
        const bool hide = due.name == "Hide";
        if (entity->IsHidden() == hide) return;
        entity->Hide(hide);
        if (IEntityPhysicalProxy* physics = static_cast<IEntityPhysicalProxy*>(entity->GetProxy(ENTITY_PROXY_PHYSICS)))
            physics->EnablePhysics(!hide);
        CryLogAlways("[CrysisCoop] SCENE event entity=%s event=%s", entity->GetName(), due.name.c_str());
        return;
    }
    // BasicAIEvent hides the actor with its physics; at run time that breaks a networked
    // actor on the clients. Its AI rests here and the clients only stop drawing it.
    if (due.actor && (due.name == "Disable" || due.name == "Enable") &&
        g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(entity->GetId()))
    {
        const bool enable = due.name == "Enable";
        const bool hidden = entity->IsHidden();
        // An actor the level placed hidden (HiddenInGame) is revealed by this event, as in
        // the source: the native handler unhides it on the server and the clients follow.
        if (enable && hidden && entity->GetScriptTable() &&
            entity->GetScriptTable()->GetValueType("Event_Enable") == svtFunction)
            Script::CallMethod(entity->GetScriptTable(), "Event_Enable");
        else if (IAIObject* ai = entity->GetAI()) ai->Event(enable ? AIEVENT_ENABLE : AIEVENT_DISABLE, nullptr);
        // An actor already hidden stays so, as under the source's Event_Disable; whatever
        // enables it later (this scene or a graph's Enable) unhides it on the server and
        // the clients follow. A client-side no-draw would outlive that.
        string guid;
        guid.Format("%llx", entity->GetGuid());
        CCoopRules* rules = static_cast<CCoopRules*>(g_pGame->GetGameRules());
        if (rules && (enable || !hidden))
            rules->SendFlowEvent(CCoopRules::eFlow_EntityEvent, guid, enable ? "CoopDraw" : "CoopNoDraw");
        if (enable) s_undrawn.erase(entity->GetId());
        else if (!hidden) s_undrawn.insert(entity->GetId());
        CryLogAlways("[CrysisCoop] SCENE event entity=%s event=%s", entity->GetName(), due.name.c_str());
        return;
    }
    const string method = "Event_" + due.name;
    if (!entity->GetScriptTable() || entity->GetScriptTable()->GetValueType(method.c_str()) != svtFunction) return;
    CryLogAlways("[CrysisCoop] SCENE event entity=%s event=%s", entity->GetName(), due.name.c_str());
    Script::CallMethod(entity->GetScriptTable(), method.c_str());
}
