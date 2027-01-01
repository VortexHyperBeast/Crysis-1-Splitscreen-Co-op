#include "StdAfx.h"
#include "SplitTest.h"
#include "SplitTurret.h"
#include "SplitScreen.h"
#include "SplitCost.h"
#include "SplitLook.h"
#include "Actor.h"
#include "CoopCombat.h"
#include "CoopRules.h"
#include "Game.h"
#include "NanoSuit.h"
#include "OffHand.h"
#include "Player.h"
#include "HUD/HUD.h"
#include "HUD/HUDMissionObjectiveSystem.h"
#include "VehicleMovementBase.h"
#include "Weapon.h"
#include "GameActions.h"
#include "Menus/FlashMenuObject.h"

#define PSAPI_VERSION 2   // in kernel32, no library more
#include <windows.h>
#include <psapi.h>
#include <ICmdLine.h>
#include <ISound.h>
#include <IActionMapManager.h>
#include <IEntityProxy.h>
#include <IFlowSystem.h>
#include <IGameTokens.h>
#include <IInput.h>
#include <IItemSystem.h>
#include <ILevelSystem.h>
#include <IViewSystem.h>
#include <IRenderer.h>
#include <IStatObj.h>
#include <IVehicleSystem.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <vector>

#undef GetCommandLine   // windows.h comes in with the vehicle headers and renames IConsoleCmdArgs's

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
float g_finishNext = 0;
float g_finishSince = -1;             // since when nothing is left to complete
int g_finishStep = 0;                 // of LeaveLevel
int g_finishNudges = 0;
float g_finishLast = 0;                // when the last step out of the level was taken
int g_finishStory = 0;                // of TellStory
std::map<EntityId, int> g_fired;      // objectives finish has completed, and how often it tried
EntityId g_shooter = 0, g_shootAt = 0;
float g_shootEnds = 0, g_shootNext = 0;
int g_enemyHealth = 0;                // of the enemy of shoot, at the last look
string g_fallen;                      // that enemy when dead: every window is asked what it shows
float g_fallenAt = 0;
EntityId g_rider = 0, g_ride = 0;
float g_rideAt = 0;
EntityId g_protect = 0;
EntityId g_watch = 0;                 // weapon, grenade and ladder: the player whose hands go to the log
float g_watchUntil = 0;
string g_watched;
EntityId g_lookPlayer = 0, g_lookItem = 0;
Vec3 g_lookAt = Vec3(ZERO);
float g_lookTime = 0;
EntityId g_enter = 0;                 // the trigger the team is put into, and the areas left to try
std::vector<EntityId> g_enterAreas;
float g_enterAt = 0;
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

