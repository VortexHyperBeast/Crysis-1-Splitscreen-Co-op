#include "StdAfx.h"
#include "SplitTest.h"
#include "Actor.h"
#include "CoopCombat.h"
#include "CoopRules.h"
#include "Game.h"
#include "NanoSuit.h"
#include "Player.h"

#include <ICmdLine.h>
#include <IEntityProxy.h>
#include <IFlowSystem.h>
#include <IGameTokens.h>
#include <IVehicleSystem.h>
#include <cstdlib>
#include <map>
#include <set>
#include <vector>

// See SplitTest.h.
namespace
{
const int ObjectiveActive = 3;   // CHUDMissionObjective::ACTIVATED

struct SGraph
{
    IEntity* owner;
    IFlowGraph* graph;
};
typedef IFlowEdgeIterator::Edge SEdge;

bool g_finish = false;
float g_finishNext = 0, g_finishIdle = -1;
std::map<EntityId, int> g_fired;      // objectives finish has completed, and how often it tried
EntityId g_shooter = 0, g_shootAt = 0;
float g_shootEnds = 0, g_shootNext = 0;
EntityId g_rider = 0, g_ride = 0;
float g_rideAt = 0;
EntityId g_protect = 0;
int g_protectStep = 0;
float g_protectAt = 0;

CCoopRules* Rules() { return static_cast<CCoopRules*>(g_pGame->GetGameRules()); }
CActor* ActorOf(EntityId id) { return static_cast<CActor*>(g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(id)); }

// "2" is Player2, by name; before the names have arrived, the second player to join.
CActor* PlayerArg(const char* text)
{
    const int number = atoi(text);
    string name;
    name.Format("Player%d", number);
    CActor* byOrder = nullptr;
    int index = 0;
    for (int channel : Rules()->JoinedChannels())
        if (CActor* actor = static_cast<CActor*>(Rules()->GetActorByChannelId(channel)))
        {
            if (name == actor->GetEntity()->GetName()) return actor;
            if (++index == number) byOrder = actor;
        }
    if (!byOrder) CryLogAlways("[SplitTest] no player %s", text);
    return byOrder;
}

std::vector<SGraph> Graphs()
{
    std::vector<SGraph> graphs;
    IEntityItPtr entities = gEnv->pEntitySystem->GetEntityIterator();
    while (IEntity* entity = entities->Next())
        if (auto* proxy = static_cast<IEntityFlowGraphProxy*>(entity->GetProxy(ENTITY_PROXY_FLOWGRAPH)))
            if (IFlowGraph* graph = proxy->GetFlowGraph()) graphs.push_back({ entity, graph });
    return graphs;
}

std::vector<TFlowNodeId> NodesOf(IFlowGraph* graph)
{
    std::vector<TFlowNodeId> nodes;
    IFlowNodeIteratorPtr it = graph->CreateNodeIterator();
    TFlowNodeId id;
    while (it && it->Next(id)) nodes.push_back(id);
    return nodes;
}

std::vector<SEdge> EdgesInto(IFlowGraph* graph, TFlowNodeId node, int port = -1)
{
    std::vector<SEdge> edges;
    IFlowEdgeIteratorPtr it = graph->CreateEdgeIterator();
    SEdge edge;
    while (it && it->Next(edge))
        if (edge.toNodeId == node && (port < 0 || int(edge.toPortId) == port)) edges.push_back(edge);
    return edges;
}

string InputName(IFlowGraph* graph, TFlowNodeId node, int port)
{
    SFlowNodeConfig config;
    graph->GetNodeConfiguration(node, config);
    for (int i = 0; config.pInputPorts && config.pInputPorts[i].name; ++i)
        if (i == port) return config.pInputPorts[i].name;
    return "?";
}

int InputIndex(IFlowGraph* graph, TFlowNodeId node, const char* name)
{
    SFlowNodeConfig config;
    graph->GetNodeConfiguration(node, config);
    for (int i = 0; config.pInputPorts && config.pInputPorts[i].name; ++i)
        if (!stricmp(config.pInputPorts[i].name, name)) return i;
    return -1;
}

string OutputName(IFlowGraph* graph, TFlowNodeId node, int port)
{
    SFlowNodeConfig config;
    graph->GetNodeConfiguration(node, config);
    for (int i = 0; config.pOutputPorts && config.pOutputPorts[i].name; ++i)
        if (i == port) return config.pOutputPorts[i].name;
    return "?";
}

int OutputIndex(IFlowGraph* graph, TFlowNodeId node, const char* name)
{
    SFlowNodeConfig config;
    graph->GetNodeConfiguration(node, config);
    for (int i = 0; config.pOutputPorts && config.pOutputPorts[i].name; ++i)
        if (!stricmp(config.pOutputPorts[i].name, name)) return i;
    return -1;
}

string InputText(IFlowGraph* graph, TFlowNodeId node, int port)
{
    string text;
    if (const TFlowInputData* data = graph->GetInputValue(node, TFlowPortId(port))) data->GetValueWithConversion(text);
    return text;
}

// The node's class, its entity with position, and the token it looks at with the token's value.
string Describe(IFlowGraph* graph, TFlowNodeId node)
{
    const char* type = graph->GetNodeTypeName(node);
    string text;
    text.Format("node=%s class=%s", graph->GetNodeName(node), type ? type : "?");
    if (IEntity* entity = gEnv->pEntitySystem->GetEntity(graph->GetEntityId(node)))
    {
        const Vec3 at = entity->GetWorldPos();
        string more;
        more.Format(" entity=%s pos=%.1f,%.1f,%.1f hidden=%d", entity->GetName(), at.x, at.y, at.z, entity->IsHidden() ? 1 : 0);
        text += more;
        bool enabled = false;
        IScriptTable* script = entity->GetScriptTable();
        if (script && script->GetValueType("enabled") == svtBool && script->GetValue("enabled", enabled)) text += enabled ? " enabled=1" : " enabled=0";
    }
    IGameTokenSystem* tokens = g_pGame->GetIGameFramework()->GetIGameTokenSystem();
    SFlowNodeConfig config;
    graph->GetNodeConfiguration(node, config);
    for (int i = 0; config.pInputPorts && config.pInputPorts[i].name; ++i)
    {
        const string value = InputText(graph, node, i);
        if (value.empty() || value.length() > 80) continue;
        if (IGameToken* token = tokens ? tokens->FindToken(value.c_str()) : nullptr)
            text += string(" token=") + value + " is '" + token->GetValueAsString() + "'";
    }
    return text;
}

// The output that leads into this input in the level: everything else it leads to follows as well.
bool FireInto(IFlowGraph* graph, TFlowNodeId node, int port, int which)
{
    const std::vector<SEdge> edges = EdgesInto(graph, node, port);
    if (edges.empty()) return false;
    const SEdge& edge = edges[which % edges.size()];
    CryLogAlways("[SplitTest] fire %s output=%s (%d of %u) -> node=%s", Describe(graph, edge.fromNodeId).c_str(),
        OutputName(graph, edge.fromNodeId, edge.fromPortId).c_str(), int(which % edges.size()) + 1, unsigned(edges.size()), graph->GetNodeName(node));
    graph->ActivatePort(SFlowAddress(edge.fromNodeId, edge.fromPortId, true), true);
    return true;
}

// The objective's id is a string somewhere in the entity's Properties: the one the objective system knows.
string ActiveObjective(IScriptTable* table, int depth = 0)
{
    string found;
    if (!table || depth > 3) return found;
    IScriptTable::Iterator it = table->BeginIteration();
    while (found.empty() && table->MoveNext(it))
    {
        if (it.value.type == ANY_TSTRING && it.value.str && *it.value.str)
        {
            if (Rules()->Objectives().GetStatus(it.value.str) == ObjectiveActive) found = it.value.str;
        }
        else if (it.value.type == ANY_TTABLE) found = ActiveObjective(it.value.table, depth + 1);
    }
    table->EndIteration(it);
    return found;
}

struct SObjective
{
    IEntity* entity;
    string id;
};
std::vector<SObjective> ActiveObjectives()
{
    std::vector<SObjective> active;
    IEntityItPtr entities = gEnv->pEntitySystem->GetEntityIterator();
    while (IEntity* entity = entities->Next())
    {
        if (stricmp(entity->GetClass()->GetName(), "MissionObjective") || !entity->GetScriptTable()) continue;
        SmartScriptTable properties;
        if (!entity->GetScriptTable()->GetValue("Properties", properties)) continue;
        const string id = ActiveObjective(properties);
        if (!id.empty()) active.push_back({ entity, id });
    }
    return active;
}

void Objectives()
{
    const std::vector<SObjective> active = ActiveObjectives();
    for (const SObjective& objective : active)
        CryLogAlways("[SplitTest] objective id=%s entity=%s active", objective.id.c_str(), objective.entity->GetName());
    CryLogAlways("[SplitTest] objectives active=%u", unsigned(active.size()));
}

void TraceEnd()
{
    int ends = 0;
    for (const SGraph& entry : Graphs())
        for (TFlowNodeId end : NodesOf(entry.graph))
        {
            const char* type = entry.graph->GetNodeTypeName(end);
            if (!type || stricmp(type, "Coop:EndLevel")) continue;
            ++ends;
            CryLogAlways("[SplitTest] end graph=%s node=%s next=%s", entry.owner->GetName(), entry.graph->GetNodeName(end), InputText(entry.graph, end, 1).c_str());
            // Backwards, nearest first.
            std::vector<std::pair<TFlowNodeId, int>> open(1, std::make_pair(end, 0));
            std::set<TFlowNodeId> seen;
            seen.insert(end);
            for (size_t i = 0; i < open.size() && i < 60; ++i)
                for (const SEdge& edge : EdgesInto(entry.graph, open[i].first))
                {
                    CryLogAlways("[SplitTest] end step=%d %s output=%s -> node=%s input=%s", open[i].second + 1, Describe(entry.graph, edge.fromNodeId).c_str(),
                        OutputName(entry.graph, edge.fromNodeId, edge.fromPortId).c_str(), entry.graph->GetNodeName(edge.toNodeId),
                        InputName(entry.graph, edge.toNodeId, edge.toPortId).c_str());
                    if (open[i].second < 8 && seen.insert(edge.fromNodeId).second) open.push_back(std::make_pair(edge.fromNodeId, open[i].second + 1));
                }
        }
    CryLogAlways("[SplitTest] end found=%d", ends);
}

void UpdateFinish(float now)
{
    if (!g_finish || now < g_finishNext) return;
    g_finishNext = now + 4;
    if (Rules()->SceneHolding()) { g_finishIdle = -1; return; }
    for (const SObjective& objective : ActiveObjectives())
    {
        int& tries = g_fired[objective.entity->GetId()];
        if (tries >= 3) continue;
        bool fired = false;
        for (const SGraph& entry : Graphs())
        {
            for (TFlowNodeId node : NodesOf(entry.graph))
            {
                if (entry.graph->GetEntityId(node) != objective.entity->GetId()) continue;
                const int port = InputIndex(entry.graph, node, "Completed");
                if (port >= 0 && FireInto(entry.graph, node, port, tries)) { fired = true; break; }
            }
            if (fired) break;
        }
        ++tries;
        CryLogAlways("[SplitTest] finish objective id=%s entity=%s try=%d fired=%d", objective.id.c_str(), objective.entity->GetName(), tries, fired ? 1 : 0);
        if (!fired) continue;
        g_finishIdle = -1;
        return;   // one at a time: the next may depend on it
    }
    if (g_finishIdle < 0) g_finishIdle = now;
    if (now - g_finishIdle < 40) return;
    g_finish = false;
    CryLogAlways("[SplitTest] finish done: nothing left to complete");
    Objectives();
    TraceEnd();
}

void Fire(const char* entityName, const char* nodeName, const char* portName)
{
    for (const SGraph& entry : Graphs())
    {
        if (stricmp(entry.owner->GetName(), entityName)) continue;
        for (TFlowNodeId node : NodesOf(entry.graph))
        {
            if (stricmp(entry.graph->GetNodeName(node), nodeName)) continue;
            const int port = OutputIndex(entry.graph, node, portName);
            if (port < 0) { CryLogAlways("[SplitTest] fire: no output %s on %s", portName, Describe(entry.graph, node).c_str()); return; }
            CryLogAlways("[SplitTest] fire %s output=%s", Describe(entry.graph, node).c_str(), portName);
            entry.graph->ActivatePort(SFlowAddress(node, TFlowPortId(port), true), true);
            return;
        }
    }
    CryLogAlways("[SplitTest] fire: no graph %s with node %s", entityName, nodeName);
}

// An empty name lists them.
void Scene(const string& name)
{
    int count = 0;
    for (const SGraph& entry : Graphs())
        for (TFlowNodeId node : NodesOf(entry.graph))
        {
            const char* type = entry.graph->GetNodeTypeName(node);
            if (!type || stricmp(type, "Coop:PlaySequence")) continue;
            const string sequence = InputText(entry.graph, node, 2);
            if (name.empty())
            {
                ++count;
                CryLogAlways("[SplitTest] scene %s graph=%s node=%s", sequence.c_str(), entry.owner->GetName(), entry.graph->GetNodeName(node));
            }
            else if (!stricmp(sequence.c_str(), name.c_str()) && FireInto(entry.graph, node, 0, 0)) return;
        }
    if (name.empty()) CryLogAlways("[SplitTest] scenes=%d", count);
    else CryLogAlways("[SplitTest] scene %s: not found, or nothing in the level starts it", name.c_str());
}

void SendHit(CActor* actor, float damage)
{
    HitInfo hit;
    hit.targetId = actor->GetEntityId();
    hit.damage = damage;
    hit.type = Rules()->GetHitTypeId("bullet");
    hit.dir = Vec3(0, 0, -1);
    hit.pos = actor->GetEntity()->GetWorldPos();
    Rules()->ServerHit(hit);
}

void Hit(CActor* actor)
{
    SendHit(actor, 10000);
    CryLogAlways("[SplitTest] lethal hit on %s: health=%d down=%d", actor->GetEntity()->GetName(), actor->GetHealth(),
        CCoopRevive::Downed(actor->GetEntityId()) ? 1 : 0);
}

float Energy(CActor* actor)
{
    CNanoSuit* suit = actor->IsPlayer() ? static_cast<CPlayer*>(actor)->GetNanoSuit() : nullptr;
    return suit ? suit->GetSuitEnergy() : -1.0f;
}

// Armor would soak the hit up and hide whether the protection did.
int PlainHit(CActor* actor, float damage)
{
    if (CNanoSuit* suit = actor->IsPlayer() ? static_cast<CPlayer*>(actor)->GetNanoSuit() : nullptr) suit->SetSuitEnergy(0);
    const string protection = CCoopRevive::Protection(actor->GetEntityId());
    const int before = actor->GetHealth();
    SendHit(actor, damage);
    CryLogAlways("[SplitTest] plain hit on %s: damage=%.0f protection=%s health=%d->%d", actor->GetEntity()->GetName(), damage,
        protection.c_str(), before, actor->GetHealth());
    return before - actor->GetHealth();
}

void UpdateProtect(float now)
{
    if (!g_protect || now < g_protectAt) return;
    CActor* actor = ActorOf(g_protect);
    if (!actor || (g_protectStep == 0 && !CCoopRevive::Downed(g_protect)))
    {
        CryLogAlways("[SplitTest] protect: the player did not go down (last one standing, in water, in a vehicle or in a scene?)");
        g_protect = 0;
        return;
    }
    switch (g_protectStep++)
    {
    case 0:
        CCoopRevive::GetUp(g_protect);
        g_protectAt = now + 0.5f;
        break;
    case 1:
        CryLogAlways("[SplitTest] protect 0.5 s after getting up: %s", PlainHit(actor, 15) == 0 ? "PASS no damage" : "FAIL took damage");
        g_protectAt = now + 3.5f;
        break;
    default:
        CryLogAlways("[SplitTest] protect 4 s after getting up: %s", PlainHit(actor, 15) > 0 ? "PASS takes damage again" : "FAIL no damage");
        g_protect = 0;
    }
}

void Status()
{
    const Vec3 respawn = Rules()->RespawnPoint();
    CryLogAlways("[SplitTest] respawn point=%.1f,%.1f,%.1f scene=%d", respawn.x, respawn.y, respawn.z, Rules()->SceneHolding() ? 1 : 0);
    for (int channel : Rules()->JoinedChannels())
        if (CActor* actor = static_cast<CActor*>(Rules()->GetActorByChannelId(channel)))
        {
            const Vec3 at = actor->GetEntity()->GetWorldPos();
            IVehicle* vehicle = actor->GetLinkedVehicle();
            CryLogAlways("[SplitTest] player %s channel=%d health=%d energy=%.0f protection=%s pos=%.1f,%.1f,%.1f fromRespawn=%.0f vehicle=%s",
                actor->GetEntity()->GetName(), channel, actor->GetHealth(), Energy(actor), CCoopRevive::Protection(actor->GetEntityId()),
                at.x, at.y, at.z, at.GetDistance(respawn), vehicle ? vehicle->GetEntity()->GetName() : "none");
        }
}

// On the ground 6 to 12 m from the player, in front of them if possible, where they can see each other.
bool PlaceBefore(CActor* target, IEntity* enemy)
{
    const Vec3 eye = target->GetEntity()->GetWorldPos() + Vec3(0, 0, 1.6f);
    const float yaw = Ang3(target->GetEntity()->GetWorldRotation()).z;
    const float Turns[] = { 0, 0.4f, -0.4f, 0.9f, -0.9f, 1.6f, -1.6f, 2.4f, -2.4f, 3.1f };
    const int clear = rwi_stop_at_pierceable | rwi_colltype_any;
    for (float distance : { 9.0f, 12.0f, 6.0f })
        for (float turn : Turns)
        {
            const Vec3 at = eye + Matrix33::CreateRotationZ(yaw + turn).GetColumn1() * distance;
            ray_hit hit;
            if (gEnv->pPhysicalWorld->RayWorldIntersection(eye, at - eye, ent_static | ent_terrain | ent_rigid, clear, &hit, 1)) continue;
            if (!gEnv->pPhysicalWorld->RayWorldIntersection(at, Vec3(0, 0, -5), ent_static | ent_terrain, clear, &hit, 1)) continue;
            enemy->SetPos(hit.pt + Vec3(0, 0, 0.1f));
            enemy->SetRotation(Quat::CreateRotationZ(yaw + turn + gf_PI));
            return true;
        }
    return false;
}

void Shoot(CActor* target, float seconds, const char* name)
{
    IActor* best = nullptr;
    float nearest = 1e9f;
    IActorIteratorPtr actors = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
    while (IActor* actor = actors->Next())
    {
        IEntity* entity = actor->GetEntity();
        if (actor->IsPlayer() || actor->GetHealth() <= 0 || entity->IsHidden() || !entity->GetAI() || actor->GetLinkedVehicle() ||
            CoopCombat::IsFriendlyNpc(entity, target)) continue;
        if (name && *name) { if (stricmp(entity->GetName(), name)) continue; }
        else
        {
            IItem* item = actor->GetCurrentItem();
            if (!item || !item->GetIWeapon()) continue;
        }
        const float distance = entity->GetWorldPos().GetDistance(target->GetEntity()->GetWorldPos());
        if (distance < nearest) { nearest = distance; best = actor; }
    }
    if (!best) { CryLogAlways("[SplitTest] shoot: no living armed enemy in the level right now"); return; }
    g_shooter = best->GetEntityId();
    g_shootAt = target->GetEntityId();
    const float now = gEnv->pTimer->GetCurrTime();
    g_shootEnds = now + seconds;
    g_shootNext = now;
    CryLogAlways("[SplitTest] shoot %s with %s (was %.0f m away) for %.0f s", target->GetEntity()->GetName(), best->GetEntity()->GetName(), nearest, seconds);
}

void UpdateShoot(float now)
{
    if (!g_shooter || now < g_shootNext) return;
    g_shootNext = now + 4;
    CActor* enemy = ActorOf(g_shooter);
    CActor* target = ActorOf(g_shootAt);
    if (!enemy || enemy->GetHealth() <= 0 || !target || now > g_shootEnds)
    {
        CryLogAlways("[SplitTest] shoot ended (%s)", now > g_shootEnds ? "time" : "someone is gone");
        g_shooter = 0;
        return;
    }
    // It may take cover or lose sight: bring it back when it has gone away.
    if (enemy->GetEntity()->GetWorldPos().GetDistance(target->GetEntity()->GetWorldPos()) > 15 && !PlaceBefore(target, enemy->GetEntity()))
        CryLogAlways("[SplitTest] shoot: no clear ground in front of %s", target->GetEntity()->GetName());
}

void Ride(CActor* player)
{
    const Vec3 respawn = Rules()->RespawnPoint();
    IVehicle* best = nullptr;
    float nearest = 1e9f;
    IVehicleIteratorPtr vehicles = g_pGame->GetIGameFramework()->GetIVehicleSystem()->CreateVehicleIterator();
    while (IVehicle* vehicle = vehicles->Next())
    {
        IVehicleMovement* movement = vehicle->GetMovement();
        if (!movement || vehicle->IsDestroyed() || vehicle->GetEntity()->IsHidden()) continue;
        if (movement->GetMovementType() != IVehicleMovement::eVMT_Land && movement->GetMovementType() != IVehicleMovement::eVMT_Amphibious) continue;
        bool empty = true;
        for (TVehicleSeatId id = 1; id <= TVehicleSeatId(vehicle->GetSeatCount()); ++id)
            if (IVehicleSeat* seat = vehicle->GetSeatById(id)) empty = empty && !seat->GetPassenger() && !(id == 1 && seat->IsLocked());
        const float distance = vehicle->GetEntity()->GetWorldPos().GetDistance(respawn);
        if (!empty || distance < 60 || distance >= nearest) continue;
        nearest = distance;
        best = vehicle;
    }
    if (!best) { CryLogAlways("[SplitTest] ride: no empty ground vehicle more than 60 m from the respawn point in this level"); return; }
    const Matrix34 tm = best->GetEntity()->GetWorldTM();
    Rules()->MovePlayer(player, tm.GetTranslation() + tm.GetColumn0() * 4.0f + Vec3(0, 0, 1), Ang3(Quat(tm)));
    g_rider = player->GetEntityId();
    g_ride = best->GetEntityId();
    g_rideAt = gEnv->pTimer->GetCurrTime() + 2;
    CryLogAlways("[SplitTest] ride %s goes to %s, %.0f m from the respawn point", player->GetEntity()->GetName(), best->GetEntity()->GetName(), nearest);
}

void UpdateRide(float now)
{
    if (!g_rider || now < g_rideAt) return;
    IVehicle* vehicle = g_pGame->GetIGameFramework()->GetIVehicleSystem()->GetVehicle(g_ride);
    const bool in = vehicle && Rules()->TransferPlayerSeat(g_rider, vehicle, 1);
    CryLogAlways("[SplitTest] ride seated=%d", in ? 1 : 0);
    g_rider = 0;
}

// Every hit on a player with what it did: a hit that the suit's energy soaked up looks like
// protection from outside.
const char HitScript[] = R"lua(
local rules = g_gameRules;
if rules and rules.coopDamageInstalled and rules.SplitTestProtection and not rules.splitTestHits then
    rules.splitTestHits = true;
    local damage = rules.ProcessActorDamage;
    rules.ProcessActorDamage = function(self, hit)
        local target = hit.target;
        if not (target and target.actor and target.actor:IsPlayer()) then return damage(self, hit); end;
        local state = self:SplitTestProtection(target.id);
        local health = target.actor:GetHealth();
        local result = damage(self, hit);
        System.LogAlways(string.format("[SplitTest] hit player=%s shooter=%s type=%s damage=%.1f protection=%s health=%s->%s now=%s",
            target:GetName(), (hit.shooter and hit.shooter:GetName()) or "none", tostring(hit.type), hit.damage or 0, state,
            tostring(health), tostring(target.actor:GetHealth()), self:SplitTestProtection(target.id)));
        return result;
    end;
end;
)lua";

