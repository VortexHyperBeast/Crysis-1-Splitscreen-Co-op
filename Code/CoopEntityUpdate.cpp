#include "StdAfx.h"
#include "CoopEntityUpdate.h"
#include "Game.h"
#include <IActorSystem.h>
#include <IItemSystem.h>
#include <IVehicleSystem.h>
#include <IGameObject.h>
#include <IScriptSystem.h>
#include <algorithm>
#include <vector>

namespace
{
// Entities whose updates are forced. A hidden entity is not activated by its
// game object and nothing re-activates it on unhide (Reckoning's TAC gun
// carrier stayed frozen at its clip's first frame), so Update does.
std::vector<EntityId> g_forced;

void Track(EntityId id, bool want)
{
    auto it = std::find(g_forced.begin(), g_forced.end(), id);
    if (want && it == g_forced.end()) g_forced.push_back(id);
    else if (!want && it != g_forced.end()) g_forced.erase(it);
}

// Every entity script resolves Activate through the global Entity table. The
// wrapper keeps the original call and tells the game rules whether the entity
// wants updates; the flag lives on the entity's own table, so it ends with it.
const char ActivateScript[] = R"lua(
if (Entity and not Entity.CoopActivate) then
  Entity.CoopActivate = Entity.Activate;
  Entity.Activate = function(self, on, ...)
    local result = Entity.CoopActivate(self, on, ...);
    local want = (on == true) or (type(on) == "number" and on ~= 0);
    self.coopWantsUpdate = want;
    if ((self.coopForcedUpdate or false) ~= want and g_gameRules and g_gameRules.CoopForceUpdate and
        g_gameRules:CoopForceUpdate(self.id, want)) then
      self.coopForcedUpdate = want;
    end
    return result;
  end
end
)lua";

// An AnimObject (or a class derived from it) asks for updates with its
// Animation.bAlwaysUpdate: scene stand-ins whose clips walk them away from
// their origin. Its render bounds follow the clip only while it updates; held
// at the bind pose, the walking character was culled the moment its origin
// left the view (Reckoning's TAC gun carrier never appeared).
bool AnimObjectScript(IEntity* entity, IScriptTable* script)
{
    if (!stricmp(entity->GetClass()->GetName(), "AnimObject")) return true;
    SmartScriptTable base, animObject;
    return script->GetValue("__super", base) && gEnv->pScriptSystem->GetGlobalValue("AnimObject", animObject) &&
        base.GetPtr() == animObject.GetPtr();
}

// Only what single player updated through its own Activate: game-object
// classes (actors, items, vehicles, network-aware scripts) keep their slots.
// A patched script that updates itself the same way says so (CoopForceUpdates:
// AdvancedDoor, whose swing and state run in its OnUpdate).
bool SinglePlayerScript(IEntity* entity)
{
    IGameFramework* framework = g_pGame->GetIGameFramework();
    const EntityId id = entity->GetId();
    if (framework->GetIActorSystem()->GetActor(id) || framework->GetIItemSystem()->GetItem(id) ||
        framework->GetIVehicleSystem()->GetVehicle(id))
        return false;
    IScriptTable* script = entity->GetScriptTable();
    return script && (script->GetValueType("CoopForceUpdates") == svtBool || AnimObjectScript(entity, script) ||
        (script->GetValueType("Server") != svtObject && script->GetValueType("Client") != svtObject));
}

int ScriptForceUpdate(IFunctionHandler* handler)
{
    ScriptHandle id;
    bool want = false;
    if (!handler->GetParam(1, id) || !handler->GetParam(2, want)) return handler->EndFunction(false);
    IEntity* entity = gEnv->pEntitySystem->GetEntity(EntityId(id.n));
    IGameObject* object = entity ? g_pGame->GetIGameFramework()->GetGameObject(entity->GetId()) : nullptr;
    if (!object || !SinglePlayerScript(entity)) return handler->EndFunction(false);
    object->ForceUpdate(want);
    Track(entity->GetId(), want);
    return handler->EndFunction(true);
}
}

// Level entities run their init (an AnimObject's Activate for bAlwaysUpdate)
// while the level loads, before the game rules update and install the wrapper
// above. Once the level runs, those wanting updates get them as well.
void CoopEntityUpdate::Sweep(EntityId rules)
{
    static EntityId swept = 0;
    if (!rules || swept == rules || !gEnv->pEntitySystem) return;
    swept = rules;
    g_forced.clear();
    int forced = 0;
    IEntityItPtr it = gEnv->pEntitySystem->GetEntityIterator();
    while (IEntity* entity = it->Next())
    {
        IScriptTable* script = entity->GetScriptTable();
        if (!script) continue;
        bool want = false, forcedAlready = false;
        if (!script->GetValue("coopWantsUpdate", want))
        {
            // Activated before the wrapper existed: the property that made it do so.
            SmartScriptTable properties, animation;
            int always = 0;
            if (!AnimObjectScript(entity, script) || !script->GetValue("Properties", properties) ||
                !properties->GetValue("Animation", animation) || !animation->GetValue("bAlwaysUpdate", always))
                continue;
            want = always != 0;
        }
        script->GetValue("coopForcedUpdate", forcedAlready);
        if (!want || forcedAlready || !SinglePlayerScript(entity)) continue;
        if (IGameObject* object = g_pGame->GetIGameFramework()->GetGameObject(entity->GetId()))
        {
            object->ForceUpdate(true);
            script->SetValue("coopForcedUpdate", true);
            Track(entity->GetId(), true);
            ++forced;
        }
    }
    CryLogAlways("[CrysisCoop] ENTITY updates forced after load count=%d", forced);
}

void CoopEntityUpdate::Update()
{
    for (size_t i = 0; i < g_forced.size();)
    {
        IEntity* entity = gEnv->pEntitySystem->GetEntity(g_forced[i]);
        if (!entity) { g_forced.erase(g_forced.begin() + i); continue; }
        if (!entity->IsHidden() && !entity->IsActive()) entity->Activate(true);
        ++i;
    }
}

void CoopEntityUpdate::Install(IScriptTable* rules)
{
    if (!rules || !gEnv->pScriptSystem || rules->GetValueType("CoopForceUpdate") == svtFunction) return;
    IScriptTable::SUserFunctionDesc function;
    function.sFunctionName = "CoopForceUpdate";
    function.nParamIdOffset = 1;
    function.pFunctor = functor_ret(&ScriptForceUpdate);
    rules->AddFunction(function);
    gEnv->pScriptSystem->ExecuteBuffer(ActivateScript, sizeof(ActivateScript) - 1, "CoopEntityUpdate");
}