// The entity an "entity:" node stands for: the graph's own one when the node names none.
IEntity* EntityOf(const SGraph& entry, TFlowNodeId node)
{
    if (IEntity* entity = gEnv->pEntitySystem->GetEntity(entry.graph->GetEntityId(node))) return entity;
    const char* type = entry.graph->GetNodeTypeName(node);
    return type && !strnicmp(type, "entity:", 7) ? entry.owner : nullptr;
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

bool IsTrigger(IEntity* entity)
{
    return entity && (!stricmp(entity->GetClass()->GetName(), "AreaTrigger") || !stricmp(entity->GetClass()->GetName(), "ProximityTrigger"));
}

IEntityAreaProxy* AreaOf(IEntity* entity) { return static_cast<IEntityAreaProxy*>(entity->GetProxy(ENTITY_PROXY_AREA)); }

// The areas that may report to an AreaTrigger, likeliest first. The engine doesn't tell which
// one does: some have the trigger's name, the others lie around or beside it, among large ones
// for ambient sound. UpdateEnter sees at the trigger whether it was the right one.
std::vector<EntityId> AreasFor(IEntity* trigger)
{
    std::vector<std::pair<float, EntityId>> found;
    const Vec3 from = trigger->GetWorldPos();
    IEntityItPtr entities = gEnv->pEntitySystem->GetEntityIterator();
    while (IEntity* entity = entities->Next())
    {
        IEntityAreaProxy* area = AreaOf(entity);
        if (!area) continue;
        Vec3 onHull;
        const float distance = area->IsPointWithin(from) ? 0 : sqrtf(area->PointNearDistSq(from, onHull));
        float size = 0;
        if (area->GetAreaType() == ENTITY_AREA_TYPE_SHAPE)
            for (int i = 1; i < area->GetPointsCount(); ++i) size = max(size, area->GetPoints()[i].GetDistance(area->GetPoints()[0]));
        if (!stricmp(entity->GetName(), trigger->GetName())) found.push_back(std::make_pair(-1.0f, entity->GetId()));
        else if (distance < 60) found.push_back(std::make_pair(distance + size * 0.3f, entity->GetId()));
    }
    std::sort(found.begin(), found.end());
    std::vector<EntityId> areas;
    for (size_t i = 0; i < found.size() && i < 10; ++i) areas.push_back(found[i].second);
    return areas;
}

// Ground below a point, within reach.
bool GroundBelow(Vec3& at, float reach)
{
    ray_hit hit;
    if (!gEnv->pPhysicalWorld->RayWorldIntersection(at, Vec3(0, 0, -reach), ent_static | ent_terrain, rwi_stop_at_pierceable | rwi_colltype_any, &hit, 1)) return false;
    at = hit.pt + Vec3(0, 0, 0.1f);
    return true;
}

// Somewhere to stand in the area.
bool SpotIn(IEntity* entity, float triggerZ, Vec3& spot)
{
    IEntityAreaProxy* area = AreaOf(entity);
    const Matrix34 tm = entity->GetWorldTM();
    std::vector<Vec3> tries;
    float top = triggerZ + 2;
    if (area->GetAreaType() == ENTITY_AREA_TYPE_SHAPE && area->GetPointsCount() > 2)
    {
        const Vec3* points = area->GetPoints();
        const int count = area->GetPointsCount();
        Vec3 middle(0, 0, 0);
        float base = tm.TransformPoint(points[0]).z;
        for (int i = 0; i < count; ++i)
        {
            middle += points[i] / float(count);
            base = min(base, tm.TransformPoint(points[i]).z);
        }
        if (area->GetHeight() > 0) top = base + area->GetHeight() - 0.1f;
        tries.push_back(tm.TransformPoint(middle));
        // The middle of a bent shape can be outside: inside one of its corners then.
        for (int i = 0; i < count; ++i)
            tries.push_back(tm.TransformPoint((points[i] * 2.0f + points[(i + 1) % count] + points[(i + count - 1) % count]) / 4.0f));
    }
    else if (area->GetAreaType() == ENTITY_AREA_TYPE_BOX)
    {
        Vec3 low, high;
        area->GetBox(low, high);
        tries.push_back(tm.TransformPoint((low + high) * 0.5f));
        top = tm.TransformPoint(high).z - 0.1f;
    }
    else
    {
        tries.push_back(tm.GetTranslation());
        top = tries[0].z;
    }
    for (const Vec3& point : tries)
    {
        if (!area->IsPointWithin(point, true)) continue;
        Vec3 at(point.x, point.y, top);
        const float terrain = gEnv->p3DEngine->GetTerrainElevation(at.x, at.y);
        if (area->GetHeight() <= 0 && at.z < terrain) at.z = terrain + 2;
        if ((GroundBelow(at, 60) && area->IsPointWithin(at)) || (at = point, area->IsPointWithin(at))) { spot = at; return true; }
    }
    return false;
}

// Puts everyone in the area, or at the entity when it is none.
void PlaceTeam(IEntity* trigger, IEntity* area)
{
    Vec3 spot = trigger->GetWorldPos();
    if (area && !SpotIn(area, trigger->GetWorldPos().z, spot)) CryLogAlways("[SplitTest] enter: no spot found in area %s", area->GetName());
    int moved = 0;
    for (int channel : Rules()->JoinedChannels())
        if (CActor* actor = static_cast<CActor*>(Rules()->GetActorByChannelId(channel)))
        {
            if (actor->GetHealth() <= 0) continue;
            if (IVehicle* vehicle = actor->GetLinkedVehicle())
            {
                CryLogAlways("[SplitTest] enter: %s stays in %s", actor->GetEntity()->GetName(), vehicle->GetEntity()->GetName());
                continue;
            }
            const float turn = moved * gf_PI * 0.5f;
            Vec3 at = spot + (moved ? Vec3(cosf(turn), sinf(turn), 0) * 0.8f : Vec3(0, 0, 0));
            if (area && !AreaOf(area)->IsPointWithin(at)) at = spot;
            Rules()->MovePlayer(actor, at, Ang3(actor->GetEntity()->GetWorldRotation()));
            ++moved;
        }
    CryLogAlways("[SplitTest] enter %s area=%s pos=%.1f,%.1f,%.1f players=%d", trigger->GetName(), area ? area->GetName() : "none", spot.x, spot.y, spot.z, moved);
}

// AreaTrigger.lua keeps the players who stand in its area.
bool Entered(IEntity* trigger)
{
    SmartScriptTable present;
    if (!trigger->GetScriptTable() || !trigger->GetScriptTable()->GetValue("Present", present)) return false;
    IScriptTable::Iterator it = present->BeginIteration();
    const bool any = present->MoveNext(it);
    present->EndIteration(it);
    return any;
}

// Everyone goes where the trigger looks, so that the engine itself reports them.
void Enter(IEntity* trigger)
{
    g_enter = 0;
    if (stricmp(trigger->GetClass()->GetName(), "AreaTrigger")) { PlaceTeam(trigger, AreaOf(trigger) ? trigger : nullptr); return; }
    g_enter = trigger->GetId();
    g_enterAreas = AreasFor(trigger);
    g_enterAt = 0;
    CryLogAlways("[SplitTest] enter %s: %u areas to try", trigger->GetName(), unsigned(g_enterAreas.size()));
}

void UpdateEnter(float now)
{
    if (!g_enter || now < g_enterAt) return;
    IEntity* trigger = gEnv->pEntitySystem->GetEntity(g_enter);
    if (trigger && g_enterAt > 0 && Entered(trigger))
    {
        CryLogAlways("[SplitTest] enter %s: the trigger sees them", trigger->GetName());
        g_enter = 0;
        return;
    }
    IEntity* area = nullptr;
    while (!area && !g_enterAreas.empty())
    {
        area = gEnv->pEntitySystem->GetEntity(g_enterAreas.front());
        g_enterAreas.erase(g_enterAreas.begin());
    }
    if (!trigger || !area)
    {
        if (trigger) CryLogAlways("[SplitTest] enter %s: no area near it reports to it", trigger->GetName());
        g_enter = 0;
        return;
    }
    PlaceTeam(trigger, area);
    g_enterAt = now + 2;
}

void EnterByName(const char* name)
{
    IEntity* found = nullptr;
    IEntityItPtr entities = gEnv->pEntitySystem->GetEntityIterator();
    while (IEntity* entity = entities->Next())
        if (!stricmp(entity->GetName(), name) && (IsTrigger(entity) || (!found && AreaOf(entity)))) found = entity;
    if (found) Enter(found);
    else CryLogAlways("[SplitTest] enter: no trigger or area called %s", name);
}

struct SNode
{
    size_t graph;
    TFlowNodeId node;
    string output;   // the one that leads to the level end
};

string InputByName(IFlowGraph* graph, TFlowNodeId node, const char* name)
{
    const int port = InputIndex(graph, node, name);
    return port < 0 ? string() : InputText(graph, node, port);
}

IGameToken* TokenOf(IFlowGraph* graph, TFlowNodeId node)
{
    IGameTokenSystem* tokens = g_pGame->GetIGameFramework()->GetIGameTokenSystem();
    SFlowNodeConfig config;
    graph->GetNodeConfiguration(node, config);
    for (int i = 0; tokens && config.pInputPorts && config.pInputPorts[i].name; ++i)
    {
        const string value = InputText(graph, node, i);
        if (!value.empty() && value.length() <= 80)
            if (IGameToken* token = tokens->FindToken(value.c_str())) return token;
    }
    return nullptr;
}

// What starts the level end: the nearest trigger that players walk into, and the nearest
// cutscene. A token the end waits for is followed to where the level sets it.
void FindExit(const std::vector<SGraph>& graphs, std::vector<SNode>& triggers, std::vector<SNode>& scenes)
{
    std::vector<SNode> open;
    std::set<std::pair<std::pair<size_t, TFlowNodeId>, string>> seen;
    std::vector<SNode> setters;
    auto add = [&](size_t graph, TFlowNodeId node, const string& output)
    {
        if (seen.insert(std::make_pair(std::make_pair(graph, node), output)).second) open.push_back({ graph, node, output });
    };
    for (size_t i = 0; i < graphs.size(); ++i)
        for (TFlowNodeId node : NodesOf(graphs[i].graph))
        {
            const char* type = graphs[i].graph->GetNodeTypeName(node);
            if (!type) continue;
            if (!stricmp(type, "Coop:EndLevel")) add(i, node, "");
            else if (!stricmp(type, "Mission:SetGameToken")) setters.push_back({ i, node, "" });
        }
    static const char* const Ignored[] = { "Disable", "Deactivate", "Reset", "Hide", "Stop", "Cancel", "Block", "Close", "Failed", "Abort", "CheckValue", "Value", "Pos", "Rotate", "Scale" };
    for (size_t i = 0; i < open.size() && i < 400; ++i)
    {
        const SNode at = open[i];
        IFlowGraph* graph = graphs[at.graph].graph;
        const char* type = graph->GetNodeTypeName(at.node);
        if (type && !strnicmp(type, "entity:", 7) && IsTrigger(EntityOf(graphs[at.graph], at.node)))
        {
            // Leave: the end only waits until nobody is there (Harbor's tunnel).
            if (!stricmp(at.output.c_str(), "Enter")) triggers.push_back(at);
            else continue;
        }
        else if (type && !stricmp(type, "Coop:PlaySequence")) scenes.push_back(at);
        else if (type && !stricmp(type, "Mission:CheckGameToken"))
        {
            const IGameToken* token = TokenOf(graph, at.node);
            const string wanted = InputByName(graph, at.node, "CheckValue");
            const bool equal = stricmp(at.output.c_str(), "False") != 0;
            for (const SNode& setter : setters)
            {
                IFlowGraph* other = graphs[setter.graph].graph;
                if (token && TokenOf(other, setter.node) == token && !stricmp(InputByName(other, setter.node, "Value").c_str(), wanted.c_str()) == equal)
                    add(setter.graph, setter.node, "");
            }
        }
        for (const SEdge& edge : EdgesInto(graph, at.node))
        {
            const string input = InputName(graph, edge.toNodeId, edge.toPortId);
            bool ignored = false;
            for (const char* name : Ignored) ignored = ignored || !stricmp(input.c_str(), name);
            if (!ignored) add(at.graph, edge.fromNodeId, OutputName(graph, edge.fromNodeId, edge.fromPortId));
        }
    }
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

// One input of a node, as if something in the level had led to it. Nothing else runs along.
void Input(const char* entityName, const char* nodeName, const char* portName)
{
    for (const SGraph& entry : Graphs())
    {
        if (stricmp(entry.owner->GetName(), entityName)) continue;
        for (TFlowNodeId node : NodesOf(entry.graph))
        {
            if (stricmp(entry.graph->GetNodeName(node), nodeName)) continue;
            const int port = InputIndex(entry.graph, node, portName);
            if (port < 0) { CryLogAlways("[SplitTest] input: no input %s on %s", portName, Describe(entry.graph, node).c_str()); return; }
            CryLogAlways("[SplitTest] input %s port=%s", Describe(entry.graph, node).c_str(), portName);
            entry.graph->ActivatePort(SFlowAddress(node, TFlowPortId(port), false), true);
            return;
        }
    }
    CryLogAlways("[SplitTest] input: no graph %s with node %s", entityName, nodeName);
}

// Where the way out starts with something no objective or trigger near the end leads to.
struct SStoryStep { const char* level; const char* graph; const char* node; const char* output; const char* enter; };
const SStoryStep Story[] =
{
    // The first objective comes when the team has walked to the marines.
    { "CoopHarbor", nullptr, nullptr, nullptr, "US_guys" },
    // The helicopters are down: the VTOLs land. Then Strickland waits at the first one, and
    // his scene has the tank open the tunnel gate.
    { "CoopHarbor", "Helicopter_Waves", "1190", "totalTrigger", nullptr },
    { "CoopHarbor", nullptr, nullptr, nullptr, "cine_2_strickland_in_range" },
};

bool TellStory()
{
    const string level = g_pGame->GetIGameFramework()->GetLevelName();
    int index = 0;
    for (const SStoryStep& step : Story)
    {
        if (!strstr(level.c_str(), step.level) || index++ < g_finishStory) continue;
        ++g_finishStory;
        CryLogAlways("[SplitTest] finish story step=%d", index);
        if (step.enter) EnterByName(step.enter);
        else Fire(step.graph, step.node, step.output);
        return true;
    }
    return false;
}

// One step further out of the level, each only when the one before has not ended it:
// walk into the exit, report the exit as entered, start the ending scene. False = no step left.
bool LeaveLevel()
{
    const std::vector<SGraph> graphs = Graphs();
    std::vector<SNode> triggers, scenes;
    FindExit(graphs, triggers, scenes);
    while (g_finishStep < 3)
    {
        const int step = g_finishStep++;
        const std::vector<SNode>& from = step < 2 ? triggers : scenes;
        if (from.empty()) continue;
        IFlowGraph* graph = graphs[from[0].graph].graph;
        const TFlowNodeId node = from[0].node;
        CryLogAlways("[SplitTest] finish exit step=%d graph=%s %s", step + 1, graphs[from[0].graph].owner->GetName(), Describe(graph, node).c_str());
        if (step == 0) Enter(EntityOf(graphs[from[0].graph], node));
        else if (step == 1)
        {
            const int port = OutputIndex(graph, node, "Enter");
            if (port < 0) continue;
            graph->ActivatePort(SFlowAddress(node, TFlowPortId(port), true), true);
        }
        else if (!FireInto(graph, node, 0, 0)) continue;
        return true;
    }
    return false;
}

// Some levels start their first objective only once a player has walked a step.
void Nudge()
{
    for (int channel : Rules()->JoinedChannels())
        if (CActor* actor = static_cast<CActor*>(Rules()->GetActorByChannelId(channel)))
        {
            if (actor->GetHealth() <= 0 || actor->GetLinkedVehicle()) continue;
            const Vec3 from = actor->GetEntity()->GetWorldPos();
            const Vec3 eye = from + Vec3(0, 0, 1);
            for (int i = 0; i < 8; ++i)
            {
                const float turn = i * gf_PI * 0.25f;
                const Vec3 step = Vec3(cosf(turn), sinf(turn), 0) * 2.0f;
                ray_hit hit;
                if (gEnv->pPhysicalWorld->RayWorldIntersection(eye, step * 1.3f, ent_static | ent_terrain | ent_rigid | ent_living,
                    rwi_stop_at_pierceable | rwi_colltype_any, &hit, 1, actor->GetEntity()->GetPhysics())) continue;
                Vec3 at = eye + step;
                if (!GroundBelow(at, 2.5f)) continue;
                Rules()->MovePlayer(actor, at, Ang3(actor->GetEntity()->GetWorldRotation()));
                CryLogAlways("[SplitTest] finish nudge %s to %.1f,%.1f,%.1f", actor->GetEntity()->GetName(), at.x, at.y, at.z);
                break;
            }
        }
}

void UpdateFinish(float now)
{
    if (!g_finish || now < g_finishNext) return;
    g_finishNext = now + 4;
    if (Rules()->SceneHolding()) { g_finishSince = -1; return; }
    for (const SObjective& objective : ActiveObjectives())
    {
        int& tries = g_fired[objective.entity->GetId()];
        if (tries >= 3) continue;
        bool fired = false;
        for (const SGraph& entry : Graphs())
        {
            for (TFlowNodeId node : NodesOf(entry.graph))
            {
                if (EntityOf(entry, node) != objective.entity) continue;
                const int port = InputIndex(entry.graph, node, "Completed");
                if (port >= 0 && FireInto(entry.graph, node, port, tries)) { fired = true; break; }
            }
            if (fired) break;
        }
        ++tries;
        CryLogAlways("[SplitTest] finish objective id=%s entity=%s try=%d fired=%d", objective.id.c_str(), objective.entity->GetName(), tries, fired ? 1 : 0);
        if (!fired) continue;
        g_finishSince = -1;
        g_finishStep = 0;
        return;   // one at a time: the next may depend on it
    }
    if (g_finishSince < 0) g_finishSince = now;
    const float idle = now - g_finishSince;
    if (g_fired.empty() && g_finishNudges < 2 && idle >= 8 + g_finishNudges * 12) { ++g_finishNudges; Nudge(); return; }
    // Up to 35 s pass in some levels until the next objective comes. Leaving takes a fade or a dialog.
    if (idle < (g_finishStory ? 90 : g_finishStep ? 30 : 45)) return;
    if (!g_finishStep && !g_finishStory)
    {
        CryLogAlways("[SplitTest] finish: nothing left to complete, leaving the level");
        Objectives();
        TraceEnd();
    }
    g_finishSince = now;
    if (TellStory() || LeaveLevel()) { g_finishLast = now; return; }
    // Some endings take minutes (Reckoning's last scenes).
    if (now - g_finishLast < 300) return;
    g_finish = false;
    CryLogAlways("[SplitTest] finish done: the level did not end");
    Objectives();
    TraceEnd();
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
            string seats;
            if (vehicle)
            {
                IVehicleSeat* own = vehicle->GetSeatForPassenger(actor->GetEntityId());
                string empty, one;
                for (TVehicleSeatId id = 1; id <= TVehicleSeatId(vehicle->GetSeatCount()); ++id)
                    if (IVehicleSeat* seat = vehicle->GetSeatById(id))
                    {
                        if (seat->GetPassenger()) continue;
                        one.Format(" %d%s", int(id), seat->IsLocked() ? "(locked)" : seat->IsDriver() ? "(driver)" : "");
                        empty += one;
                    }
                seats.Format(" seat=%d driver=%d seats=%d free=%s", own ? int(own->GetSeatId()) : 0, own && own->IsDriver() ? 1 : 0,
                    int(vehicle->GetSeatCount()), empty.empty() ? " none" : empty.c_str());
            }
            CryLogAlways("[SplitTest] player %s channel=%d health=%d energy=%.0f protection=%s pos=%.1f,%.1f,%.1f fromRespawn=%.0f vehicle=%s%s",
                actor->GetEntity()->GetName(), channel, actor->GetHealth(), Energy(actor), CCoopRevive::Protection(actor->GetEntityId()),
                at.x, at.y, at.z, at.GetDistance(respawn), vehicle ? vehicle->GetEntity()->GetName() : "none", seats.c_str());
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
    IActor* waiting = nullptr;
    float nearest = 1e9f, nearestWaiting = 1e9f;
    int dead = 0, hidden = 0, unarmed = 0;
    IActorIteratorPtr actors = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
    while (IActor* actor = actors->Next())
    {
        IEntity* entity = actor->GetEntity();
        if (!actor->IsPlayer()) { if (actor->GetHealth() <= 0) ++dead; else if (entity->IsHidden()) ++hidden; }
        // One that the chapter has not called yet.
        if (!actor->IsPlayer() && actor->GetHealth() > 0 && entity->IsHidden() && entity->GetAI() && !actor->GetLinkedVehicle() && !(name && *name) &&
            !strcmp(entity->GetClass()->GetName(), "Grunt") && !CoopCombat::IsFriendlyNpc(entity, target))
        {
            const float off = entity->GetWorldPos().GetDistance(target->GetEntity()->GetWorldPos());
            if (off < nearestWaiting) { nearestWaiting = off; waiting = actor; }
        }
        if (actor->IsPlayer() || actor->GetHealth() <= 0 || entity->IsHidden() || !entity->GetAI() || actor->GetLinkedVehicle() ||
            CoopCombat::IsFriendlyNpc(entity, target)) continue;
        if (name && *name) { if (stricmp(entity->GetName(), name)) continue; }
        else
        {
            IItem* item = actor->GetCurrentItem();
            if (!item || !item->GetIWeapon()) { ++unarmed; continue; }
        }
        const float distance = entity->GetWorldPos().GetDistance(target->GetEntity()->GetWorldPos());
        if (distance < nearest) { nearest = distance; best = actor; }
    }
    if (!best && waiting)
    {
        // Called in the way the chapter does it; it takes its weapon then.
        best = waiting;
        nearest = nearestWaiting;
        IScriptTable* script = best->GetEntity()->GetScriptTable();
        if (script && script->GetValueType("Event_Enable") == svtFunction) Script::CallMethod(script, "Event_Enable");
        if (best->GetEntity()->IsHidden()) best->GetEntity()->Hide(false);
        IItem* item = best->GetCurrentItem();
        CryLogAlways("[SplitTest] nobody to shoot at, %s is called; in the hands: %s", best->GetEntity()->GetName(), item ? item->GetEntity()->GetClass()->GetName() : "nothing yet");
    }
    if (!best) { CryLogAlways("[SplitTest] shoot: no living armed enemy in the level right now (dead %d, hidden %d, nothing in the hands %d)", dead, hidden, unarmed); return; }
    g_shooter = best->GetEntityId();
    g_shootAt = target->GetEntityId();
    const float now = gEnv->pTimer->GetCurrTime();
    g_shootEnds = now + seconds;
    g_shootNext = now;
    g_enemyHealth = best->GetHealth();
    CryLogAlways("[SplitTest] shoot %s with %s (was %.0f m away) for %.0f s", target->GetEntity()->GetName(), best->GetEntity()->GetName(), nearest, seconds);
}

// Is there anything of the level between the player's eyes and the enemy's chest?
bool InSight(CActor* target, CActor* enemy)
{
    AABB box;
    enemy->GetEntity()->GetWorldBounds(box);
    const Vec3 eye = target->GetEntity()->GetWorldPos() + Vec3(0, 0, 1.6f);
    ray_hit hit;
    return !gEnv->pPhysicalWorld->RayWorldIntersection(eye, box.GetCenter() - eye, ent_static | ent_terrain | ent_rigid, rwi_stop_at_pierceable | rwi_colltype_any, &hit, 1);
}

void UpdateShoot(float now)
{
    if (!g_fallen.empty() && now >= g_fallenAt)
    {
        Rules()->SendFlowEvent(CCoopRules::eFlow_TestSync, "enemy", g_fallen);
        g_fallen = "";
    }
    if (CActor* watched = g_shooter ? ActorOf(g_shooter) : nullptr)
    {
        const int health = watched->GetHealth();
        if (health != g_enemyHealth) CryLogAlways("[SplitTest] enemy %s health %d -> %d", watched->GetEntity()->GetName(), g_enemyHealth, health);
        if (health <= 0 && g_enemyHealth > 0)
        {
            g_fallen = watched->GetEntity()->GetName();
            g_fallenAt = now + 3;   // the windows may be a second behind
            g_shootNext = now;
        }
        g_enemyHealth = health;
    }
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
    if ((enemy->GetEntity()->GetWorldPos().GetDistance(target->GetEntity()->GetWorldPos()) > 15 || !InSight(target, enemy)) && !PlaceBefore(target, enemy->GetEntity()))
        CryLogAlways("[SplitTest] shoot: no clear ground in front of %s", target->GetEntity()->GetName());
}

// The player's own window keeps the enemy in the middle, like a player who follows them.
EntityId g_aimPlayer = 0;
float g_aimUntil = 0, g_aimNext = 0;
void UpdateAim(float now)
{
    if (!g_aimPlayer || now < g_aimNext) return;
    g_aimNext = now + 0.25f;
    CActor* player = ActorOf(g_aimPlayer);
    CActor* enemy = g_shooter ? ActorOf(g_shooter) : nullptr;
    if (!player || !enemy || enemy->GetHealth() <= 0 || now > g_aimUntil) { g_aimPlayer = 0; return; }
    AABB box;
    enemy->GetEntity()->GetWorldBounds(box);
    const Vec3 chest = box.GetCenter() + Vec3(0, 0, (box.max.z - box.min.z) * 0.15f);
    string at;
    at.Format("%.3f %.3f %.3f 0", chest.x, chest.y, chest.z);
    Rules()->SendFlowEvent(CCoopRules::eFlow_TestLook, player->GetEntity()->GetName(), at);
}

string g_speedPlayer;
float g_speedUntil = 0, g_speedNext = 0;

// The movement keeps its input to itself.
struct SMovementPeek : public CVehicleMovementBase
{
    static const SVehicleMovementAction& Action(CVehicleMovementBase& movement) { return movement.*(&SMovementPeek::m_movementAction); }
};

bool Wheeled(IVehicle* vehicle)
{
    IVehicleMovement* movement = vehicle->GetMovement();
    return movement && (movement->GetMovementType() == IVehicleMovement::eVMT_Land || movement->GetMovementType() == IVehicleMovement::eVMT_Amphibious);
}

void LogSpeed(IActor* actor)
{
    IVehicle* vehicle = actor->GetLinkedVehicle();
    if (!vehicle) { CryLogAlways("[SplitTest] speed %s: on foot", actor->GetEntity()->GetName()); return; }
    IEntity* entity = vehicle->GetEntity();
    IVehicleMovement* movement = vehicle->GetMovement();
    IVehicleSeat* seat = vehicle->GetSeatForPassenger(actor->GetEntityId());
    const SVehicleMovementAction none, *input = &none;
    if (Wheeled(vehicle)) input = &SMovementPeek::Action(*static_cast<CVehicleMovementBase*>(movement));
    IPhysicalEntity* body = entity->GetPhysics();
    pe_status_vehicle state;
    pe_status_dynamics motion;
    pe_status_awake awake;
    const bool wheels = body && body->GetType() == PE_WHEELEDVEHICLE && body->GetStatus(&state);
    const bool moves = body && body->GetStatus(&motion);
    const Vec3 at = entity->GetWorldPos();
    CryLogAlways("[SplitTest] speed %s vehicle=%s seat=%d driver=%d pos=%.1f,%.1f,%.1f slope=%.0f speed=%.1f engine=%d throttle=%.2f steer=%.2f brake=%d "
        "pedal=%.2f handbrake=%d awake=%d contacts=%d enginedamage=%.2f submerged=%.2f watched=%.2f body=%.2f",
        actor->GetEntity()->GetName(), entity->GetName(), seat ? int(seat->GetSeatId()) : 0, seat && seat->IsDriver() ? 1 : 0, at.x, at.y, at.z,
        RAD2DEG(asin_tpl(clamp_tpl(entity->GetWorldTM().GetColumn1().z, -1.0f, 1.0f))), moves ? motion.v.GetLength() : -1.0f,
        movement && movement->IsPowered() ? 1 : 0, input->power, input->rotateYaw, input->brake ? 1 : 0,
        wheels ? state.pedal : 0.0f, wheels ? state.bHandBrake : -1, body ? body->GetStatus(&awake) : -1, movement ? movement->GetWheelContacts() : -1,
        movement ? movement->GetDamageRatio() : 0.0f, moves ? motion.submergedFraction : 0.0f, SplitTest::CarSeen(entity->GetId()), vehicle->GetDamageRatio());
}

// The shapes of the level that report to a ForbiddenArea, which has none of its own: only the level's file names both.
std::map<EntityId, std::vector<EntityId>> g_edgeShapes;
void FindEdgeShapes()
{
    static string s_level;
    ILevel* level = g_pGame->GetIGameFramework()->GetILevelSystem()->GetCurrentLevel();
    if (!level || !level->GetLevelInfo() || s_level == level->GetLevelInfo()->GetPath()) return;
    s_level = level->GetLevelInfo()->GetPath();
    g_edgeShapes.clear();
    XmlNodeRef root = gEnv->pSystem->LoadXmlFile((s_level + "/mission_mission0.xml").c_str());
    XmlNodeRef objects = root ? root->findChild("Objects") : XmlNodeRef();
    int shapes = 0;
    for (int i = 0; objects && i < objects->getChildCount(); ++i)
    {
        XmlNodeRef shape = objects->getChild(i), area = shape->findChild("Area"), targets = area ? area->findChild("Entities") : XmlNodeRef();
        for (int k = 0; targets && k < targets->getChildCount(); ++k)
        {
            int target = 0, own = 0;
            if (!targets->getChild(k)->getAttr("Id", target) || !shape->getAttr("EntityId", own)) continue;
            IEntity* entity = gEnv->pEntitySystem->GetEntity(EntityId(target));
            if (!entity || stricmp(entity->GetClass()->GetName(), "ForbiddenArea")) continue;
            g_edgeShapes[entity->GetId()].push_back(EntityId(own));
            ++shapes;
        }
    }
    CryLogAlways("[SplitTest] EDGE shapes=%d of %d areas, level file %s", shapes, int(g_edgeShapes.size()), objects ? "read" : "NOT read");
}

// Inside one of the shapes of this ForbiddenArea: 1, outside all: 0, no shape known: -1.
int WithinEdge(IEntity* forbidden, const Vec3& at)
{
    FindEdgeShapes();
    int within = -1;
    std::vector<EntityId> shapes = g_edgeShapes[forbidden->GetId()];
    shapes.push_back(forbidden->GetId());
    for (EntityId id : shapes)
    {
        IEntity* shape = gEnv->pEntitySystem->GetEntity(id);
        IEntityAreaProxy* area = shape ? AreaOf(shape) : nullptr;
        if (area) within = max(within, area->IsPointWithin(at, true) ? 1 : 0);
    }
    return within;
}

// The mission's edge: ForbiddenArea.lua hurts whoever is inside, or outside when it is reversed. It goes by a list that the engine's enter and
// leave events keep, not by positions. "split_test edge" shows both.
bool Forbidden(const Vec3& at)
{
    // Asked thousands of times in one frame by a search for a way: the list of areas is made once a frame.
    static std::vector<EntityId> s_areas;
    static int s_frame = -1;
    const int frame = gEnv->pRenderer ? gEnv->pRenderer->GetFrameID() : -2;
    static float s_time = -1;
    if (frame != s_frame || s_time != gEnv->pTimer->GetCurrTime())
    {
        s_frame = frame;
        s_time = gEnv->pTimer->GetCurrTime();
        s_areas.clear();
        IEntityItPtr entities = gEnv->pEntitySystem->GetEntityIterator();
        while (IEntity* entity = entities->Next())
            if (!stricmp(entity->GetClass()->GetName(), "ForbiddenArea")) s_areas.push_back(entity->GetId());
    }
    for (EntityId id : s_areas)
    {
        IEntity* entity = gEnv->pEntitySystem->GetEntity(id);
        if (!entity) continue;
        SmartScriptTable properties;
        int enabled = 1, reversed = 0;
        if (entity->GetScriptTable() && entity->GetScriptTable()->GetValue("Properties", properties))
        {
            // The level's file may hold them as numbers or as true and false.
            bool yes = false;
            if (!properties->GetValue("bEnabled", enabled) && properties->GetValue("bEnabled", yes)) enabled = yes;
            if (!properties->GetValue("bReversed", reversed) && properties->GetValue("bReversed", yes)) reversed = yes;
            if (entity->GetScriptTable()->GetValue("reverse", yes)) reversed = yes;   // what the script itself goes by
        }
        const int within = enabled ? WithinEdge(entity, at) : -1;
        if (within >= 0 && (within != 0) != (reversed != 0)) return true;
    }
    return false;
}

// A strip of dry terrain, 100 m (or length) long and 12 m wide, that rises less than 4 in 100 and has nothing standing on it.
bool FlatStrip(const Vec3& start, const Vec3& along, float length = 100)
{
    I3DEngine* world = gEnv->p3DEngine;
    const Vec3 across(along.y, -along.x, 0);
    const int size = world->GetTerrainSize();
    for (float side : { 0.0f, -6.0f, 6.0f })
    {
        float last = -1;
        for (float distance = 0; distance <= length; distance += 5)
        {
            Vec3 at = start + along * distance + across * side;
            if (at.x < 50 || at.y < 50 || at.x > size - 50 || at.y > size - 50) return false;
            at.z = world->GetTerrainElevation(at.x, at.y);
            if (at.z < world->GetWaterLevel(&at) + 1 || (last >= 0 && fabsf(at.z - last) > 0.2f)) return false;
            if (side != 0 && fabsf(at.z - world->GetTerrainElevation(at.x - across.x * side, at.y - across.y * side)) > 0.3f) return false;
            last = at.z;
        }
    }
    for (float side : { 0.0f, -2.0f, 2.0f, -5.0f, 5.0f })
        for (float distance = 0; distance < length; distance += 10)
        {
            Vec3 from = start + along * distance + across * side, to = from + along * 10;
            from.z = world->GetTerrainElevation(from.x, from.y) + 0.8f;
            to.z = world->GetTerrainElevation(to.x, to.y) + 0.8f;
            ray_hit hit;
            if (gEnv->pPhysicalWorld->RayWorldIntersection(from, to - from, ent_static | ent_terrain | ent_rigid | ent_sleeping_rigid,
                    rwi_stop_at_pierceable | rwi_colltype_any, &hit, 1) ||
                gEnv->pPhysicalWorld->RayWorldIntersection(from, Vec3(0, 0, 15), ent_static, rwi_stop_at_pierceable | rwi_colltype_any, &hit, 1)) return false;
        }
    // The way there may run on for a while, too.
    for (float distance = 0; distance <= length + 20; distance += 20)
        if (Forbidden(start + along * distance)) return false;
    return true;
}

bool FindFlat(const Vec3& centre, Vec3& start, Vec3& along, float length = 100)
{
    // Rings around the place, nearest first.
    for (int ring = 0; ring <= 60; ++ring)
        for (int x = -ring; x <= ring; ++x)
            for (int y = -ring; y <= ring; y += (x == -ring || x == ring || !ring) ? 1 : ring * 2)
                for (int turn = 0; turn < 8; ++turn)
                {
                    start = centre + Vec3(x * 20.0f, y * 20.0f, 0);
                    along = Matrix33::CreateRotationZ(turn * gf_PI * 0.25f).GetColumn1();
                    if (!FlatStrip(start, along, length)) continue;
                    start.z = gEnv->p3DEngine->GetTerrainElevation(start.x, start.y);
                    return true;
                }
    return false;
}

void SeatIn(CActor* player, IVehicle* vehicle)
{
    const Matrix34 tm = vehicle->GetEntity()->GetWorldTM();
    Rules()->MovePlayer(player, tm.GetTranslation() + tm.GetColumn0() * 4.0f + Vec3(0, 0, 1), Ang3(Quat(tm)));
    g_rider = player->GetEntityId();
    g_ride = vehicle->GetEntityId();
    g_rideAt = gEnv->pTimer->GetCurrTime() + 2;
}

// A strip of dry open ground, 80 m long, that crosses the mission's edge once, 10 to 40 m from its start. inside = that distance.
bool BorderStrip(const Vec3& start, const Vec3& along, float rise, float& inside)
{
    I3DEngine* world = gEnv->p3DEngine;
    const Vec3 across(along.y, -along.x, 0);
    const int size = world->GetTerrainSize();
    for (float side : { 0.0f, -2.5f, 2.5f })
    {
        float last = -1;
        for (float distance = 0; distance <= 80; distance += 5)
        {
            Vec3 at = start + along * distance + across * side;
            if (at.x < 50 || at.y < 50 || at.x > size - 50 || at.y > size - 50) return false;
            at.z = world->GetTerrainElevation(at.x, at.y);
            if (at.z < world->GetWaterLevel(&at) + 1 || (last >= 0 && fabsf(at.z - last) > rise)) return false;
            last = at.z;
        }
    }
    auto outside = [world, &start, &along](float distance)
    {
        Vec3 at = start + along * distance;
        at.z = world->GetTerrainElevation(at.x, at.y) + 0.5f;
        return Forbidden(at);
    };
    if (outside(0) || !outside(40)) return false;
    inside = -1;
    for (float distance = 1; distance <= 80; distance += 1)
    {
        const bool out = outside(distance);
        if (inside < 0 && out) inside = distance;
        else if (inside >= 0 && !out) return false;
    }
    if (inside < 10) return false;
    for (float side : { 0.0f, -1.5f, 1.5f })
        for (float distance = 0; distance < 80; distance += 5)
        {
            Vec3 from = start + along * distance + across * side, to = from + along * 5;
            from.z = world->GetTerrainElevation(from.x, from.y) + 1;
            to.z = world->GetTerrainElevation(to.x, to.y) + 1;
            ray_hit hit;
            if (gEnv->pPhysicalWorld->RayWorldIntersection(from, to - from, ent_static | ent_terrain | ent_rigid | ent_sleeping_rigid,
                    rwi_stop_at_pierceable | rwi_colltype_any, &hit, 1)) return false;
        }
    return true;
}

bool FindBorder(const Vec3& centre, float rise, Vec3& start, Vec3& along, float& inside)
{
    for (int ring = 0; ring <= 100; ++ring)
        for (int x = -ring; x <= ring; ++x)
            for (int y = -ring; y <= ring; y += (x == -ring || x == ring || !ring) ? 1 : ring * 2)
                for (int turn = 0; turn < 8; ++turn)
                {
                    start = centre + Vec3(x * 20.0f, y * 20.0f, 0);
                    along = Matrix33::CreateRotationZ(turn * gf_PI * 0.25f).GetColumn1();
                    if (!BorderStrip(start, along, rise, inside)) continue;
                    start.z = gEnv->p3DEngine->GetTerrainElevation(start.x, start.y);
                    return true;
                }
    return false;
}

void Flat(CActor* player, bool border = false)
{
    if (player->GetLinkedVehicle()) { CryLogAlways("[SplitTest] flat: %s must be on foot", player->GetEntity()->GetName()); return; }
    const Vec3 from = player->GetEntity()->GetWorldPos();
    IVehicle* best = nullptr;
    float nearest = 1e9f;
    IVehicleIteratorPtr vehicles = g_pGame->GetIGameFramework()->GetIVehicleSystem()->CreateVehicleIterator();
    while (IVehicle* vehicle = vehicles->Next())
    {
        IEntity* entity = vehicle->GetEntity();
        // Cars only: a tank is patrolling or part of the story more often than not.
        if (vehicle->IsDestroyed() || entity->IsHidden() || !entity->GetGuid() || !Wheeled(vehicle) || strstr(entity->GetClass()->GetName(), "tank")) continue;
        bool empty = vehicle->GetSeatCount() > 0;
        for (TVehicleSeatId id = 1; id <= TVehicleSeatId(vehicle->GetSeatCount()); ++id)
            if (IVehicleSeat* seat = vehicle->GetSeatById(id)) empty = empty && !seat->GetPassenger() && !(id == 1 && seat->IsLocked());
        const float distance = entity->GetWorldPos().GetDistance(from);
        if (!empty || distance >= nearest) continue;
        nearest = distance;
        best = vehicle;
    }
    if (!best) { CryLogAlways("[SplitTest] flat: no empty car in this level"); return; }
    Vec3 start, along;
    float inside = 0;
    if (border && !FindBorder(from, 0.8f, start, along, inside)) { CryLogAlways("[SplitTest] border: no way over the edge for a car within 2000 m of %s", player->GetEntity()->GetName()); return; }
    if (border) CryLogAlways("[SplitTest] border: %s by car at %.1f,%.1f,%.1f towards %.2f,%.2f, edge in %.0f m", player->GetEntity()->GetName(), start.x, start.y, start.z, along.x, along.y, inside);
    if (!border && !FindFlat(from, start, along)) { CryLogAlways("[SplitTest] flat: no flat open ground within 1200 m of %s", player->GetEntity()->GetName()); return; }
    IEntity* entity = best->GetEntity();
    const Quat turn = Quat::CreateRotationVDir(along);
    start.z += 0.7f;
    // An earlier drive may have ended in the water or against a tree, and a broken engine never starts again.
    if (best->GetDamageRatio() > 0 || (best->GetMovement() && best->GetMovement()->GetDamageRatio() > 0))
    {
        CryLogAlways("[SplitTest] flat: %s was damaged (%.2f, engine %.2f) and is made new", entity->GetName(), best->GetDamageRatio(), best->GetMovement() ? best->GetMovement()->GetDamageRatio() : 0.0f);
        Rules()->SendFlowEvent(CCoopRules::eFlow_VTOLReset, entity->GetName(), "empty");
        best->Reset(true);
        if (best->GetMovement())
        {
            best->GetMovement()->EnableMovementProcessing(true);
            best->GetMovement()->DisableEngine(false);
        }
    }
    // Nobody under it (test176: 559552 damage to a player who stood there).
    IActorIteratorPtr people = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
    for (float aside = 7; IActor* other = people->Next();)
    {
        if (!other->IsPlayer() || other == player || other->GetLinkedVehicle() || other->GetEntity()->GetWorldPos().GetDistance(start) > 7) continue;
        Vec3 clear = start - along * aside;
        clear.z = gEnv->p3DEngine->GetTerrainElevation(clear.x, clear.y) + 0.3f;
        Rules()->MovePlayer(static_cast<CActor*>(other), clear, Ang3(turn));
        aside += 1.5f;
    }
    PlaceCoopVTOL(*Rules(), *best, start, turn);   // on every peer, any vehicle
    pe_action_awake wake;
    if (entity->GetPhysics()) entity->GetPhysics()->Action(&wake);
    CryLogAlways("[SplitTest] flat: %s with %s at %.1f,%.1f,%.1f, 100 m free towards %.2f,%.2f", player->GetEntity()->GetName(), entity->GetName(),
        start.x, start.y, start.z, along.x, along.y);
    SeatIn(player, best);
    g_rideAt += 3;   // the driver's window has to have the car there first, or it sends the car back (test159, 120 ms)
}

// One player on flat open ground, looking along it: room for "shoot".
void Open(CActor* player)
{
    Vec3 start, along;
    if (player->GetLinkedVehicle() || !FindFlat(player->GetEntity()->GetWorldPos(), start, along)) { CryLogAlways("[SplitTest] open: %s sits in a vehicle, or there is no flat open ground nearby", player->GetEntity()->GetName()); return; }
    start.z += 0.3f;
    Rules()->MovePlayer(player, start, Ang3(Quat::CreateRotationVDir(along)));
    CryLogAlways("[SplitTest] open: %s at %.1f,%.1f,%.1f", player->GetEntity()->GetName(), start.x, start.y, start.z);
}

// Two players on flat open ground, the second 6 m in front of the first, <degrees> to the right of where they look.
void Front(CActor* player, CActor* mate, float degrees, float distance)
{
    if (player == mate || player->GetLinkedVehicle() || mate->GetLinkedVehicle()) { CryLogAlways("[SplitTest] front: needs two players on foot"); return; }
    Vec3 start, along;
    if (!FindFlat(player->GetEntity()->GetWorldPos(), start, along)) { CryLogAlways("[SplitTest] front: no flat open ground nearby"); return; }
    Vec3 there = start + along * distance;
    there.z = gEnv->p3DEngine->GetTerrainElevation(there.x, there.y) + 0.3f;
    start.z += 0.3f;
    const Vec3 look = Quat::CreateRotationZ(DEG2RAD(degrees)) * along;
    Rules()->MovePlayer(player, start, Ang3(Quat::CreateRotationVDir(look)));
    Rules()->MovePlayer(mate, there, Ang3(Quat::CreateRotationVDir(-along)));
    CryLogAlways("[SplitTest] front: %s at %.1f,%.1f,%.1f, %s %.1f m in front, %.0f degrees to the right", player->GetEntity()->GetName(), start.x, start.y, start.z, mate->GetEntity()->GetName(), distance, degrees);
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
    SeatIn(player, best);
    CryLogAlways("[SplitTest] ride %s goes to %s, %.0f m from the respawn point", player->GetEntity()->GetName(), best->GetEntity()->GetName(), nearest);
}

void Watch(CActor* player)
{
    g_watch = player->GetEntityId();
    g_watchUntil = gEnv->pTimer->GetCurrTime() + 60;
    g_watched = "";
}

void LookLater(CActor* player, const Vec3& at, EntityId item)
{
    g_lookPlayer = player->GetEntityId();
    g_lookItem = item;
    g_lookAt = at;
    g_lookTime = gEnv->pTimer->GetCurrTime() + 1.5f;
}

bool Solid(const Vec3& from, const Vec3& dir, ray_hit& hit)
{
    return gEnv->pPhysicalWorld->RayWorldIntersection(from, dir, ent_static | ent_terrain, rwi_stop_at_pierceable | (geom_colltype_player << rwi_colltype_bit), &hit, 1) > 0;
}

void PlaceWeapon(CActor* player, const char* name)
{
    if (player->GetLinkedVehicle()) { CryLogAlways("[SplitTest] weapon: %s must be on foot", player->GetEntity()->GetName()); return; }
    SEntitySpawnParams params;
    params.pClass = gEnv->pEntitySystem->GetClassRegistry()->FindClass(name);
    if (!params.pClass || !g_pGame->GetIGameFramework()->GetIItemSystem()->IsItemClass(name)) { CryLogAlways("[SplitTest] weapon: no item class %s", name); return; }
    const Vec3 pos = player->GetEntity()->GetWorldPos();
    const float yaw = Ang3(player->GetEntity()->GetWorldRotation()).z;
    // In front if there is floor and nothing in between, else to a side.
    for (int turn : { 0, 1, -1, 2, -2, 3, -3, 4 })
    {
        const Vec3 along = Matrix33::CreateRotationZ(yaw + turn * gf_PI * 0.25f).GetColumn1();
        ray_hit hit;
        if (Solid(pos + Vec3(0, 0, 0.8f), along * 1.6f, hit)) continue;
        if (!Solid(pos + along * 1.2f + Vec3(0, 0, 0.8f), Vec3(0, 0, -1.6f), hit) || hit.n.z < 0.8f) continue;
        params.sName = "SplitTestItem";
        params.vPosition = hit.pt + Vec3(0, 0, 0.25f);
        params.nFlags = 0;
        IEntity* entity = gEnv->pEntitySystem->SpawnEntity(params);
        if (!entity) break;
        LookLater(player, hit.pt + Vec3(0, 0, 0.1f), entity->GetId());
        Watch(player);
        CryLogAlways("[SplitTest] weapon: %s lies at %.1f,%.1f,%.1f in front of %s, press X in 3 s", name, hit.pt.x, hit.pt.y, hit.pt.z, player->GetEntity()->GetName());
        return;
    }
    CryLogAlways("[SplitTest] weapon: no free floor around %s", player->GetEntity()->GetName());
}

// An accessory they carry, put on the weapon in their hands: their own window asks for it, as the weapon menu does.
// A request made here on the server would go nowhere.
void Attach(CActor* player, const char* accessory)
{
    IItem* item = player->GetCurrentItem();
    CWeapon* weapon = item ? static_cast<CWeapon*>(item->GetIWeapon()) : nullptr;
    IEntityClass* type = gEnv->pEntitySystem->GetClassRegistry()->FindClass(accessory);
    const bool carried = type && player->GetInventory() && player->GetInventory()->GetCountOfClass(accessory) > 0;
    const bool on = weapon && weapon->GetAccessory(accessory);
    CryLogAlways("[SplitTest] attach: %s, %s on %s, carried=%d already on=%d", player->GetEntity()->GetName(), accessory,
        weapon ? weapon->GetEntity()->GetClass()->GetName() : "no weapon", carried ? 1 : 0, on ? 1 : 0);
    string ask;
    ask.Format("attach %s", accessory);
    if (weapon && carried && !on) Rules()->SendFlowEvent(CCoopRules::eFlow_TestLook, player->GetEntity()->GetName(), ask);
}

void GiveGrenades(CActor* player)
{
    IEntityClass* type = gEnv->pEntitySystem->GetClassRegistry()->FindClass("explosivegrenade");
    IInventory* inventory = player->GetInventory();
    if (!type || !inventory) return;
    inventory->SetAmmoCount(type, 3);
    player->GetGameObject()->InvokeRMI(CActor::ClSetAmmo(), CActor::AmmoParams(type->GetName(), 3), eRMI_ToRemoteClients);
    Watch(player);
    CryLogAlways("[SplitTest] grenade: %s has 3 frag grenades", player->GetEntity()->GetName());
}

struct SLadder
{
    Matrix34 tm;
    AABB box;
    float distance;
};

bool LadderAt(const Vec3& from, const Vec3& dir, int surface, ray_hit& hit)
{
    return gEnv->pPhysicalWorld->RayWorldIntersection(from, dir, ent_static | ent_rigid | ent_sleeping_rigid, (geom_colltype_ray << rwi_colltype_bit) | rwi_colltype_any | 10, &hit, 1) &&
        hit.surface_idx == surface;
}

// The foot of a ladder with floor, from where a look at it meets the ladder's own surface. The ladder can be a
// small part of a big object, so its sides are felt for that surface.
bool LadderFoot(const SLadder& ladder, int surface, Vec3& stand, Vec3& look)
{
    const Vec3 centre = ladder.tm.TransformPoint(ladder.box.GetCenter());
    const Vec3 half = ladder.box.GetSize() * 0.5f;
    const Vec3 right = ladder.tm.GetColumn0(), front = ladder.tm.GetColumn1();
    const float low = centre.z - half.z * ladder.tm.GetColumn2().GetLength();
    for (int face = 0; face < 4; ++face)
    {
        Vec3 out = face < 2 ? front : right, along = face < 2 ? right : front;
        const float depth = (face < 2 ? half.y : half.x) * out.GetLength(), width = min(20.0f, (face < 2 ? half.x : half.y) * along.GetLength());
        out = out.GetNormalizedSafe() * (face & 1 ? -1.0f : 1.0f);
        along = along.GetNormalizedSafe();
        for (float u = 0; u <= width + 0.01f; u += 0.25f)
            for (int sign = 1; sign >= (u > 0 ? -1 : 1); sign -= 2)
                for (float up : { 1.0f, 1.7f, 2.5f, 4.0f })
                {
                    ray_hit hit;
                    Vec3 at = centre + out * (depth + 0.9f) + along * (u * sign);
                    at.z = low + up;
                    if (!LadderAt(at, out * -(1.1f + min(3.0f, depth * 2)), surface, hit)) continue;
                    const Vec3 rung = hit.pt;
                    if (!Solid(rung + out * 0.9f, Vec3(0, 0, -5), hit) || hit.n.z < 0.7f) continue;
                    stand = hit.pt + Vec3(0, 0, 0.05f);
                    const Vec3 eye = stand + Vec3(0, 0, 1.7f);
                    for (float tilt : { 0.0f, 0.15f, -0.15f, 0.3f, -0.3f, 0.5f, -0.5f })
                        if (LadderAt(eye, (Vec3(rung.x, rung.y, eye.z + tilt) - eye).GetNormalizedSafe() * 1.9f, surface, hit))
                        {
                            look = hit.pt;
                            return true;
                        }
                }
    }
    return false;
}

// Ladders as CPlayer::IsLadderUsable knows them, by the surface mat_ladder and not by a name. The game asks this on
// the player's own machine and once more on the server, so both can run it.
bool FindLadder(const Vec3& from, int wanted, Vec3& stand, Vec3& look, string& found)
{
    ISurfaceType* type = gEnv->p3DEngine->GetMaterialManager()->GetSurfaceTypeManager()->GetSurfaceTypeByName("mat_ladder");
    const int surface = type ? int(type->GetId()) : -1;
    std::vector<SLadder> ladders;
    int named = 0, tilted = 0, parts = 0;
    string example;
    IPhysicalEntity** solids = nullptr;
    const int count = gEnv->pPhysicalWorld->GetEntitiesInBox(Vec3(from.x - 600, from.y - 600, 0), Vec3(from.x + 600, from.y + 600, 4096), solids, ent_static);
    for (int i = 0; i < count; ++i)
    {
        IRenderNode* node = static_cast<IRenderNode*>(solids[i]->GetForeignData(PHYS_FOREIGN_ID_STATIC));
        if (IStatObj* object = node ? node->GetEntityStatObj(0) : nullptr)
        {
            string file = object->GetFilePath() ? object->GetFilePath() : "";
            file.MakeLower();
            if (file.find("ladder") != string::npos && !named++) example = file;
        }
        pe_status_nparts number;
        const int all = solids[i]->GetStatus(&number);
        for (int part = 0; part < all; ++part)
        {
            Matrix34 local, world;
            local.SetIdentity();
            world.SetIdentity();
            pe_params_part params;
            params.ipart = part;
            params.pMtx3x4 = &local;
            if (!solids[i]->GetParams(&params) || !params.pPhysGeom || !params.pPhysGeom->pGeom) continue;
            ++parts;
            const phys_geometry& geometry = *params.pPhysGeom;
            const int* map = !is_unused(params.pMatMapping) && params.pMatMapping ? params.pMatMapping : geometry.pMatMapping;
            const int mats = !is_unused(params.pMatMapping) && params.pMatMapping ? params.nMats : geometry.nMats;
            bool ladder = geometry.surface_idx == surface;
            for (int m = 0; map && m < mats && !ladder; ++m) ladder = map[m] == surface;
            IStatObj* object = ladder ? static_cast<IStatObj*>(geometry.pGeom->GetForeignData(0)) : nullptr;
            if (!object) continue;
            pe_status_pos place;
            place.pMtx3x4 = &world;
            if (!solids[i]->GetStatus(&place)) continue;
            world = world * local;
            if (world.GetColumn2().GetNormalizedSafe().z < 0.85f) { ++tilted; continue; }
            const AABB box = object->GetAABB();
            const Vec3 centre = world.TransformPoint(box.GetCenter());
            ladders.push_back({ world, box, Vec2(centre.x - from.x, centre.y - from.y).GetLength() });
        }
    }
    std::sort(ladders.begin(), ladders.end(), [](const SLadder& a, const SLadder& b) { return a.distance < b.distance; });
    int usable = 0, tried = 0;
    bool good = false;
    for (const SLadder& ladder : ladders)
    {
        if (++tried > 200) break;
        if (!LadderFoot(ladder, surface, stand, look) || ++usable < wanted) continue;
        good = true;
        break;
    }
    found.Format("solids=%d parts=%d ladders=%u tilted=%d usable=%d surface=%d named=%d %s", count, parts, unsigned(ladders.size()), tilted, usable, surface, named, example.c_str());
    if (!ladders.empty())
    {
        const Vec3 near_ = ladders[0].tm.TransformPoint(ladders[0].box.GetCenter());
        string more;
        more.Format(" nearest=%.1f,%.1f,%.1f", near_.x, near_.y, near_.z);
        found += more;
    }
    return good;
}

// The server moves a player for their own window too, unlike SetWorldPos in Lua. yaw: 0 = +y, 90 = -x, 180 = -y, 270 = +x.
void GoTo(CActor* player, Vec3 to, float yaw)
{
    if (player->GetLinkedVehicle()) { CryLogAlways("[SplitTest] goto: %s must be on foot", player->GetEntity()->GetName()); return; }
    ray_hit hit;
    const bool floor = Solid(to + Vec3(0, 0, 1), Vec3(0, 0, -6), hit);
    if (floor) to.z = hit.pt.z + 0.05f;
    const float turn = DEG2RAD(yaw);
    const Vec3 ahead(-sinf(turn), cosf(turn), 0), eye = to + Vec3(0, 0, 1.6f);
    Rules()->MovePlayer(player, to, Ang3(0, 0, turn));
    LookLater(player, eye + ahead * 5, 0);
    Watch(player);
    string front = "nothing within 3 m";
    if (gEnv->pPhysicalWorld->RayWorldIntersection(eye, ahead * 3, ent_static, (geom_colltype_ray << rwi_colltype_bit) | rwi_colltype_any | 10, &hit, 1))
        front.Format("something at %.2f m, surface=%d", hit.dist, hit.surface_idx);
    ISurfaceType* ladder = gEnv->p3DEngine->GetMaterialManager()->GetSurfaceTypeManager()->GetSurfaceTypeByName("mat_ladder");
    CryLogAlways("[SplitTest] goto: %s stands at %.1f,%.1f,%.1f %s; in front: %s (a ladder is %d)", player->GetEntity()->GetName(), to.x, to.y, to.z,
        floor ? "on a floor" : "with NO floor below", front.c_str(), ladder ? int(ladder->GetId()) : -1);
}

void Border(CActor* player)
{
    Vec3 start, along;
    float inside = 0;
    if (!FindBorder(player->GetEntity()->GetWorldPos(), 2, start, along, inside)) { CryLogAlways("[SplitTest] border: no way over the edge on foot within 2000 m of %s", player->GetEntity()->GetName()); return; }
    Vec3 at = start + along * (inside - 8);
    at.z = gEnv->p3DEngine->GetTerrainElevation(at.x, at.y);
    CryLogAlways("[SplitTest] border: %s on foot at %.1f,%.1f,%.1f towards %.2f,%.2f, edge in 8 m", player->GetEntity()->GetName(), at.x, at.y, at.z, along.x, along.y);
    GoTo(player, at, RAD2DEG(atan2f(-along.x, along.y)));
}

void ToLadder(CActor* player, int wanted, const char* x, const char* y)
{
    if (player->GetLinkedVehicle()) { CryLogAlways("[SplitTest] ladder: %s must be on foot", player->GetEntity()->GetName()); return; }
    Vec3 from = player->GetEntity()->GetWorldPos();
    if (*x && *y) from = Vec3(float(atof(x)), float(atof(y)), from.z);
    Vec3 stand, look;
    string found;
    const bool good = FindLadder(from, wanted, stand, look, found);
    Watch(player);
    if (!good)
    {
        // The player's own window has a try, to see whether only the server lacks something.
        string ask;
        ask.Format("ladder %.2f %.2f %d", from.x, from.y, wanted);
        Rules()->SendFlowEvent(CCoopRules::eFlow_TestLook, player->GetEntity()->GetName(), ask);
        CryLogAlways("[SplitTest] ladder: the server finds none (%s); now %s's own window looks, see its log", found.c_str(), player->GetEntity()->GetName());
        return;
    }
    Vec3 along = look - stand;
    along.z = 0;
    Rules()->MovePlayer(player, stand, Ang3(Quat::CreateRotationVDir(along.GetNormalizedSafe())));
    LookLater(player, look, 0);
    CryLogAlways("[SplitTest] ladder: %s stands at %.1f,%.1f,%.1f (%s); press X in 3 s, then stick forward", player->GetEntity()->GetName(), stand.x, stand.y, stand.z, found.c_str());
}

void UpdateWatch(float now)
{
    if (g_lookPlayer && now >= g_lookTime)
    {
        IEntity* player = gEnv->pEntitySystem->GetEntity(g_lookPlayer);
        IEntity* item = gEnv->pEntitySystem->GetEntity(g_lookItem);
        // The item has come to rest by now.
        if (item)
        {
            AABB box;
            item->GetWorldBounds(box);
            g_lookAt = box.GetCenter();
        }
        string at;
        at.Format("%.3f %.3f %.3f %d", g_lookAt.x, g_lookAt.y, g_lookAt.z, item ? 1 : 0);
        if (player) Rules()->SendFlowEvent(CCoopRules::eFlow_TestLook, player->GetName(), at);
        g_lookPlayer = 0;
    }
    if (!g_watch) return;
    IActor* found = ActorOf(g_watch);
    if (!found || now >= g_watchUntil) { g_watch = 0; return; }
    CPlayer* player = static_cast<CPlayer*>(found);
    IItem* item = player->GetCurrentItem();
    IInventory* inventory = player->GetInventory();
    IEntityClass* grenade = gEnv->pEntitySystem->GetClassRegistry()->FindClass("explosivegrenade");
    string line;
    // Whether the server would let them grab a ladder here. It asks this again when their window sends the X.
    const bool on = static_cast<SPlayerStats*>(player->GetActorStats())->isOnLadder;
    line.Format("hands=%s ladder=%d usable=%d items=%d grenades=%d", item ? item->GetEntity()->GetClass()->GetName() : "nothing",
        on ? 1 : 0, !on && player->IsLadderUsable() ? 1 : 0, inventory ? inventory->GetCount() : 0,
        inventory && grenade ? inventory->GetAmmoCount(grenade) : 0);
    if (line == g_watched) return;
    g_watched = line;
    CryLogAlways("[SplitTest] WATCH %s %s health=%d z=%.1f", player->GetEntity()->GetName(), line.c_str(), player->GetHealth(), player->GetEntity()->GetWorldPos().z);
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
        if SplitTestSafe and not SplitTestEdge and hit.type == "punish" then
            local pos = target:GetWorldPos();
            System.LogAlways(string.format("[SplitTest] edge hit player=%s pos=%.1f,%.1f,%.1f kept off, our own check: %s", target:GetName(), pos.x, pos.y, pos.z, self:SplitTestEdgeCheck(target.id)));
            return target.actor:GetHealth() <= 0;
        end;
        if SplitTestSafe and hit.shooter and hit.shooter.actor and not hit.shooter.actor:IsPlayer() then return target.actor:GetHealth() <= 0; end;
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

#include "SplitTestVehicles.inc"

// At the very moment the game takes a player for outside the mission: does the shape in the level say so, too? If not, everything about it.
int ScriptEdgeCheck(IFunctionHandler* handler)
{
    ScriptHandle target;
    CActor* actor = handler->GetParam(1, target) ? ActorOf(EntityId(target.n)) : nullptr;
    if (!actor) return handler->EndFunction("?");
    if (Forbidden(actor->GetEntity()->GetWorldPos())) return handler->EndFunction("outside");
    static float s_next = 0;
    if (SplitScreen::Seconds() >= s_next)
    {
        s_next = SplitScreen::Seconds() + 10;
        CryLogAlways("[SplitTest] EDGE the game and our own check differ:");
        Edge(actor);
    }
    return handler->EndFunction("INSIDE");
}

void Command(IConsoleCmdArgs* args)
{
    if (!gEnv->bServer || !Rules()) return;
    const char* verb = args->GetArgCount() > 1 ? args->GetArg(1) : "";
    auto arg = [args](int index) { return args->GetArgCount() > index ? args->GetArg(index) : ""; };
    if (!stricmp(verb, "status")) Status();
    else if (!stricmp(verb, "objectives")) Objectives();
    else if (!stricmp(verb, "finish") && g_finish) CryLogAlways("[SplitTest] finish is already running (split_test stop ends it), exit step=%d", g_finishStep);
    else if (!stricmp(verb, "finish"))
    {
        g_fired.clear();
        g_finish = true;
        g_finishNext = 0;
        g_finishSince = -1;
        g_finishStep = g_finishNudges = g_finishStory = 0;
        CryLogAlways("[SplitTest] finish started");
    }
    else if (!stricmp(verb, "stop")) { g_finish = false; g_shooter = 0; CryLogAlways("[SplitTest] stopped"); }
    else if (!stricmp(verb, "end")) TraceEnd();
    else if (!stricmp(verb, "next") && *arg(2))
    {
        // What the levels' own exits do: keep the weapons, then change the level.
        CryLogAlways("[SplitTest] next: %s", arg(2));
        Rules()->StoreTeamInventory();
        Rules()->EndLevel(arg(2));
    }
    else if (!stricmp(verb, "enter") && *arg(2)) EnterByName(arg(2));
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
    else if (!stricmp(verb, "open") && *arg(2)) { if (CActor* actor = PlayerArg(arg(2))) Open(actor); }
    else if (!stricmp(verb, "aim") && *arg(2))
    {
        if (CActor* actor = PlayerArg(arg(2)))
        {
            g_aimPlayer = actor->GetEntityId();
            g_aimUntil = gEnv->pTimer->GetCurrTime() + (atof(arg(3)) > 0 ? float(atof(arg(3))) : 10.0f);
            g_aimNext = 0;
            CryLogAlways("[SplitTest] aim %s: %s", actor->GetEntity()->GetName(), g_shooter ? "at the enemy of shoot" : "no enemy, use shoot first");
        }
    }
    else if (!stricmp(verb, "sync"))
    {
        const float seconds = float(atof(arg(2)));
        string text;
        text.Format("%.1f", seconds);
        Rules()->SendFlowEvent(CCoopRules::eFlow_TestSync, "", text);
        SplitTest::Sync(seconds);
    }
    else if (!stricmp(verb, "memory") && *arg(2))
    {
        Rules()->SendFlowEvent(CCoopRules::eFlow_TestSync, "memory", arg(2));
        SplitTest::Memory(arg(2));
    }
    else if (!stricmp(verb, "ride") && *arg(2)) { if (CActor* actor = PlayerArg(arg(2))) Ride(actor); }
    else if (!stricmp(verb, "front") && *arg(2) && *arg(3))
    {
        CActor* player = PlayerArg(arg(2));
        CActor* mate = PlayerArg(arg(3));
        if (player && mate) Front(player, mate, float(atof(arg(4))), atof(arg(5)) > 0 ? float(atof(arg(5))) : 6.0f);
    }
    else if (!stricmp(verb, "weapon") && *arg(2)) { if (CActor* actor = PlayerArg(arg(2))) PlaceWeapon(actor, *arg(3) ? arg(3) : "FY71"); }
    else if (!stricmp(verb, "attach") && *arg(2) && *arg(3)) { if (CActor* actor = PlayerArg(arg(2))) Attach(actor, arg(3)); }
    else if (!stricmp(verb, "grenade") && *arg(2)) { if (CActor* actor = PlayerArg(arg(2))) GiveGrenades(actor); }
    else if (!stricmp(verb, "ladder") && *arg(2)) { if (CActor* actor = PlayerArg(arg(2))) ToLadder(actor, max(1, atoi(arg(3))), arg(4), arg(5)); }
    else if (!stricmp(verb, "goto") && args->GetArgCount() > 5)
    {
        if (CActor* actor = PlayerArg(arg(2))) GoTo(actor, Vec3(float(atof(arg(3))), float(atof(arg(4))), float(atof(arg(5)))), float(atof(arg(6))));
    }
    else if (!stricmp(verb, "flat") && *arg(2)) { if (CActor* actor = PlayerArg(arg(2))) Flat(actor); }
    else if (!stricmp(verb, "border") && *arg(2)) { if (CActor* actor = PlayerArg(arg(2))) { if (!stricmp(arg(3), "car")) Flat(actor, true); else Border(actor); } }
    else if (!stricmp(verb, "speed") && *arg(2))
    {
        if (CActor* actor = PlayerArg(arg(2)))
        {
            SplitTest::Speed(actor->GetEntity()->GetName());
            Rules()->SendFlowEvent(CCoopRules::eFlow_TestSpeed, actor->GetEntity()->GetName());
        }
    }
    // "split_test suit 2 korean": as if that player had chosen it; until their window says something else.
    else if (!stricmp(verb, "suit") && *arg(3))
    {
        if (CActor* actor = PlayerArg(arg(2))) Rules()->SetPlayerSuit(actor->GetChannelId(), SplitLook::Named(arg(3)));
    }
    else if (!stricmp(verb, "gun") && *arg(2))
    {
        if (CActor* actor = PlayerArg(arg(2)))
        {
            SplitTest::Gun(actor->GetEntity()->GetName());
            Rules()->SendFlowEvent(CCoopRules::eFlow_TestGun, actor->GetEntity()->GetName());
        }
    }
    else if (!stricmp(verb, "input") && args->GetArgCount() > 4) Input(arg(2), arg(3), arg(4));
    else if (!stricmp(verb, "subtitle") && (!stricmp(arg(2), "on") || !stricmp(arg(2), "off")))
    {
        Rules()->SendFlowEvent(CCoopRules::eFlow_TestSubtitle, "", stricmp(arg(2), "on") ? "off" : "on");
        CryLogAlways("[SplitTest] subtitle %s: see the players' logs", arg(2));
    }
    else if (!stricmp(verb, "swap") && atoi(arg(2)) > 0 && atoi(arg(3)) > 0)
    {
        string pair;
        pair.Format("%d %d", atoi(arg(2)), atoi(arg(3)));
        Rules()->SendFlowEvent(CCoopRules::eFlow_TestSwap, pair);
        CryLogAlways("[SplitTest] swap %s: see Launcher.log", pair.c_str());
    }
    else if (!stricmp(verb, "keys"))
    {
        Rules()->SendFlowEvent(CCoopRules::eFlow_TestKeys, "");
        CryLogAlways("[SplitTest] keys: see the players' logs");
    }
    else if (!stricmp(verb, "back") && *arg(2) && atof(arg(4)) > 0)
    {
        string name = "all";
        if (stricmp(arg(2), "all"))
        {
            CActor* actor = PlayerArg(arg(2));
            if (!actor) return;
            name = actor->GetEntity()->GetName();
        }
        string times;
        times.Format("%.2f %.2f", max(0.0f, float(atof(arg(3)))), float(atof(arg(4))));
        Rules()->SendFlowEvent(CCoopRules::eFlow_TestBack, name, times);
        CryLogAlways("[SplitTest] back %s: %s", name.c_str(), times.c_str());
    }
    else if (VehicleCommand(verb, arg(2), arg(3), arg(4), arg(5), arg(6))) return;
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

namespace { void StopKeys(); }
void SplitTest::Shutdown()
{
    StopKeys();
    if (Enabled() && gEnv->pSystem->IsDedicated()) gEnv->pConsole->RemoveCommand("split_test");
}

void SplitTest::Update(CCoopRules& rules)
{
    if (!Enabled() || !gEnv->bServer) return;
    // Entities belong to one level's rules: nothing goes on into the next. Only finish does, from its first step.
    static EntityId s_rules = 0;
    static string s_level;
    static float s_next = 0;
    const float now = gEnv->pTimer->GetCurrTime();
    ILevel* level = g_pGame->GetIGameFramework()->GetILevelSystem()->GetCurrentLevel();
    const string name = level && level->GetLevelInfo() ? level->GetLevelInfo()->GetName() : "";
    if (s_rules != rules.GetEntityId() || now < s_next - 5 || s_level != name)
    {
        s_level = name;
        s_rules = rules.GetEntityId();
        s_next = 0;
        g_finishNext = now + 4;
        g_finishSince = -1;
        g_finishStep = g_finishNudges = g_finishStory = 0;
        g_fallen = "";
        g_shooter = g_rider = g_protect = g_enter = g_watch = g_lookPlayer = g_aimPlayer = 0;
        g_fired.clear();
        g_seating.clear();
        g_fired_by = 0;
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
            function.sFunctionName = "SplitTestEdgeCheck";
            function.pFunctor = functor_ret(&ScriptEdgeCheck);
            script->AddFunction(function);
            gEnv->pScriptSystem->ExecuteBuffer(HitScript, strlen(HitScript));
        }
    }
    UpdateEnter(now);
    UpdateFinish(now);
    UpdateShoot(now);
    UpdateAim(now);
    UpdateRide(now);
    UpdateSeating(now);
    UpdateFired(now);
    UpdateWatch(now);
    UpdateProtect(now);
}

namespace
{
struct GunShots : IWeaponEventListener
{
    std::map<IWeapon*, int> shots;
    void OnShoot(IWeapon* weapon, EntityId, EntityId, IEntityClass*, const Vec3&, const Vec3&, const Vec3&) override { ++shots[weapon]; }
    void OnStartFire(IWeapon*, EntityId) override {}
    void OnStopFire(IWeapon*, EntityId) override {}
    void OnStartReload(IWeapon*, EntityId, IEntityClass*) override {}
    void OnEndReload(IWeapon*, EntityId, IEntityClass*) override {}
    void OnOutOfAmmo(IWeapon*, IEntityClass*) override {}
    void OnReadyToFire(IWeapon*) override {}
    void OnPickedUp(IWeapon*, EntityId, bool) override {}
    void OnDropped(IWeapon*, EntityId) override {}
    void OnMelee(IWeapon*, EntityId) override {}
    void OnStartTargetting(IWeapon*) override {}
    void OnStopTargetting(IWeapon*) override {}
    void OnSelected(IWeapon*, bool) override {}
} g_gunShots;
string g_gunPlayer;
float g_gunSince = 0, g_gunNext = 0;
int g_gunStage = 0;

// What could keep a press from the vehicle: where the pad's aim and fire are bound, and the filters in force.
void LogGunInput(IActor* actor, IVehicle* vehicle)
{
    IActionMapManager* manager = g_pGame->GetIGameFramework()->GetIActionMapManager();
    IActionMapIteratorPtr maps = manager->CreateActionMapIterator();
    while (IActionMap* map = maps ? maps->Next() : nullptr)
        for (const char* action : { "attack1", "attack1_xi", "xi_v_rotateyaw", "xi_v_rotatepitch", "xi_rotateyaw", "v_rotateyaw", "v_changeseat", "v_changeseat1", "v_changeseat2" })
        {
            const char* keys[4] = {};
            SActionMapBindInfo info = {};
            info.keys = keys;
            if (!map->GetBindInfo(ActionId(action), info, 4) || info.nKeys <= 0) continue;
            string all;
            for (int i = 0; i < info.nKeys && i < 4; ++i) { all += " "; all += keys[i] ? keys[i] : "-"; }
            CryLogAlways("[SplitTest] GUN map=%s enabled=%d action=%s keys=%s", map->GetName(), map->Enabled() ? 1 : 0, action, all.c_str());
        }
    IActionFilterIteratorPtr filters = manager->CreateActionFilterIterator();
    while (IActionFilter* filter = filters ? filters->Next() : nullptr)
        if (filter->Enabled()) CryLogAlways("[SplitTest] GUN filter on: %s", filter->GetName());
    CryLogAlways("[SplitTest] GUN vehicle=%s frozen=%d thirdperson=%d", vehicle->GetEntity()->GetName(), static_cast<CActor*>(actor)->IsFrozen() ? 1 : 0, actor->IsThirdPerson() ? 1 : 0);
}

void LogGun(IVehicle* vehicle, IVehicleSeat* seat, float at)
{
    bool any = false;
    for (int i = 0; i < vehicle->GetWeaponCount(); ++i)
    {
        const EntityId id = vehicle->GetWeaponId(i);
        if (!SplitTurret::HasWeapon(vehicle, seat, id)) continue;
        IItem* item = g_pGame->GetIGameFramework()->GetIItemSystem()->GetItem(id);
        IWeapon* weapon = item ? item->GetIWeapon() : nullptr;
        if (!weapon) continue;
        any = true;
        if (!g_gunShots.shots.count(weapon))
        {
            g_gunShots.shots[weapon] = 0;
            weapon->RemoveEventListener(&g_gunShots);
            weapon->AddEventListener(&g_gunShots, "SplitTestGun");
        }
        IVehiclePart* part = vehicle->GetWeaponParentPart(id);
        const Ang3 angles = part ? Ang3(Matrix33(part->GetLocalTM(false))) : Ang3(ZERO);
        IFireMode* mode = weapon->GetFireMode(weapon->GetCurrentFireMode());
        CryLogAlways("[SplitTest] GUN t=%.1f seat=%d(%s) driver=%d gunner=%d weapon=%s part=%s yaw=%.1f pitch=%.1f shots=%d firing=%d canfire=%d ammo=%d lowered=%d current=%d",
            at, int(seat->GetSeatId()), seat->GetSeatName(), seat->IsDriver() ? 1 : 0, seat->IsGunner() ? 1 : 0, item->GetEntity()->GetClass()->GetName(),
            part ? part->GetName().c_str() : "none", RAD2DEG(angles.z), RAD2DEG(angles.x), g_gunShots.shots[weapon], mode && mode->IsFiring() ? 1 : 0,
            mode && mode->CanFire() ? 1 : 0, mode && mode->GetAmmoType() ? vehicle->GetAmmoCount(mode->GetAmmoType()) : -1,
            static_cast<CWeapon*>(weapon)->IsWeaponLowered() ? 1 : 0, SplitTurret::CurrentWeapon(vehicle, seat->GetPassenger()) == id ? 1 : 0);
    }
    if (!any) CryLogAlways("[SplitTest] GUN t=%.1f seat=%d(%s) driver=%d gunner=%d has no weapon", at, int(seat->GetSeatId()), seat->GetSeatName(),
        seat->IsDriver() ? 1 : 0, seat->IsGunner() ? 1 : 0);
}

// The same press as from the pad, but handed to the vehicle: right stick to the right and fire.
void PressGun(IActor* actor, IVehicle* vehicle, bool down)
{
    IVehicleClient* client = g_pGame->GetIGameFramework()->GetIVehicleSystem()->GetVehicleClient();
    if (!client) return;
    client->OnAction(vehicle, actor->GetEntityId(), ActionId("xi_v_rotateyaw"), eAAM_Always, down ? 1.0f : 0.0f);
    client->OnAction(vehicle, actor->GetEntityId(), g_pGame->Actions().attack1, down ? eAAM_OnPress : eAAM_OnRelease, down ? 1.0f : 0.0f);
}
}

static void AskSilentGun(IActor* actor, IVehicle* vehicle, EntityId id)
{
    IItem* item = g_pGame->GetIGameFramework()->GetIItemSystem()->GetItem(id);
    CWeapon* weapon = item && item->GetIWeapon() ? static_cast<CWeapon*>(item->GetIWeapon()) : nullptr;
    if (!weapon || g_gunShots.shots[weapon]) return;
    const Vec3 gun = item->GetEntity()->GetWorldPos();
    const char* name = item->GetEntity()->GetClass()->GetName();
    CryLogAlways("[SplitTest] GUN silent: %s destroyed=%d owner=%u player=%u health=%d playercanfire=%d busy=%d vehicle damage=%.2f destroyed=%d submerged=%.2f underwater=%d", name,
        weapon->IsDestroyed() ? 1 : 0, unsigned(weapon->GetOwnerId()), unsigned(actor->GetEntityId()), actor->GetHealth(), static_cast<CActor*>(actor)->CanFire() ? 1 : 0, weapon->IsBusy() ? 1 : 0,
        vehicle->GetDamageRatio(), vehicle->IsDestroyed() ? 1 : 0, vehicle->GetStatus().submergedRatio, gEnv->p3DEngine->IsUnderWater(gun) ? 1 : 0);
    weapon->StartFire();
    IFireMode* mode = weapon->GetFireMode(weapon->GetCurrentFireMode());
    CryLogAlways("[SplitTest] GUN pressed the weapon itself: %s firing=%d shots=%d", name, mode && mode->IsFiring() ? 1 : 0, g_gunShots.shots[weapon]);
    weapon->StopFire();
}

void SplitTest::Gun(const char* player)
{
    if (!Enabled()) return;
    g_gunPlayer = player;
    g_gunSince = gEnv->pTimer->GetCurrTime();
    g_gunNext = 0;
    g_gunStage = 0;
    g_gunShots.shots.clear();
}

void SplitTest::UpdateGun()
{
    if (g_gunPlayer.empty()) return;
    const float now = gEnv->pTimer->GetCurrTime();
    const float at = now - g_gunSince;
    IEntity* entity = gEnv->pEntitySystem->FindEntityByName(g_gunPlayer.c_str());
    IActor* actor = entity ? ActorOf(entity->GetId()) : nullptr;
    const bool mine = actor && !gEnv->bServer && actor == g_pGame->GetIGameFramework()->GetClientActor();
    IVehicle* vehicle = actor && (gEnv->bServer || mine) ? actor->GetLinkedVehicle() : nullptr;
    IVehicleSeat* seat = vehicle ? vehicle->GetSeatForPassenger(actor->GetEntityId()) : nullptr;
    if (!seat || at > 12 || at < 0)
    {
        if (!seat && (gEnv->bServer || mine)) CryLogAlways("[SplitTest] GUN %s sits in no vehicle", g_gunPlayer.c_str());
        if (mine) SplitScreen::TestHoldAim(0);
        g_gunPlayer.clear();
        return;
    }
    if (now >= g_gunNext)
    {
        g_gunNext = now + 0.5f;
        LogGun(vehicle, seat, at);
    }
    // A gun that stays silent: who refuses? The same press to the weapon itself, past the vehicle, and what its own checks look at.
    static bool s_direct = false, s_second = false;
    if (at < 6.5f) s_direct = s_second = false;
    else if (mine && !s_direct && at < 8)
    {
        s_direct = true;
        AskSilentGun(actor, vehicle, SplitTurret::CurrentWeapon(vehicle, actor->GetEntityId()));
    }
    else if (mine && !s_second && at >= 10.7f)
    {
        s_second = true;
        for (int i = 0; i < vehicle->GetWeaponCount(); ++i)
        {
            const EntityId id = vehicle->GetWeaponId(i);
            if (SplitTurret::HasWeapon(vehicle, seat, id) && id != SplitTurret::CurrentWeapon(vehicle, actor->GetEntityId())) AskSilentGun(actor, vehicle, id);
        }
    }
    const int stage = at < 1 ? 0 : at < 4 ? 1 : at < 5 ? 2 : at < 8 ? 3 : at < 9 ? 4 : at < 11 ? 5 : 6;
    if (!mine || stage == g_gunStage) return;
    g_gunStage = stage;
    CryLogAlways("[SplitTest] GUN %s", stage == 1 ? "presses on the pad" : stage == 3 ? "presses straight to the vehicle" : stage == 5 ? "presses the button of the second weapon" : "lets go");
    if (stage == 1) { LogGunInput(actor, vehicle); SplitScreen::TestHoldAim(3); }
    if (stage == 3) PressGun(actor, vehicle, true);
    if (stage == 4) PressGun(actor, vehicle, false);
    if (stage == 5) SplitScreen::TestHoldAim(2, true);
}

namespace
{
struct KeyCount : IInputEventListener
{
    int keyboard = 0, mouse = 0, pad = 0;
    bool OnInputEvent(const SInputEvent& event) override
    {
        if (event.deviceId == eDI_Keyboard) ++keyboard;
        else if (event.deviceId == eDI_Mouse) ++mouse;
        else if (event.deviceId == eDI_XI) ++pad;
        return false;
    }
} g_keyCount;

const int KeyMouseTurn = -1, KeyClick = -2, KeyMouseBack = -3;
struct SKeyStep { float from, to; int scan; const char* what; };
const SKeyStep KeySteps[] = {
    { 1, 3, 0x11, "W: walk" }, { 3.5f, 4.5f, KeyMouseTurn, "mouse: turn right" }, { 5, 6, KeyClick, "left button: fire" },
    { 6.5f, 6.7f, 0x39, "Space: jump" }, { 7.5f, 7.7f, 0x0F, "Tab: map open" }, { 9, 9.2f, 0x0F, "Tab: map closed" },
    { 10.5f, 10.7f, 0x21, "F: into or out of the vehicle" }, { 13, 13.6f, 0x11, "W: drive or walk" }, { 14.5f, 15.1f, 0x1F, "S: back" }, { 16.5f, 17.5f, KeyMouseTurn, "mouse: turn right" },
    { 18, 18.5f, KeyClick, "left button: fire" }, { 18.7f, 20.1f, KeyMouseBack, "mouse: look at the vehicle, else turn back" }, { 20.2f, 20.4f, 0x21, "F: out of or into the vehicle" },
    { 22, 22.1f, 0x01, "Esc: menu open" }, { 24, 24.1f, 0x01, "Esc: menu closed" } };
const int KeyStepCount = sizeof(KeySteps) / sizeof(KeySteps[0]);
bool g_keys = false;
bool g_keyDown[KeyStepCount], g_keyDone[KeyStepCount];
float g_keysSince = 0, g_keysNext = 0, g_keysTurnNext = 0, g_keysMoved = 0;
int g_keysMissed = 0, g_keysVehicle = 0, g_keysMenu = 0;
Vec3 g_keysPos;
EntityId g_keysCar = 0;               // the vehicle they last sat in

// Turns the view with the mouse towards the vehicle they got out of, as a player does before pressing F again.
void KeyLookBack()
{
    IEntity* car = g_keysCar ? gEnv->pEntitySystem->GetEntity(g_keysCar) : nullptr;
    if (!car) { SplitScreen::TestMouse(-20, 0); return; }
    AABB box;
    car->GetWorldBounds(box);
    const CCamera& camera = gEnv->pSystem->GetViewCamera();
    const Vec3 to = (box.GetCenter() - camera.GetPosition()).GetNormalizedSafe(Vec3(0, 1, 0));
    const Vec3 view = camera.GetViewdir();
    float right = RAD2DEG(atan2f(view.y, view.x) - atan2f(to.y, to.x));
    if (right > 180) right -= 360;
    if (right < -180) right += 360;
    const float down = RAD2DEG(asinf(clamp_tpl(view.z, -1.0f, 1.0f)) - asinf(clamp_tpl(to.z, -1.0f, 1.0f)));
    SplitScreen::TestMouse(int(clamp_tpl(right * 3, -60.0f, 60.0f)), int(clamp_tpl(down * 3, -60.0f, 60.0f)));
}

void KeyRelease(int i)
{
    if (!g_keyDown[i]) return;
    g_keyDown[i] = false;
    if (KeySteps[i].scan == KeyClick) SplitScreen::TestClick(false);
    else if (KeySteps[i].scan > 0) SplitScreen::TestKey(KeySteps[i].scan, false);
}

void StopKeys()
{
    if (!g_keys) return;
    g_keys = false;
    for (int i = 0; i < KeyStepCount; ++i) KeyRelease(i);
    if (gEnv->pInput) gEnv->pInput->RemoveEventListener(&g_keyCount);
}

int CountShots(IWeapon* weapon)
{
    if (weapon && !g_gunShots.shots.count(weapon))
    {
        g_gunShots.shots[weapon] = 0;
        weapon->RemoveEventListener(&g_gunShots);
        weapon->AddEventListener(&g_gunShots, "SplitTestGun");
    }
    int all = 0;
    for (const auto& shots : g_gunShots.shots) all += shots.second;
    return all;
}
}

void SplitTest::Keys()
{
    if (!Enabled() || gEnv->bServer || !gEnv->pInput) return;
    StopKeys();
    g_keys = true;
    g_keysSince = SplitScreen::Seconds();
    g_keysNext = g_keysTurnNext = g_keysMoved = 0;
    g_keysMissed = g_keysVehicle = g_keysMenu = 0;
    g_keysCar = 0;
    g_keysPos = Vec3(ZERO);
    for (int i = 0; i < KeyStepCount; ++i) g_keyDown[i] = g_keyDone[i] = false;
    g_gunShots.shots.clear();
    g_keyCount.keyboard = g_keyCount.mouse = g_keyCount.pad = 0;
    gEnv->pInput->AddEventListener(&g_keyCount);
    CryLogAlways("[SplitTest] KEYS start: this window %s", SplitScreen::KeyboardPlayer() ? "presses the keys" : "must receive none of them");
}

void SplitTest::UpdateKeys()
{
    if (!g_keys) return;
    const float now = SplitScreen::Seconds();
    const float at = now - g_keysSince;
    if (SplitScreen::KeyboardPlayer())
        for (int i = 0; i < KeyStepCount; ++i)
        {
            const SKeyStep& step = KeySteps[i];
            if (at >= step.to) { KeyRelease(i); continue; }
            if (at < step.from) continue;
            if (!g_keyDone[i])
            {
                g_keyDone[i] = true;
                g_keyDown[i] = step.scan == KeyMouseTurn || step.scan == KeyMouseBack ? SplitScreen::TestMouse(1, 0) : step.scan == KeyClick ? SplitScreen::TestClick(true) : SplitScreen::TestKey(step.scan, true);
                if (!g_keyDown[i]) ++g_keysMissed;
                CryLogAlways("[SplitTest] KEYS t=%.1f %s%s", at, step.what, g_keyDown[i] ? "" : " NOT SENT (window not in front?)");
            }
            if ((step.scan == KeyMouseTurn || step.scan == KeyMouseBack) && g_keyDown[i] && now >= g_keysTurnNext)
            {
                g_keysTurnNext = now + 0.05f;
                if (step.scan == KeyMouseTurn) SplitScreen::TestMouse(20, 0);
                else KeyLookBack();
            }
        }

    CActor* actor = static_cast<CActor*>(g_pGame->GetIGameFramework()->GetClientActor());
    IVehicle* vehicle = actor ? actor->GetLinkedVehicle() : nullptr;
    IItem* item = !actor ? nullptr : vehicle ? g_pGame->GetIGameFramework()->GetIItemSystem()->GetItem(SplitTurret::CurrentWeapon(vehicle, actor->GetEntityId())) : actor->GetCurrentItem();
    const int shots = CountShots(item ? item->GetIWeapon() : nullptr);
    const bool menu = g_pGame->GetMenu() && g_pGame->GetMenu()->IsActive();
    if (vehicle) { ++g_keysVehicle; g_keysCar = vehicle->GetEntityId(); }
    if (menu) ++g_keysMenu;
    if (now >= g_keysNext && actor)
    {
        g_keysNext = now + 1;
        const Vec3 pos = actor->GetEntity()->GetWorldPos();
        if (!g_keysPos.IsZero()) g_keysMoved += pos.GetDistance(g_keysPos);
        g_keysPos = pos;
        const Vec3 view = gEnv->pSystem->GetViewCamera().GetViewdir();
        CryLogAlways("[SplitTest] KEYS t=%.1f pos=%.1f,%.1f,%.1f yaw=%.0f shots=%d vehicle=%s menu=%d received keyboard=%d mouse=%d pad=%d",
            at, pos.x, pos.y, pos.z, RAD2DEG(atan2f(-view.x, view.y)), shots, vehicle ? vehicle->GetEntity()->GetName() : "none", menu ? 1 : 0,
            g_keyCount.keyboard, g_keyCount.mouse, g_keyCount.pad);
    }
    if (at < 26) return;
    const bool owner = SplitScreen::KeyboardPlayer();
    const bool good = owner ? !g_keysMissed && g_keyCount.keyboard && g_keyCount.mouse : !g_keyCount.keyboard && !g_keyCount.mouse;
    CryLogAlways("[SplitTest] KEYS result %s: %s moved=%.1f shots=%d vehicle=%d menu=%d not sent=%d received keyboard=%d mouse=%d pad=%d", good ? "OK" : "FAIL",
        owner ? "keyboard player" : "pad player", g_keysMoved, shots, g_keysVehicle ? 1 : 0, g_keysMenu ? 1 : 0, g_keysMissed,
        g_keyCount.keyboard, g_keyCount.mouse, g_keyCount.pad);
    StopKeys();
}

void SplitTest::Speed(const char* player)
{
    if (!Enabled()) return;
    g_speedPlayer = player;
    g_speedNext = 0;
    g_speedUntil = gEnv->pTimer->GetCurrTime() + 10;
}

namespace
{
Vec3 g_viewAt = Vec3(ZERO);
bool g_viewItem = false;
int g_viewLines = 0;
float g_viewNext = 0;
bool g_viewTurn = false;              // the view is still to be turned
}

// Each window: what does this player see of the enemy that the server counts as dead?
void SplitTest::Enemy(const char* name)
{
    if (!Enabled() || gEnv->bServer) return;
    IEntity* entity = gEnv->pEntitySystem->FindEntityByName(name);
    CActor* actor = entity ? ActorOf(entity->GetId()) : nullptr;
    if (!actor) { CryLogAlways("[SplitTest] ENEMY %s in this window: not there", name); return; }
    const Vec3 at = entity->GetWorldPos();
    const SActorStats* stats = actor->GetActorStats();
    CryLogAlways("[SplitTest] ENEMY %s in this window: health=%d ragdoll=%d hidden=%d pos=%.1f,%.1f,%.1f", name, actor->GetHealth(), stats && stats->isRagDoll ? 1 : 0, entity->IsHidden() ? 1 : 0, at.x, at.y, at.z);
}

void SplitTest::Look(const char* player, const char* what)
{
    IActor* local = g_pGame->GetIGameFramework()->GetClientActor();
    if (!Enabled() || gEnv->bServer || !local || stricmp(player, local->GetEntity()->GetName())) return;
    int item = 0, wanted = 1;
    Vec3 from(ZERO);
    char accessory[64] = {};
    if (sscanf(what, "attach %63s", accessory) == 1)
    {
        IItem* held = static_cast<CActor*>(local)->GetCurrentItem();
        CWeapon* weapon = held ? static_cast<CWeapon*>(held->GetIWeapon()) : nullptr;
        CryLogAlways("[SplitTest] ATTACH %s asked for %s", accessory, weapon ? weapon->GetEntity()->GetClass()->GetName() : "no weapon");
        if (weapon) weapon->SwitchAccessory(accessory);
        return;
    }
    if (sscanf(what, "ladder %f %f %d", &from.x, &from.y, &wanted) == 3)
    {
        Vec3 stand, look;
        string found;
        const bool good = FindLadder(from, wanted, stand, look, found);
        CryLogAlways("[SplitTest] LADDER %s in this window (%s)", good ? "found" : "none", found.c_str());
        if (!good) return;
        Vec3 along = look - stand;
        along.z = 0;
        local->GetEntity()->SetWorldTM(Matrix34::Create(Vec3(1, 1, 1), Quat::CreateRotationVDir(along.GetNormalizedSafe()), stand));
        g_viewAt = look;
        g_viewItem = false;
        g_viewTurn = true;
        g_viewLines = 6;
        g_viewNext = gEnv->pTimer->GetCurrTime() + 1.5f;
        return;
    }
    if (sscanf(what, "%f %f %f %d", &g_viewAt.x, &g_viewAt.y, &g_viewAt.z, &item) != 4) return;
    g_viewItem = item != 0;
    CPlayer* actor = static_cast<CPlayer*>(local);
    SMovementState state;
    actor->GetMovementController()->GetMovementState(state);
    actor->SetViewRotation(Quat::CreateRotationVDir((g_viewAt - state.eyePosition).GetNormalizedSafe()));
    g_viewLines = 6;
    g_viewNext = gEnv->pTimer->GetCurrTime() + 0.5f;
}

// What this window makes of it: how far off the view is, and whether X would do anything here.
void SplitTest::UpdateLook()
{
    if (!g_viewLines || gEnv->bServer || gEnv->pTimer->GetCurrTime() < g_viewNext) return;
    CPlayer* actor = static_cast<CPlayer*>(g_pGame->GetIGameFramework()->GetClientActor());
    if (!actor || !actor->GetMovementController()) { g_viewLines = 0; g_viewTurn = false; return; }
    SMovementState state;
    actor->GetMovementController()->GetMovementState(state);
    if (g_viewTurn)
    {
        g_viewTurn = false;
        g_viewNext = gEnv->pTimer->GetCurrTime() + 0.5f;
        actor->SetViewRotation(Quat::CreateRotationVDir((g_viewAt - state.eyePosition).GetNormalizedSafe()));
        return;
    }
    --g_viewLines;
    g_viewNext = gEnv->pTimer->GetCurrTime() + 1.0f;
    const Vec3 to = g_viewAt - state.eyePosition;
    const float off = (to - state.eyeDirection * to.Dot(state.eyeDirection)).GetLength();
    COffHand* hand = static_cast<COffHand*>(actor->GetItemByClass(CItem::sOffHandClass));
    IItem* held = actor->GetCurrentItem();
    if (g_viewItem)
        CryLogAlways("[SplitTest] LOOK item distance=%.2f off=%.2f (below 0.45) offhand=%d pickup=%d hands=%s", to.GetLength(), off, hand ? hand->GetOffHandState() : -1,
            hand ? hand->CanPerformPickUp(actor) : -1, held ? held->GetEntity()->GetClass()->GetName() : "nothing");
    else
        CryLogAlways("[SplitTest] LOOK ladder distance=%.2f off=%.2f offhand=%d usable=%d on=%d hands=%s", to.GetLength(), off, hand ? hand->GetOffHandState() : -1,
            actor->IsLadderUsable() ? 1 : 0, static_cast<SPlayerStats*>(actor->GetActorStats())->isOnLadder ? 1 : 0, held ? held->GetEntity()->GetClass()->GetName() : "nothing");
}

void SplitTest::HoldBack(const char* player, const char* times)
{
    IActor* local = g_pGame->GetIGameFramework()->GetClientActor();
    if (!Enabled() || !local || (stricmp(player, "all") && stricmp(player, local->GetEntity()->GetName()))) return;
    float after = 0, hold = 0;
    if (sscanf(times, "%f %f", &after, &hold) != 2) return;
    SplitScreen::TestHoldBack(after, hold);
    CryLogAlways("[SplitTest] BACK will be held in %.1f s for %.1f s", after, hold);
}

namespace
{
long long PcClock();
struct Cost { long long sum = 0, frame = 0, worst = 0; } g_cost[SplitCost::P_Count];
std::vector<float> g_frameTimes;
double Milliseconds(long long ticks)
{
    static const double s_perMillisecond = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return f.QuadPart / 1000.0; }();
    return ticks / s_perMillisecond;
}
long long Ticks()
{
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    return now.QuadPart;
}

// The renderer answers with the place of the number, not with the number (as the game's own IronSight.cpp reads it). Up to test178 the
// place itself was written down: always 899 MB, for everything.
float RendererNumber(int query)
{
    const void* place = gEnv->pRenderer->EF_Query(query);
    MEMORY_BASIC_INFORMATION page;
    if (!place || !VirtualQuery(place, &page, sizeof(page)) || page.State != MEM_COMMIT || (page.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return -1;
    return float(*static_cast<const unsigned*>(place));
}

void CostLine(float seconds)
{
    static const char* const names[SplitCost::P_Count] = { "game", "rules", "seen", "views", "vehicles", "test", "draw", "pad" };
    if (g_frameTimes.empty()) return;
    std::sort(g_frameTimes.begin(), g_frameTimes.end());
    const size_t count = g_frameTimes.size();
    string parts;
    for (int i = 0; i < SplitCost::P_Count; ++i)
    {
        string one;
        one.Format(" %s=%.3f/%.1f", names[i], Milliseconds(g_cost[i].sum) / count, Milliseconds(g_cost[i].worst));
        parts += one;
        g_cost[i] = Cost();
    }
    // What one line in the log takes: this one's predecessor.
    static double s_line = 0;
    const long long before = Ticks();
    CryLogAlways("[SplitTest] COST seconds=%.0f frames=%u middle=%.1fms p95=%.1fms p99=%.1fms logline=%.3fms%s", seconds, unsigned(count), g_frameTimes[count / 2] * 1000,
        g_frameTimes[count * 95 / 100] * 1000, g_frameTimes[count * 99 / 100] * 1000, s_line, parts.c_str());
    s_line = Milliseconds(Ticks() - before);
    g_frameTimes.clear();
}
}

long long SplitCost::Clock() { return SplitTest::Enabled() ? Ticks() : 0; }
void SplitCost::Add(Part part, long long since)
{
    const long long took = Ticks() - since;
    g_cost[part].sum += took;
    g_cost[part].frame += took;
}

void SplitTest::UpdateFrames()
{
    if (!Enabled()) return;
    if (gEnv->bClient && !gEnv->bServer)
    {
        // What this player's own window has in the hands, at every change.
        static string s_hands = "?";
        CActor* actor = static_cast<CActor*>(g_pGame->GetIGameFramework()->GetClientActor());
        IItem* item = actor ? actor->GetCurrentItem() : nullptr;
        const string hands = !actor ? "no player" : item ? item->GetEntity()->GetClass()->GetName() : "nothing";
        if (hands != s_hands)
        {
            s_hands = hands;
            IItem* away = actor ? actor->GetHolsteredItem() : nullptr;
            SYSTEMTIME clock;
            GetLocalTime(&clock);
            CryLogAlways("[SplitTest] HANDS %s health=%d vehicle=%d scene=%d away=%s time=%02d:%02d:%02d.%03d", hands.c_str(), actor ? actor->GetHealth() : 0,
                actor && actor->GetLinkedVehicle() ? 1 : 0, SplitScreen::CinemaOn() || g_pGame->GetIGameFramework()->GetIViewSystem()->IsPlayingCutScene() ? 1 : 0,
                away ? away->GetEntity()->GetClass()->GetName() : "none", clock.wHour, clock.wMinute, clock.wSecond, clock.wMilliseconds);
        }
        // The sight on it, and whether they look through it.
        static string s_sight;
        string sight;
        if (CWeapon* weapon = item ? static_cast<CWeapon*>(item->GetIWeapon()) : nullptr)
        {
            const char* on = "none";
            for (const char* scope : { "SniperScope", "AssaultScope", "Reflex" }) if (weapon->GetAccessory(scope)) on = scope;
            sight.Format("%s sight=%s zoomed=%d", hands.c_str(), on, weapon->IsZoomed() ? 1 : 0);
        }
        if (sight != s_sight)
        {
            s_sight = sight;
            CryLogAlways("[SplitTest] SIGHT %s", sight.c_str());
        }
    }
    static float s_since = -1, s_last = 0, s_slowest = 0;
    static int s_frames = 0, s_slow = 0;
    const float now = SplitScreen::Seconds();
    if (s_since < 0) { s_since = s_last = now; return; }
    const float took = now - s_last;
    s_last = now;
    ++s_frames;
    s_slowest = max(s_slowest, took);
    if (g_frameTimes.size() < 60000) g_frameTimes.push_back(took);
    // A pause that players would feel, and which of our parts was in it. A chapter that loads says it too.
    if (took > 0.25f)
        CryLogAlways("[SplitTest] PAUSE %.0fms game=%.0f rules=%.0f test=%.0f draw=%.0f pad=%.0f pc=%.1f", took * 1000, Milliseconds(g_cost[SplitCost::P_Game].frame),
            Milliseconds(g_cost[SplitCost::P_Rules].frame), Milliseconds(g_cost[SplitCost::P_Test].frame), Milliseconds(g_cost[SplitCost::P_Draw].frame),
            Milliseconds(g_cost[SplitCost::P_Pad].frame), PcClock() / 1000.0);
    for (Cost& cost : g_cost) { if (cost.frame > cost.worst) cost.worst = cost.frame; cost.frame = 0; }
    if (took > 0.05f) ++s_slow;
    // At every new drawing size (a scene, somebody joins or leaves, another layout), 2 s after the change.
    static int s_width = 0, s_height = 0;
    static float s_sizeAt = 0;
    static bool s_sizeLogged = true;
    const bool scene = SplitScreen::CinemaOn();
    if (gEnv->pRenderer && (gEnv->pRenderer->GetWidth() != s_width || gEnv->pRenderer->GetHeight() != s_height))
    {
        s_width = gEnv->pRenderer->GetWidth();
        s_height = gEnv->pRenderer->GetHeight();
        s_sizeAt = now;
        s_sizeLogged = false;
    }
    if (!s_sizeLogged && now - s_sizeAt > 2 && gEnv->bClient && !gEnv->bServer)
    {
        s_sizeLogged = true;
        string all;
        for (const char* name : { "r_Width", "r_Height", "r_Fullscreen", "r_VSync", "r_FSAA", "r_Driver", "sys_spec", "sys_spec_GameEffects", "sys_spec_MotionBlur",
            "sys_spec_ObjectDetail", "sys_spec_Particles", "sys_spec_Physics", "sys_spec_PostProcessing", "sys_spec_Shading", "sys_spec_Shadows", "sys_spec_Sound",
            "sys_spec_Texture", "sys_spec_VolumetricEffects", "sys_spec_Water", "sys_MaxFPS", "s_SoundEnable", "s_NumChannels" })
            if (ICVar* var = gEnv->pConsole->GetCVar(name))
            {
                string one;
                one.Format(" %s=%s", name, var->GetString());
                all += one;
            }
        CryLogAlways("[SplitTest] SETTINGS scene=%d drawn=%dx%d%s", scene ? 1 : 0, s_width, s_height, all.c_str());
    }
    if (now - s_since < 30) return;
    // Where the memory goes: the whole process, and the parts that the engine tells about. clock = its own clock, pc = since the PC's start.
    PROCESS_MEMORY_COUNTERS_EX memory = {};
    memory.cb = sizeof(memory);
    GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory), sizeof(memory));
    const float mega = 1048576.0f;
    string drawn;
    if (gEnv->bClient && !gEnv->bServer && gEnv->pRenderer)
        drawn.Format(" textures=%.0fMB meshes=%.0fMB meshsystem=%.0fMB meshcount=%.0f", RendererNumber(EFQ_Alloc_APITextures) / mega, RendererNumber(EFQ_Alloc_APIMesh) / mega,
            RendererNumber(EFQ_Alloc_Mesh_SysMem) / mega, RendererNumber(EFQ_Mesh_Count));
    string engine;
    engine.Format(" engine=%.0fMB", gEnv->pSystem->GetUsedMemory() / mega);
    drawn += engine;
    CryLogAlways("[SplitTest] FRAMES fps=%.1f slowest=%.0fms over50ms=%d entities=%u lua=%.1fMB private=%.0fMB%s sound=%dMB clock=%.0f pc=%.0f", s_frames / (now - s_since), s_slowest * 1000, s_slow,
        unsigned(gEnv->pEntitySystem->GetNumEntities()), gEnv->pScriptSystem->GetScriptAllocSize() / mega, memory.PrivateUsage / mega, drawn.c_str(),
        gEnv->pSoundSystem ? gEnv->pSoundSystem->GetMemoryUsageInMB() : 0, gEnv->pTimer->GetAsyncTime().GetSeconds(), PcClock() / 1000.0);
    CostLine(now - s_since);
    s_since = now;
    s_frames = s_slow = 0;
    s_slowest = 0;
}

void SplitTest::UpdateSpeed()
{
    if (g_speedPlayer.empty()) return;
    const float now = gEnv->pTimer->GetCurrTime();
    if (now > g_speedUntil || g_speedUntil > now + 11) { g_speedPlayer.clear(); return; }
    if (now < g_speedNext) return;
    g_speedNext = now + 1;
    // The server follows the player; of the clients only that player's own.
    IActor* local = gEnv->bServer ? nullptr : g_pGame->GetIGameFramework()->GetClientActor();
    IEntity* entity = gEnv->pEntitySystem->FindEntityByName(g_speedPlayer.c_str());
    IActor* actor = entity ? ActorOf(entity->GetId()) : nullptr;
    if (actor && (gEnv->bServer || actor == local)) LogSpeed(actor);
}

// ---- What the server and every window have at the same moments (split_test sync)

namespace
{
FILE* g_syncFile = nullptr;
long long g_syncUntil = 0, g_syncSlot = 0;

// The same in every process of this PC.
long long PcClock()
{
    static LARGE_INTEGER s_rate = {};
    if (!s_rate.QuadPart) QueryPerformanceFrequency(&s_rate);
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    return now.QuadPart / s_rate.QuadPart * 1000 + now.QuadPart % s_rate.QuadPart * 1000 / s_rate.QuadPart;
}

// Entity ids differ between server and windows. What the level placed has a GUID, everything else its name.
string SyncKey(IEntity* entity)
{
    string key;
    key.Format("%s#%llx", entity->GetName(), entity->GetGuid());
    key.replace(' ', '_');
    return key.empty() ? string("?") : key;
}

const char* InHands(CActor* actor)
{
    IItem* item = actor->GetCurrentItem();
    return item ? item->GetEntity()->GetClass()->GetName() : "nothing";
}

void WriteActors()
{
    IActorIteratorPtr actors = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
    while (IActor* found = actors->Next())
    {
        CActor* actor = static_cast<CActor*>(found);
        IEntity* entity = actor->GetEntity();
        if (!entity) continue;
        const Vec3 at = entity->GetWorldPos();
        IVehicle* vehicle = actor->GetLinkedVehicle();
        IVehicleSeat* seat = vehicle ? vehicle->GetSeatForPassenger(entity->GetId()) : nullptr;
        if (actor->IsPlayer())
        {
            CNanoSuit* suit = static_cast<CPlayer*>(actor)->GetNanoSuit();
            // A teammate's health as this player sees it (name tag and list use the server's own value, CCoopRules::UpdateHealthSync).
            // The engine's copy in the window can be seconds late (test179: 100 for 64) and stands at the end of the line. Dead or alive
            // is always the engine's.
            const int inside = int(actor->GetHealth());
            int health = inside, shown = 0;
            if (gEnv->bClient && !gEnv->bServer && inside > 0 && actor != g_pGame->GetIGameFramework()->GetClientActor())
                if (auto* storage = g_pGame->GetSynchedStorage())
                    if (storage->GetEntityValue(entity->GetId(), 32090, shown) && shown > 0) health = shown;
            fprintf(g_syncFile, "P %s %.2f %.2f %.2f %d %d %.0f %s %s %d %d %d %d\n", SyncKey(entity).c_str(), at.x, at.y, at.z, health,
                suit ? int(suit->GetMode()) : -1, Energy(actor), InHands(actor), vehicle ? SyncKey(vehicle->GetEntity()).c_str() : "none", seat ? int(seat->GetSeatId()) : 0,
                actor->GetSpectatorMode() ? 1 : 0, actor == g_pGame->GetIGameFramework()->GetClientActor() ? 1 : 0, inside);
        }
        else
            fprintf(g_syncFile, "A %s %.2f %.2f %.2f %d %d %s %s\n", SyncKey(entity).c_str(), at.x, at.y, at.z, actor->GetHealth() > 0 ? 1 : 0,
                entity->IsHidden() ? 1 : 0, InHands(actor), vehicle ? SyncKey(vehicle->GetEntity()).c_str() : "none");
    }
}

void WriteVehicles()
{
    IVehicleIteratorPtr vehicles = g_pGame->GetIGameFramework()->GetIVehicleSystem()->CreateVehicleIterator();
    while (IVehicle* vehicle = vehicles->Next())
    {
        IEntity* entity = vehicle->GetEntity();
        if (!entity) continue;
        const Vec3 at = entity->GetWorldPos();
        const Vec3 along = entity->GetWorldRotation() * Vec3(0, 1, 0);
        fprintf(g_syncFile, "V %s %.2f %.2f %.2f %.1f %d %d\n", SyncKey(entity).c_str(), at.x, at.y, at.z, RAD2DEG(atan2f(along.y, along.x)),
            vehicle->IsDestroyed() ? 1 : 0, entity->IsHidden() ? 1 : 0);
    }
}

bool Named(const char* type, const char* part)
{
    string small = type;
    small.MakeLower();
    return strstr(small.c_str(), part) != nullptr;
}

// Doors, lifts, and everything that lies about to be picked up.
void WriteThings()
{
    IItemSystem* items = g_pGame->GetIGameFramework()->GetIItemSystem();
    IEntityItPtr entities = gEnv->pEntitySystem->GetEntityIterator();
    while (IEntity* entity = entities->Next())
    {
        const char* type = entity->GetClass()->GetName();
        const Vec3 at = entity->GetWorldPos();
        if (IItem* item = items->GetItem(entity->GetId()))
        {
            if (!item->GetOwnerId() && !entity->GetParent())
                fprintf(g_syncFile, "I %s %.2f %.2f %.2f %s %d\n", SyncKey(entity).c_str(), at.x, at.y, at.z, type, entity->IsHidden() ? 1 : 0);
        }
        else if (Named(type, "door") || Named(type, "elevator") || Named(type, "lift"))
        {
            const Quat q = entity->GetWorldRotation();
            fprintf(g_syncFile, "D %s %.2f %.2f %.2f %.4f %.4f %.4f %.4f %d\n", SyncKey(entity).c_str(), at.x, at.y, at.z, q.w, q.v.x, q.v.y, q.v.z, entity->IsHidden() ? 1 : 0);
        }
    }
}

// A window: what its HUD shows, not what it was told.
void WriteObjectives(CCoopRules& rules)
{
    CHUD* hud = gEnv->bServer ? nullptr : g_pGame->GetHUD();
    for (const string& id : rules.Objectives().Ids())
    {
        int status = rules.Objectives().GetStatus(id.c_str());
        if (hud)
        {
            CHUDMissionObjective* shown = hud->GetMissionObjectiveSystem().GetMissionObjective(id.c_str());
            status = shown ? int(shown->GetStatus()) : -1;
        }
        string name = id;
        name.replace(' ', '_');
        fprintf(g_syncFile, "O %s %d\n", name.c_str(), status);
    }
}
}

void SplitTest::Sync(float seconds)
{
    if (!Enabled()) return;
    if (g_syncFile) { fclose(g_syncFile); g_syncFile = nullptr; }
    if (seconds <= 0) { CryLogAlways("[SplitTest] SYNC stopped"); return; }
    string path = SplitScreen::DataFolder(), part;
    if (path.empty()) return;
    if (gEnv->bServer) part = "\\Server\\sync.txt"; else part.Format("\\Player%d\\sync.txt", SplitScreen::Profile());
    path += part;
    // Goes on in the same file after a chapter change or a new join.
    g_syncFile = fopen(path.c_str(), "a");
    if (g_syncFile) setvbuf(g_syncFile, nullptr, _IOFBF, 1 << 18);
    g_syncUntil = PcClock() + (long long)(seconds * 1000);
    g_syncSlot = 0;
    CryLogAlways("[SplitTest] SYNC %s for %.0f s", g_syncFile ? "writes" : "CANNOT WRITE", seconds);
}

void SplitTest::JoinSync(CCoopRules& rules, int channel)
{
    const long long left = g_syncUntil - PcClock();
    if (!Enabled() || !g_syncFile || left <= 0) return;
    string text;
    text.Format("%.1f", left / 1000.0f);
    rules.SendFlowEvent(CCoopRules::eFlow_TestSync, "", text, channel);
}

void SplitTest::UpdateSync(CCoopRules& rules)
{
    if (!g_syncFile) return;
    const long long now = PcClock();
    if (now >= g_syncUntil) { Sync(0); return; }
    const long long slot = now / 200;
    if (slot == g_syncSlot) return;
    g_syncSlot = slot;
    ILevel* level = g_pGame->GetIGameFramework()->GetILevelSystem()->GetCurrentLevel();
    ITimeOfDay* time = gEnv->p3DEngine->GetTimeOfDay();
    fprintf(g_syncFile, "T %lld %s %d %.3f\n", now, level && level->GetLevelInfo() ? level->GetLevelInfo()->GetName() : "none", rules.SkipVoteOpen() ? 1 : 0,
        time ? time->GetTime() : 0.0f);
    WriteActors();
    WriteVehicles();
    if (slot % 5) return;
    WriteThings();
    WriteObjectives(rules);
    fflush(g_syncFile);
}

#include "SplitTestCars.inc"