int ScriptProtection(IFunctionHandler* handler)
{
    ScriptHandle target;
    if (!handler->GetParam(1, target)) return handler->EndFunction("?");
    CActor* actor = ActorOf(EntityId(target.n));
    static char text[96];
    CNanoSuit* suit = actor && actor->IsPlayer() ? static_cast<CPlayer*>(actor)->GetNanoSuit() : nullptr;
    sprintf_s(text, "%s/%s/energy_%.0f", CCoopRevive::Protection(EntityId(target.n)), suit && suit->IsInvulnerable() ? "invulnerable" : "vulnerable",
        suit ? suit->GetSuitEnergy() : -1.0f);
    return handler->EndFunction(text);
}

void Command(IConsoleCmdArgs* args)
{
    if (!gEnv->bServer || !Rules()) return;
    const char* verb = args->GetArgCount() > 1 ? args->GetArg(1) : "";
    auto arg = [args](int index) { return args->GetArgCount() > index ? args->GetArg(index) : ""; };
    if (!stricmp(verb, "status")) Status();
    else if (!stricmp(verb, "objectives")) Objectives();
    else if (!stricmp(verb, "finish"))
    {
        g_fired.clear();
        g_finish = true;
        g_finishNext = 0;
        g_finishIdle = -1;
        CryLogAlways("[SplitTest] finish started");
    }
    else if (!stricmp(verb, "stop")) { g_finish = false; g_shooter = 0; CryLogAlways("[SplitTest] stopped"); }
    else if (!stricmp(verb, "end")) TraceEnd();
    else if (!stricmp(verb, "fire") && args->GetArgCount() > 4) Fire(arg(2), arg(3), arg(4));
    else if (!stricmp(verb, "scenes")) Scene("");
    else if (!stricmp(verb, "scene") && args->GetArgCount() > 2) Scene(arg(2));
    else if (!stricmp(verb, "down") && *arg(2)) { if (CActor* actor = PlayerArg(arg(2))) Hit(actor); }
    else if (!stricmp(verb, "kill") && *arg(2))
    {
        if (CActor* actor = PlayerArg(arg(2)))
        {
            CCoopRevive::ForceDeath force;
            Hit(actor);
        }
    }
    else if (!stricmp(verb, "hit") && atof(arg(3)) > 0) { if (CActor* actor = PlayerArg(arg(2))) PlainHit(actor, float(atof(arg(3)))); }
    else if (!stricmp(verb, "protect") && *arg(2))
    {
        if (CActor* actor = PlayerArg(arg(2)))
        {
            Hit(actor);
            g_protect = actor->GetEntityId();
            g_protectStep = 0;
            g_protectAt = gEnv->pTimer->GetCurrTime() + 2;
        }
    }
    else if (!stricmp(verb, "revive") && *arg(2)) { if (CActor* actor = PlayerArg(arg(2))) CCoopRevive::GetUp(actor->GetEntityId()); }
    else if (!stricmp(verb, "shoot") && *arg(2))
    {
        if (CActor* actor = PlayerArg(arg(2))) Shoot(actor, atof(arg(3)) > 0 ? float(atof(arg(3))) : 30.0f, arg(4));
    }
    else if (!stricmp(verb, "ride") && *arg(2)) { if (CActor* actor = PlayerArg(arg(2))) Ride(actor); }
    else CryLogAlways("[SplitTest] unknown: %s (see SplitTest.h)", args->GetCommandLine());
}
}

bool SplitTest::Enabled()
{
    static const bool enabled = gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "split_test") != nullptr;
    return enabled;
}

void SplitTest::Init()
{
    if (!Enabled() || !gEnv->pSystem->IsDedicated()) return;
    gEnv->pConsole->AddCommand("split_test", &Command, 0, "Split-screen test helpers (SplitTest.h).");
    CryLogAlways("[SplitTest] helpers ready");
}

void SplitTest::Shutdown()
{
    if (Enabled() && gEnv->pSystem->IsDedicated()) gEnv->pConsole->RemoveCommand("split_test");
}

void SplitTest::Update(CCoopRules& rules)
{
    if (!Enabled() || !gEnv->bServer) return;
    // Entities belong to one level's rules: nothing goes on into the next.
    static EntityId s_rules = 0;
    static float s_next = 0;
    const float now = gEnv->pTimer->GetCurrTime();
    if (s_rules != rules.GetEntityId() || now < s_next - 5)
    {
        s_rules = rules.GetEntityId();
        s_next = 0;
        g_finish = false;
        g_shooter = g_rider = g_protect = 0;
        g_fired.clear();
    }
    if (now >= s_next)
    {
        s_next = now + 1;
        IScriptTable* script = rules.GetEntity()->GetScriptTable();
        if (script && script->GetValueType("splitTestHits") == svtNull)
        {
            IScriptTable::SUserFunctionDesc function;
            function.nParamIdOffset = 1;
            function.sFunctionName = "SplitTestProtection";
            function.pFunctor = functor_ret(&ScriptProtection);
            script->AddFunction(function);
            gEnv->pScriptSystem->ExecuteBuffer(HitScript, strlen(HitScript));
        }
    }
    UpdateFinish(now);
    UpdateShoot(now);
    UpdateRide(now);
    UpdateProtect(now);
}
