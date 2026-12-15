#include "StdAfx.h"
#include "CoopMode.h"
#include "AIProbe.h"
#include "CoopGame.h"
#include "Player.h"
#include "GameRules.h"
#include "CoopRules.h"
#include "IPlayerInput.h"
#include "GameActions.h"
#include "ShotValidator.h"
#include "Item.h"
#include <IActionMapManager.h>
#include <IAISystem.h>
#include <IAgent.h>
#include <IItemSystem.h>
#include <IWeapon.h>
#include <IViewSystem.h>
#include <IVehicleSystem.h>
#include <ScriptHelpers.h>
#include <process.h>

namespace
{
// This scope never covers a frame, network update, or client AI execution.
class CScopedSinglePlayerAI
{
    const bool m_previous = gEnv->bMultiplayer;
public:
    CScopedSinglePlayerAI() { gEnv->bMultiplayer = false; }
    ~CScopedSinglePlayerAI() { gEnv->bMultiplayer = m_previous; }
};

bool IsFixture(const char* name)
{
    if (CoopMode::Fleet())
        return name && stricmp(name, "CoopFleet") == 0;
    if (CoopMode::Ascension())
        return name && stricmp(name, "CoopAscension") == 0;
    if (CoopMode::Sphere())
        return name && stricmp(name, "CoopSphere") == 0;
    if (CoopMode::Ice())
        return name && stricmp(name, "CoopIce") == 0;
    if (CoopMode::Core())
        return name && stricmp(name, "CoopCore") == 0;
    if (CoopMode::Mine())
        return name && stricmp(name, "CoopMine") == 0;
    if (CoopMode::Tank())
        return name && stricmp(name, "CoopTank") == 0;
    if (CoopMode::Harbor())
        return name && stricmp(name, "CoopHarbor") == 0;
    if (CoopMode::Rescue())
        return name && stricmp(name, "CoopRescue") == 0;
    if (CoopMode::Village())
        return name && stricmp(name, "CoopVillage") == 0;
    if (CoopMode::Intro())
        return name && stricmp(name, "CoopIntro") == 0;
    const bool island = CoopMode::Island();
    return name && stricmp(name, island ? "CoopIsland" : "CoopAI") == 0;
}

// Scan ownership as well as inventory: a cleared inventory can leave an old
// selected item alive, sharing and animating the new weapon's FP arms.
void LogRespawnView(CPlayer* player, int role, float now)
{
    IInventory* inventory = player->GetInventory();
    if (!inventory) return;
    int visibleArms = 0, orphaned = 0;
    auto* items = g_pGame->GetIGameFramework()->GetIItemSystem();
    IEntityItPtr entities = gEnv->pEntitySystem->GetEntityIterator();
    while (IEntity* entity = entities->Next())
    {
        CItem* item = static_cast<CItem*>(items->GetItem(entity->GetId()));
        if (!item || item->GetOwnerId() != player->GetEntityId()) continue;
        if (item->IsSelected() && inventory->FindItem(entity->GetId()) < 0) ++orphaned;
        ICharacterInstance* model = entity->GetCharacter(CItem::eIGS_FirstPerson);
        if (!model || entity->IsHidden() || !(entity->GetSlotFlags(CItem::eIGS_FirstPerson) & ENTITY_SLOT_RENDER)) continue;
        IAttachment* arms = model->GetIAttachmentManager()->GetInterfaceByName(ITEM_ARMS_ATTACHMENT_NAME);
        if (arms && arms->GetIAttachmentObject() && !arms->IsAttachmentHidden()) ++visibleArms;
    }
    IItem* current = player->GetCurrentItem();
    CryLogAlways("[CrysisCoop] COOP respawn view role=%d t=%.3f health=%d third=%d current=%s arms=%d orphaned=%d",
        role, now, player->GetHealth(), player->IsThirdPerson() ? 1 : 0,
        current ? current->GetEntity()->GetClass()->GetName() : "none", visibleArms, orphaned);
}

void UnregisterActorAI(IActor* actor)
{
    if (!actor->GetEntity()->GetAI()) return;
    CScopedSinglePlayerAI scope;
    IScriptSystem* scripts = gEnv->pScriptSystem;
    SmartScriptTable ai, properties, instance;
    IScriptTable* table = actor->GetEntity()->GetScriptTable();
    if (table && scripts->GetGlobalValue("AI", ai) && scripts->BeginCall(ai, "RegisterWithAI"))
    {
        table->GetValue("Properties", properties);
        table->GetValue("PropertiesInstance", instance);
        scripts->PushFuncParam(ScriptHandle(actor->GetEntityId()));
        scripts->PushFuncParam(0);
        scripts->PushFuncParam(properties);
        scripts->PushFuncParam(instance);
        scripts->EndCall();
    }
    CryLogAlways("[CrysisCoop] AI unregister name=%s remaining=%d", actor->GetEntity()->GetName(),
        actor->GetEntity()->GetAI() ? 1 : 0);
}

// Find two real navigation positions with an unobstructed chest-height ray.
// This changes only test placement; it never supplies an attention target.
bool PlacePlayers(CCoopGame& game, bool perception)
{
    IActor* pair[2] = {};
    IActor* enemy = nullptr;
    auto* actors = game.GetIGameFramework()->GetIActorSystem();
    IActorIteratorPtr it = actors->CreateActorIterator();
    int count = 0;
    while (IActor* actor = it->Next())
    {
        if (!actor->IsPlayer() && !enemy) enemy = actor;
        if (actor->IsPlayer() && actor->GetHealth() > 0 &&
            !static_cast<CPlayer*>(actor)->GetSpectatorMode() && count < 2)
            pair[count++] = actor;
    }
    if (count != 2 || !enemy || !enemy->GetEntity()->GetAI()) return false;
    IEntityScriptProxy* rulesScript = static_cast<IEntityScriptProxy*>(game.GetGameRules()->GetEntity()->GetProxy(ENTITY_PROXY_SCRIPT));
    if (!rulesScript || !rulesScript->IsInState("InGame")) return false;
    if (pair[0]->GetChannelId() > pair[1]->GetChannelId()) std::swap(pair[0], pair[1]);
    Vec3 positions[2];
    int found = 0;
    IEntity* entity = enemy->GetEntity();
    const Vec3 origin = entity->GetWorldPos();
    IPhysicalEntity* skip = entity->GetPhysics();
    const int radius = perception ? 24 : 8;
    const int step = perception ? 8 : 4;
    for (int y = -radius; y <= radius && found < 2; y += step)
        for (int x = -radius; x <= radius && found < 2; x += step)
        {
            if (x*x + y*y < (perception ? 400 : 25)) continue;
            Vec3 candidate;
            if (!entity->GetAI()->GetValidPositionNearby(origin + Vec3(float(x), float(y), 0), candidate)) continue;
            if ((candidate - origin).GetLengthSquared() < 25 ||
                (found && (candidate - positions[0]).GetLengthSquared() < (perception ? 400 : 16))) continue;
            ray_hit hit;
            if (gEnv->pPhysicalWorld->RayWorldIntersection(origin + Vec3(0, 0, 1.6f),
                candidate - origin + Vec3(0, 0, -0.4f), ent_terrain | ent_static | ent_rigid,
                rwi_stop_at_pierceable, &hit, 1, &skip, skip ? 1 : 0)) continue;
            positions[found++] = candidate;
        }
    if (found != 2) return false;
    for (int i = 0; i < 2; ++i)
    {
        game.GetGameRules()->RevivePlayer(static_cast<CActor*>(pair[i]), positions[i] + Vec3(0, 0, 0.15f), Ang3(ZERO), game.GetGameRules()->GetTeam(pair[i]->GetEntityId()), false);
        CryLogAlways("[CrysisCoop] AI fixture placed channel=%u x=%.3f y=%.3f z=%.3f",
            pair[i]->GetChannelId(), positions[i].x, positions[i].y, positions[i].z);
    }
    // Orient the enemies toward the test pair without changing AI decisions.
    IActorIteratorPtr facing = actors->CreateActorIterator();
    while (IActor* actor = facing->Next())
        if (!actor->IsPlayer())
        {
            const Quat rotation = Quat::CreateRotationVDir(((positions[0] + positions[1])*0.5f - actor->GetEntity()->GetWorldPos()).GetNormalizedSafe());
            actor->GetEntity()->SetRotation(rotation);
            static_cast<CPlayer*>(actor)->SetViewRotation(rotation);
        }
    return true;
}

constexpr TSynchedKey ReturnFireKey = 32002;
constexpr TSynchedKey ObservationReadyKey = 32003;
constexpr TSynchedKey PerceptionPhaseKey = 32004;

bool HasClearShot(IEntity* shooter, IActor* target, const Vec3& from)
{
    IPhysicalEntity* skip[2] = {};
    int skipCount = 0;
    if (shooter->GetPhysics()) skip[skipCount++] = shooter->GetPhysics();
    if (target->GetEntity()->GetPhysics()) skip[skipCount++] = target->GetEntity()->GetPhysics();
    const Vec3 eye = from + Vec3(0, 0, 1.5f);
    auto* actor = static_cast<CActor*>(target);
    float targetZ = 1.2f;
    if (actor && (actor->GetStance() == STANCE_CROUCH || actor->GetStance() == STANCE_STEALTH)) targetZ = 0.7f;
    else if (actor && actor->GetStance() == STANCE_PRONE) targetZ = 0.3f;
    const Vec3 chest = target->GetEntity()->GetWorldPos() + Vec3(0, 0, targetZ);
    ray_hit hit;
    return gEnv->pPhysicalWorld->RayWorldIntersection(eye, chest - eye,
        ent_terrain | ent_static | ent_rigid | ent_sleeping_rigid, rwi_stop_at_pierceable,
        &hit, 1, skip, skipCount) == 0;
}

// Reacquisition needs an actually visible player, not one left behind the NPC
// while it searches its last known target. Only test placement changes here.
void PlacePerceptionPlayer(CCoopGame& game, int channel, const char* subject = "CoopEnemy1")
{
    CActor* player = game.GetGameRules()->GetActorByChannelId(channel);
    IEntity* entity = gEnv->pEntitySystem->FindEntityByName(subject);
    IActor* enemy = entity ? game.GetIGameFramework()->GetIActorSystem()->GetActor(entity->GetId()) : nullptr;
    if (!player || player->GetHealth() <= 0 || !enemy || !entity->GetAI()) return;
    SMovementState state;
    enemy->GetMovementController()->GetMovementState(state);
    const Vec3 forward = Vec3(state.eyeDirection.x, state.eyeDirection.y, 0).GetNormalizedSafe(FORWARD_DIRECTION);
    const Vec3 right(forward.y, -forward.x, 0);
    for (int distance = 8; distance <= 16; distance += 4)
        for (int side = -4; side <= 4; side += 4)
        {
            Vec3 candidate;
            if (!entity->GetAI()->GetValidPositionNearby(entity->GetWorldPos() + forward * float(distance) + right * float(side), candidate)) continue;
            if ((candidate - entity->GetWorldPos()).GetLengthSquared() < 36 ||
                !entity->GetAI()->IsPointInFOVCone(candidate + Vec3(0, 0, 1.2f)) ||
                !HasClearShot(player->GetEntity(), enemy, candidate)) continue;
            IPhysicalEntity* skip[2] = { entity->GetPhysics(), player->GetEntity()->GetPhysics() };
            ray_hit hit;
            if (gEnv->pPhysicalWorld->RayWorldIntersection(state.eyePosition,
                candidate + Vec3(0, 0, 1.2f) - state.eyePosition,
                ent_terrain | ent_static | ent_rigid | ent_sleeping_rigid, rwi_stop_at_pierceable,
                &hit, 1, skip, 2)) continue;
            game.GetGameRules()->MovePlayer(player, candidate + Vec3(0, 0, 0.15f),
                Ang3(Quat::CreateRotationVDir(-forward)));
            CryLogAlways("[CrysisCoop] AI perception placed channel=%d x=%.3f y=%.3f z=%.3f", channel, candidate.x, candidate.y, candidate.z);
            return;
        }
}

// Stands both players side by side in the open, in front of an unalerted
// soldier, at a range where the original game's soldiers spot the player.
float SightRange()
{
    const ICmdLineArg* arg = gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_sightrange");
    return arg && arg->GetFValue() > 0 ? arg->GetFValue() : 45.0f;
}

bool PlaceSightPlayers(CCoopGame& game, const char* subject, float range)
{
    CActor* pair[2] = { game.GetGameRules()->GetActorByChannelId(1), game.GetGameRules()->GetActorByChannelId(2) };
    IEntity* entity = gEnv->pEntitySystem->FindEntityByName(subject);
    IActor* enemy = entity ? game.GetIGameFramework()->GetIActorSystem()->GetActor(entity->GetId()) : nullptr;
    if (!pair[0] || !pair[1] || !enemy || entity->IsHidden() || !entity->GetAI()) return false;
    SMovementState state;
    enemy->GetMovementController()->GetMovementState(state);
    const Vec3 forward = Vec3(state.eyeDirection.x, state.eyeDirection.y, 0).GetNormalizedSafe(FORWARD_DIRECTION);
    for (float turn = 0; turn <= 40; turn = turn > 0 ? -turn : 10 - turn)
    {
        const Vec3 direction = Quat::CreateRotationZ(DEG2RAD(turn)) * forward;
        const Vec3 right(direction.y, -direction.x, 0);
        Vec3 spots[2];
        int found = 0;
        for (int index = 0; index < 2; ++index)
        {
            Vec3 seed = entity->GetWorldPos() + direction * range + right * (index ? 1.5f : -1.5f);
            seed.z = gEnv->p3DEngine->GetTerrainElevation(seed.x, seed.y) + 0.2f;
            Vec3 candidate;
            if (!entity->GetAI()->GetValidPositionNearby(seed, candidate) || (candidate - seed).GetLength2D() > 3 ||
                candidate.z < gEnv->p3DEngine->GetWaterLevel(&candidate) + 0.3f) break;
            const Vec3 chest = candidate + Vec3(0, 0, 1.2f);
            IPhysicalEntity* skip[3] = { entity->GetPhysics(), pair[0]->GetEntity()->GetPhysics(), pair[1]->GetEntity()->GetPhysics() };
            ray_hit hit;
            if (!entity->GetAI()->IsPointInFOVCone(chest) || gEnv->pPhysicalWorld->RayWorldIntersection(state.eyePosition,
                chest - state.eyePosition, ent_terrain | ent_static | ent_rigid | ent_sleeping_rigid, rwi_stop_at_pierceable,
                &hit, 1, skip, 3)) break;
            spots[found++] = candidate + Vec3(0, 0, 0.15f);
        }
        if (found < 2) continue;
        for (int index = 0; index < 2; ++index)
        {
            game.GetGameRules()->MovePlayer(pair[index], spots[index], Ang3(Quat::CreateRotationVDir(-direction)));
            CryLogAlways("[CrysisCoop] CAMPAIGN sight placed channel=%u subject=%s distance=%.2f turn=%.0f x=%.3f y=%.3f z=%.3f",
                pair[index]->GetChannelId(), subject, (spots[index] - entity->GetWorldPos()).GetLength(), turn,
                spots[index].x, spots[index].y, spots[index].z);
        }
        return true;
    }
    return false;
}

bool PlaceReturnFire(CCoopGame& game, EntityId& targetId)
{
    CActor* shooter = game.GetGameRules()->GetActorByChannelId(1);
    if (!shooter || shooter->GetHealth() <= 0 || shooter->GetSpectatorMode()) return false;
    auto* actors = game.GetIGameFramework()->GetIActorSystem();
    IActor* enemy = targetId ? actors->GetActor(targetId) : nullptr;
    if (!enemy)
    {
        IActorIteratorPtr it = actors->CreateActorIterator();
        while (IActor* actor = it->Next())
            if (!actor->IsPlayer() && actor->GetHealth() > 0 && actor->GetEntity()->GetAI())
            {
                enemy = actor;
                break;
            }
    }
    if (!enemy || enemy->GetHealth() <= 0 || !enemy->GetEntity()->GetAI()) return false;
    IEntity* entity = enemy->GetEntity();
    const Vec3 origin = entity->GetWorldPos();
    const float currentDistSq = (shooter->GetEntity()->GetWorldPos() - origin).GetLengthSquared();
    if (targetId && currentDistSq >= 4.0f && currentDistSq <= 25.0f &&
        HasClearShot(shooter->GetEntity(), enemy, shooter->GetEntity()->GetWorldPos()))
        return true;
    for (int y = -4; y <= 4; y += 2)
        for (int x = -4; x <= 4; x += 2)
        {
            if (x*x + y*y < 4) continue;
            Vec3 candidate;
            if (!entity->GetAI()->GetValidPositionNearby(origin + Vec3(float(x), float(y), 0), candidate)) continue;
            const float distSq = (candidate - origin).GetLengthSquared();
            if (distSq < 4.0f || distSq > 25.0f || !HasClearShot(shooter->GetEntity(), enemy, candidate)) continue;
            const Ang3 angles(Quat::CreateRotationVDir((origin - candidate).GetNormalizedSafe()));
            game.GetGameRules()->MovePlayer(shooter, candidate + Vec3(0, 0, 0.15f), angles);
            targetId = enemy->GetEntityId();
            if (game.GetServerSynchedStorage())
                game.GetServerSynchedStorage()->SetGlobalValue(ReturnFireKey, static_cast<int>(targetId));
            CryLogAlways("[CrysisCoop] AI returnFire placed channel=%u target=%s id=%u x=%.3f y=%.3f z=%.3f",
                shooter->GetChannelId(), entity->GetName(), targetId, candidate.x, candidate.y, candidate.z);
            return true;
        }
    return false;
}

bool CheckShotValidator(CCoopGame& game)
{
    IActor* npc = nullptr;
    IActor* player = nullptr;
    auto* framework = game.GetIGameFramework();
    IActorIteratorPtr it = framework->GetIActorSystem()->CreateActorIterator();
    while (IActor* actor = it->Next())
        if (actor->GetCurrentItem())
        {
            if (actor->IsPlayer()) player = actor; else npc = actor;
        }
    if (!npc || !player) return false;
    // A separate empty validator exercises missing-channel paths without
    // submitting synthetic damage to the real game rules.
    CShotValidator validator(game.GetGameRules(), framework->GetIItemSystem(), framework);
    HitInfo hit;
    hit.shooterId = npc->GetEntityId();
    hit.targetId = player->GetEntityId();
    hit.weaponId = npc->GetCurrentItem()->GetEntityId();
    hit.remote = false;
    const bool localNpc = validator.ProcessHit(hit);
    hit.remote = true;
    const bool remoteNpc = validator.ProcessHit(hit);
    validator.AddShot(hit.shooterId, hit.weaponId, 65000, 0);
    hit.shooterId = player->GetEntityId();
    hit.targetId = npc->GetEntityId();
    hit.weaponId = player->GetCurrentItem()->GetEntityId();
    const bool unknownPlayer = validator.ProcessHit(hit);
    validator.AddShot(hit.shooterId, hit.weaponId, 65000, 0);
    CryLogAlways("[CrysisCoop] AI validator localNpc=%d remoteNpc=%d unknownPlayer=%d",
        localNpc ? 1 : 0, remoteNpc ? 1 : 0, unknownPlayer ? 1 : 0);
    return true;
}

// Headless servers have no character clips, so CryAction's own animated vehicle
// enter/exit transitions stall or skip in multiplayer. Orchestrate AI approach
// and transition timing on the server while clients play the real vehicle enter
// and exit animation graph clips (and vehicle door animations). Fast=1 enters
// keep the original instant path, spaced 0.4 s apart for FlowGraph Math:Counters.
void SetupVehicleTransitions()
{
    static const char script[] = R"lua(
local D = AIBehaviour and AIBehaviour.DEFAULT
if D and D.SETUP_ENTERING and not D.CoopVehTrans then
  D.CoopVehTrans = true
  local fast = D.SETUP_ENTERING_FAST
  local slot = 0
  D.SETUP_ENTERING_FAST = function(self, entity)
    local now = _time or 0
    local at = math.max(now, slot)
    if entity and entity.AI and entity.AI.theVehicle and entity.AI.mySeat and
       g_gameRules and g_gameRules.CoopVehicleVacateSeat and
       g_gameRules:CoopVehicleVacateSeat(entity.id, entity.AI.theVehicle.id, entity.AI.mySeat) then
      at = math.max(at, now + 0.30)
    end
    slot = at + 0.4
    if at <= now then return fast(self, entity) end
    local id = entity.id
    Script.SetTimer((at - now) * 1000, function()
      local e = System.GetEntity(id)
      if e and not e:IsDead() then fast(self, e) end
    end)
  end
  local setupEnter = D.SETUP_ENTERING
  D.SETUP_ENTERING = function(self, entity)
    if entity and entity.AI and entity.AI.theVehicle and entity.AI.mySeat then
      if g_gameRules and g_gameRules.CoopVehicleStartEnter and
         g_gameRules:CoopVehicleStartEnter(entity.id, entity.AI.theVehicle.id, entity.AI.mySeat) then
        return
      end
      return D.SETUP_ENTERING_FAST(self, entity)
    end
    return setupEnter(self, entity)
  end
end
if AI and AI.CreateGoalPipe then
  AI.CreateGoalPipe("coop_veh_walk")
  AI.PushGoal("coop_veh_walk", "bodypos", 0, BODYPOS_STAND)
  AI.PushGoal("coop_veh_walk", "run", 0, 1)
  AI.PushGoal("coop_veh_walk", "locate", 0, "refpoint")
  AI.PushGoal("coop_veh_walk", "approach", 1, 1.0, AILASTOPRES_USE)
  AI.PushGoal("coop_veh_walk", "signal", 0, 1, "CANCEL_CURRENT", SIGNALFILTER_SENDER)
end
local E = AIBehaviour and AIBehaviour.EnteringVehicle
if E and not E.CoopVehTrans then
  E.CoopVehTrans = true
  local cancelCur = E.CANCEL_CURRENT
  if cancelCur then
    E.CANCEL_CURRENT = function(self, entity, sender)
      if entity and g_gameRules and g_gameRules.CoopVehicleApproachFailed and
         g_gameRules:CoopVehicleApproachFailed(entity.id) then
        return
      end
      return cancelCur(self, entity, sender)
    end
  end
  local onLeaving = E.OnVehicleLeaving
  if onLeaving then
    E.OnVehicleLeaving = function(self, entity, sender)
      if entity and g_gameRules and g_gameRules.CoopVehicleCancel then
        g_gameRules:CoopVehicleCancel(entity.id)
      end
      return onLeaving(self, entity, sender)
    end
  end
  local orderExit = E.ORDER_EXIT_VEHICLE
  if orderExit then
    E.ORDER_EXIT_VEHICLE = function(self, entity, sender)
      if entity and g_gameRules and g_gameRules.CoopVehicleCancel then
        g_gameRules:CoopVehicleCancel(entity.id)
      end
      return orderExit(self, entity, sender)
    end
  end
end
local function patchLeave(tbl)
  if not tbl or not tbl.LeaveVehicle or tbl.CoopLeaveVehicle then return end
  local orig = tbl.LeaveVehicle
  tbl.CoopLeaveVehicle = orig
  tbl.LeaveVehicle = function(self, passengerId, fastLeave)
    if not fastLeave and passengerId and g_gameRules and g_gameRules.CoopVehicleStartExit and
       g_gameRules:CoopVehicleStartExit(passengerId, self.id) then
      return true
    end
    return orig(self, passengerId, fastLeave)
  end
end
patchLeave(VehicleBase)
if VehicleSystem and VehicleSystem.VehicleImpls then
  for _, name in pairs(VehicleSystem.VehicleImpls) do
    patchLeave(_G[name])
  end
end
local ents = System.GetEntities()
if ents then
  for _, ent in pairs(ents) do
    if ent and ent.vehicle and ent.LeaveVehicle then patchLeave(ent) end
  end
end
)lua";
    gEnv->pScriptSystem->ExecuteBuffer(script, sizeof(script) - 1, "CoopVehicleTransitions");
    SmartScriptTable behaviours, fallback;
    bool patched = false;
    if (gEnv->pScriptSystem->GetGlobalValue("AIBehaviour", behaviours) && behaviours->GetValue("DEFAULT", fallback))
        fallback->GetValue("CoopVehTrans", patched);
    CryLogAlways("[CrysisCoop] AI vehicle transitions=%d", patched ? 1 : 0);
}

// VehicleBase's own InitAI runs in multiplayer, where the AI system refuses it.
// Retain its Lua state: a late registration must not erase a route selected by
// the level graph or disable an AI driver who has already taken his seat.
void RegisterVehicleAI(IVehicleSystem* vehicles)
{
    IVehicleIteratorPtr it = vehicles->CreateVehicleIterator();
    while (IVehicle* vehicle = it->Next())
    {
        IEntity* entity = vehicle->GetEntity();
        IScriptTable* table = entity->GetScriptTable();
        if (!table || entity->GetAI()) continue;
        CScopedSinglePlayerAI scope;
        SmartScriptTable previousAI;
        const bool hadAI = table->GetValue("AI", previousAI);
        Script::CallMethod(table, "InitAI");
        if (hadAI) table->SetValue("AI", previousAI);
        if (entity->GetAI())
        {
            if (!hadAI) Script::CallMethod(table, "ResetAI");
            bool aiDriver = false;
            for (TVehicleSeatId id = 1; id <= vehicle->GetLastSeatId(); ++id)
            {
                IVehicleSeat* seat = vehicle->GetSeatById(id);
                if (!seat || !seat->IsDriver()) continue;
                IActor* driver = g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(seat->GetPassenger());
                if (driver && !driver->IsPlayer() && driver->GetHealth() > 0)
                {
                    SmartScriptTable state;
                    if (table->GetValue("State", state)) state->SetValue("aiDriver", 1);
                    Script::CallMethod(table, "AIDriver", 1);
                    aiDriver = true;
                }
            }
            // Registration itself must not wake an unoccupied vehicle. The
            // source graph enables it after its NPC driver has entered.
            if (!aiDriver) Script::CallMethod(table, "AIDriver", 0);
        }
        CryLogAlways("[CrysisCoop] AI vehicle name=%s registered=%d", entity->GetName(), entity->GetAI() ? 1 : 0);
    }
}

// These level objects also register from Lua while the game is multiplayer.
// Without their AI objects the original reinforcement selection and anchor
// queries have nothing to find. Do not call Register/OnReset: a graph may have
// already enabled an initially disabled spot, or consumed an alarm.
void RegisterLevelAI()
{
    IScriptSystem* scripts = gEnv->pScriptSystem;
    SmartScriptTable ai, anchorTypes;
    if (!scripts->GetGlobalValue("AI", ai) || !scripts->GetGlobalValue("AIAnchorTable", anchorTypes)) return;
    int anchors = 0, spots = 0, waypoints = 0;
    IEntityItPtr entities = gEnv->pEntitySystem->GetEntityIterator();
    while (IEntity* entity = entities->Next())
    {
        if (entity->GetAI()) continue;
        const char* entityClass = entity->GetClass()->GetName();
        const bool anchor = stricmp(entityClass, "AIAnchor") == 0;
        const bool spot = stricmp(entityClass, "AIReinforcementSpot") == 0;
        const bool waypoint = stricmp(entityClass, "TagPoint") == 0;
        if (!anchor && !spot && !waypoint) continue;
        IScriptTable* table = entity->GetScriptTable();
        if (!table) continue;
        SmartScriptTable properties;
        int type = waypoint ? AIOBJECT_WAYPOINT : AIANCHOR_REINFORCEMENT_SPOT;
        int group = -1, enabled = 1;
        if (!waypoint)
        {
            if (!table->GetValue("Properties", properties)) continue;
            if (anchor)
            {
                const char* name = "";
                if (!properties->GetValue("aianchor_AnchorType", name) || !name[0] || !anchorTypes->GetValue(name, type)) continue;
            }
            properties->GetValue("groupid", group);
            properties->GetValue("bEnabled", enabled);
            table->GetValue("bNowEnabled", enabled);
        }
        CScopedSinglePlayerAI scope;
        if (scripts->BeginCall(ai, "RegisterWithAI"))
        {
            scripts->PushFuncParam(ScriptHandle(entity->GetId()));
            scripts->PushFuncParam(type);
            if (properties.GetPtr()) scripts->PushFuncParam(properties);
            scripts->EndCall();
        }
        if (IAIObject* object = entity->GetAI())
        {
            if (!waypoint)
            {
                object->SetGroupId(group);
                object->Event(enabled ? AIEVENT_ENABLE : AIEVENT_DISABLE, nullptr);
                if (anchor) table->SetValue("registered", 1);
            }
            if (anchor) ++anchors;
            else if (waypoint) ++waypoints;
            else
            {
                ++spots;
                CryLogAlways("[CrysisCoop] AI reinforcement name=%s registered=1 group=%d enabled=%d",
                    entity->GetName(), group, enabled);
            }
        }
    }
    if (anchors || spots || waypoints)
        CryLogAlways("[CrysisCoop] AI level objects registered anchors=%d reinforcements=%d waypoints=%d", anchors, spots, waypoints);
}

void RegisterActorAI(IActor* actor)
{
    IEntity* entity = actor->GetEntity();
    IScriptTable* table = entity->GetScriptTable();
    if (!table || entity->GetAI() || actor->GetHealth() <= 0)
        return;
    if (!actor->IsPlayer() && !CoopMode::Campaign())
    {
        // The original patrols face different directions. Start the observation
        // with the spawn area in front of them, without forcing an AI target.
        const Quat facing = Quat::CreateRotationVDir((Vec3(1686, 2872, 101) - entity->GetWorldPos()).GetNormalizedSafe());
        entity->SetRotation(facing);
        static_cast<CPlayer*>(actor)->SetViewRotation(facing);
    }
    CScopedSinglePlayerAI scope;
    IScriptSystem* scripts = gEnv->pScriptSystem;
    if (actor->IsPlayer())
    {
        SmartScriptTable ai, properties, instance;
        if (scripts->GetGlobalValue("AI", ai) && table->GetValue("Properties", properties) &&
            scripts->BeginCall(ai, "RegisterWithAI"))
        {
            table->GetValue("PropertiesInstance", instance);
            scripts->PushFuncParam(ScriptHandle(entity->GetId()));
            scripts->PushFuncParam(AIOBJECT_PLAYER);
            scripts->PushFuncParam(properties);
            scripts->PushFuncParam(instance);
            scripts->EndCall();
        }
    }
    else if (scripts->BeginCall(table, "RegisterAI"))
    {
        scripts->PushFuncParam(table);
        scripts->EndCall();
    }
    if (entity->GetAI())
    {
        actor->GetGameObject()->SetAIActivation(eGOAIAM_Always);
        // A level graph disables an actor by hiding it and disabling its AI
        // (BasicAIEvent:Event_Disable). Registration comes later here; do not
        // wake an actor the level has put away. Unhiding enables it again. A
        // player may still be hidden while it spawns; its AI stays enabled.
        entity->GetAI()->Event(!actor->IsPlayer() && entity->IsHidden() ? AIEVENT_DISABLE : AIEVENT_ENABLE, nullptr);
    }
    CryLogAlways("[CrysisCoop] AI registration name=%s channel=%u registered=%d",
        entity->GetName(), actor->GetChannelId(), entity->GetAI() ? 1 : 0);
}

// Single player registers an actor's AI in its Server:OnInit, inside
// System.SpawnEntity, so the AI exists before MakeSpawnable's Spawned output
// fires. In multiplayer that registration is refused and Update registered it
// on its next pass: the graph's AI nodes on Spawned (AI:AIFollowPath*,
// AI:AutoDisable, AI:PerceptionScale) found no AI and were lost, and a spawned
// Scout hovered at its template for good (Exodus' crash-site waves). Register
// actors spawned during play in the same call, as the source does.
class CSpawnRegistration final : public IEntitySystemSink
{
public:
    bool enabled = false;
    bool OnBeforeSpawn(SEntitySpawnParams&) override { return true; }
    void OnSpawn(IEntity* entity, SEntitySpawnParams&) override
    {
        // Level entities carry a GUID and are registered when the level is ready.
        if (!enabled || !gEnv->bServer || entity->GetGuid() || !stricmp(entity->GetClass()->GetName(), "Player")) return;
        IActor* actor = g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(entity->GetId());
        if (actor && !actor->IsPlayer()) RegisterActorAI(actor);
    }
    bool OnRemove(IEntity*) override { return true; }
    void OnEvent(IEntity*, SEntityEvent&) override {}
};
CSpawnRegistration s_spawnRegistration;
bool s_spawnRegistrationAdded = false;
}

void CAIProbe::Init(CCoopGame& game)
{
    const ICmdLine* cmdLine = gEnv->pSystem->GetICmdLine();
    if (const ICmdLineArg* probe = cmdLine->FindArg(eCLAT_Pre, "coop_cinematicprobe"))
        if (probe->GetIValue() == 1 || probe->GetIValue() == 2) m_cinematicProbePlayer = probe->GetIValue();
    if (const ICmdLineArg* use = cmdLine->FindArg(eCLAT_Pre, "coop_useprobe")) m_useProbe = use->GetValue();
    if (const ICmdLineArg* player = cmdLine->FindArg(eCLAT_Pre, "coop_useplayer")) m_usePlayer = player->GetIValue();
    if (!m_useProbe.empty())
        if (const ICmdLineArg* capture = cmdLine->FindArg(eCLAT_Pre, "coop_aicapture")) m_capturePath = capture->GetValue();
    m_sessionProbe = cmdLine->FindArg(eCLAT_Pre, "coop_sessionprobe") != nullptr;
    m_friendlyProbe = cmdLine->FindArg(eCLAT_Pre, "coop_friendlyprobe") != nullptr;
    m_vehicleProbe = cmdLine->FindArg(eCLAT_Pre, "coop_vehicleprobe") != nullptr;
    m_checkpointProbe = cmdLine->FindArg(eCLAT_Pre, "coop_checkpointprobe") != nullptr;
    m_islandProbe = cmdLine->FindArg(eCLAT_Pre, "coop_islandprobe") != nullptr;
    m_perceptionProbe = cmdLine->FindArg(eCLAT_Pre, "coop_perceptionprobe") != nullptr;
    m_navigationProbe = cmdLine->FindArg(eCLAT_Pre, "coop_navigationprobe") != nullptr;
    if (const ICmdLineArg* campaign = cmdLine->FindArg(eCLAT_Pre, "coop_campaignprobe"))
        m_campaignProbe = campaign->GetValue();
    m_quietLog = CoopMode::QuietLog();
    if (cmdLine->FindArg(eCLAT_Pre, "coop_netprobe"))
    {
        CryLogAlways("[CrysisCoop] AIPROBE rejected: cannot combine with coop_netprobe");
        return;
    }

    const ICmdLineArg* arg = cmdLine->FindArg(eCLAT_Pre, "coop_aiprobe");
    if (arg && arg->GetIValue() >= 0 && arg->GetIValue() <= 2)
    {
        m_role = arg->GetIValue();
        m_manual = cmdLine->FindArg(eCLAT_Pre, "coop_manual") != nullptr;
    }
    else if (cmdLine->FindArg(eCLAT_Pre, "coop_ai") != nullptr || CoopMode::MenuFlow())
    {
        m_manual = true;
        // The network context does not exist yet; resolve the role at level load.
        m_role = -1;
    }
    else
    {
        return;
    }

    if (m_role > 0 && !m_manual)
        if (const ICmdLineArg* capture = cmdLine->FindArg(eCLAT_Pre, "coop_aicapture"))
            m_capturePath = capture->GetValue();
    if (m_perceptionProbe && !m_capturePath.empty())
        m_captureLog = fopen((m_capturePath + "/capture.log").c_str(), "w");
    m_started = std::chrono::steady_clock::now();
    game.GetIGameFramework()->GetILevelSystem()->AddListener(this);
    CryLogAlways("[CrysisCoop] AIPROBE begin role=%d manual=%d", m_role, m_manual ? 1 : 0);
}

void CAIProbe::OnLoadingStart(ILevelInfo* level)
{
    s_spawnRegistration.enabled = false;
    // A server goes on from Island to the next level with its start flags.
    CoopMode::SetLevel(level->GetName());
    if (CGameRules* rules = g_pGame->GetGameRules()) static_cast<CCoopRules*>(rules)->ResolveMode();
    if (CoopMode::MenuFlow())
        m_role = -1;
    if (m_manual && CoopMode::Ai())
    {
        m_role = gEnv->bServer ? 0 : 1;
        CryLogAlways("[CrysisCoop] AI manual role resolved role=%d server=%d", m_role, gEnv->bServer ? 1 : 0);
    }
    m_viewActor = 0;
    m_loaded = false;
    m_initialized = false;
    m_spawned = false;
    m_useReady = m_usePlaced = -1;
    m_cinematicProbeReady = m_cinematicProbePlaced = -1;
    m_cinematicProbeTriggered = -1;
    m_cinematicProbePhase = 0;
    m_cinematicProbeNextLog = 0;
    m_useEnabled = m_usePressed = m_useStale = m_useArmed = false;
    m_equipHandled.clear();
    m_weaponRefused.clear();
    if (CoopMode::MenuFlow() && !CoopMode::Ai()) return;
    if (!IsFixture(level->GetName()))
    {
        CryLogAlways("[CrysisCoop] AI rejected unexpected level=%s", level->GetName());
        return;
    }
    if (m_role != 0 || !gEnv->bServer || !gEnv->bMultiplayer || !gEnv->pAISystem)
        return;
    {
        CScopedSinglePlayerAI scope;
        m_initialized = gEnv->pAISystem->Init();
        if (m_initialized)
        {
            gEnv->pAISystem->FlushSystem();
            gEnv->pAISystem->Enable(true);
            // Single player loads the smart object library (Libs/SmartObjects.xml)
            // with its AI; without it no navigation link or AI action is usable.
            CryLogAlways("[CrysisCoop] AI smart objects loaded=%d", gEnv->pAISystem->InitSmartObjects() ? 1 : 0);
            gEnv->pAISystem->LoadNavigationData(level->GetPath(), "mission0");
        }
    }
    if (ICVar* update = gEnv->pConsole->GetCVar("ai_systemupdate"))
        update->Set(m_initialized ? 1 : 0);
    if (ICVar* always = gEnv->pConsole->GetCVar("ai_UpdateAllAlways"))
        always->ForceSet("1");
    CryLogAlways("[CrysisCoop] AI bootstrap initialized=%d multiplayer=%d path=%s",
        m_initialized ? 1 : 0, gEnv->bMultiplayer ? 1 : 0, level->GetPath());
}

void CAIProbe::OnLoadingComplete(ILevel* level)
{
    if (!IsFixture(level->GetLevelInfo()->GetName()))
        return;
    if (m_role == 0 && gEnv->bServer && m_initialized)
    {
        CScopedSinglePlayerAI scope;
        gEnv->pAISystem->Reset(IAISystem::RESET_ENTER_GAME);
        // Finish navigation against the loaded world, as the SP level loader
        // does. In particular indoor waypoint connections need its geometry.
        gEnv->pAISystem->OnMissionLoaded();
        RegisterLevelAI();
        RegisterVehicleAI(g_pGame->GetIGameFramework()->GetIVehicleSystem());
        if (!gEnv->bClient) SetupVehicleTransitions();
        if (m_navigationProbe)
        {
            IActorIteratorPtr actors = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
            while (IActor* actor = actors->Next()) RegisterActorAI(actor);
        }
    }
    if (m_role > 0)
        if (ICVar* update = gEnv->pConsole->GetCVar("ai_systemupdate"))
            update->Set(0);
    m_loaded = true;
    if (m_role == 0 && gEnv->bServer && m_initialized)
    {
        if (!s_spawnRegistrationAdded) gEnv->pEntitySystem->AddSink(&s_spawnRegistration);
        s_spawnRegistrationAdded = true;
        s_spawnRegistration.enabled = true;
    }
    if (m_role == 0 && gEnv->bServer)
    {
        std::vector<const char*> names(gEnv->pConsole->GetNumVars());
        const size_t count = gEnv->pConsole->GetSortedVars(names.data(), names.size(), "ai_");
        for (size_t i = 0; i < count; ++i)
        {
            const string name = names[i];
            if (name.find("gnore") != string::npos || name.find("erception") != string::npos ||
                name.find("pdate") != string::npos || name.find("nabled") != string::npos)
                if (ICVar* var = gEnv->pConsole->GetCVar(names[i]))
                    CryLogAlways("[CrysisCoop] AI cvar name=%s value=%s", names[i], var->GetString());
        }
    }
    CryLogAlways("[CrysisCoop] AI level ready role=%d server=%d multiplayer=%d",
        m_role, gEnv->bServer ? 1 : 0, gEnv->bMultiplayer ? 1 : 0);
}

void CAIProbe::Update(CCoopGame& game)
{
    if (m_role < 0)
        return;
    const float now = std::chrono::duration<float>(std::chrono::steady_clock::now() - m_started).count();
    if (m_role > 0 && m_observationStarted < 0 && game.GetSynchedStorage())
    {
        int ready = 0;
        if (game.GetSynchedStorage()->GetGlobalValue(ObservationReadyKey, ready) && ready == 1)
        {
            m_observationStarted = now;
            CryLogAlways("[CrysisCoop] AI observation started role=%d t=%.3f", m_role, now);
        }
    }
    const bool sample = now >= m_nextSample;
    if (sample) m_nextSample = now + 0.5f;
    if (m_navigationProbe)
    {
        if (m_loaded && m_role == 0) UpdateNavigation(game, now, sample);
        return;
    }
    auto* framework = game.GetIGameFramework();
    if (m_loaded && game.GetGameRules())
    {
        if (!m_listening)
        {
            game.GetGameRules()->AddHitListener(this);
            if (m_role == 0)
                game.GetGameRules()->GetEntity()->GetScriptTable()->SetValue("START_TIMER", 1);
            m_listening = true;
        }
        IActor* local = framework->GetClientActor();
        if (m_vehicleProbe)
        {
            if (m_role == 0)
            {
                IActorIteratorPtr actors = framework->GetIActorSystem()->CreateActorIterator();
                while (IActor* actor = actors->Next())
                {
                    RegisterActorAI(actor);
                    if (IAIObject* ai = actor->GetEntity()->GetAI()) ai->Event(AIEVENT_DISABLE, nullptr);
                }
            }
            UpdateVehicles(game, now, sample);
            return;
        }
        if (m_cinematicProbePlayer) UpdateCinematicProbe(game, now);
        if (!m_useProbe.empty()) UpdateUse(game, now, sample);
        if (sample && m_role > 0 && local && (gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_wipetest") ||
            gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_revivetest")))
            LogRespawnView(static_cast<CPlayer*>(local), m_role, now);
        if (m_friendlyProbe)
        {
            if (m_role == 0)
            {
                IActorIteratorPtr actors = framework->GetIActorSystem()->CreateActorIterator();
                while (IActor* actor = actors->Next())
                {
                    RegisterActorAI(actor);
                    if (!actor->IsPlayer() && actor->GetEntity()->GetAI()) actor->GetEntity()->GetAI()->Event(AIEVENT_DISABLE, nullptr);
                }
                if (!m_fixturePlaced && !PlacePlayers(game, false)) return;
            }
            UpdateFriendly(game, now);
            return;
        }
        if (!m_campaignProbe.empty() && sample) UpdateCampaign(game, now);
        if (m_perceptionProbe) UpdatePerception(game, now, sample);
        if (m_role > 0 && !m_manual)
            framework->GetIActionMapManager()->Enable(false);
        if (!m_perceptionProbe && m_role == 1 && !m_manual && (!m_returnTarget || m_sessionProbe) && game.GetSynchedStorage())
        {
            int syncedTarget = 0;
            if (game.GetSynchedStorage()->GetGlobalValue(ReturnFireKey, syncedTarget) && syncedTarget >= 0)
            {
                if (m_sessionProbe && m_returnTarget != static_cast<EntityId>(syncedTarget))
                {
                    m_returnFireActive = m_returnFireDone = false;
                    m_aimStarted = 0;
                }
                m_returnTarget = static_cast<EntityId>(syncedTarget);
            }
        }
        if ((m_sessionProbe || m_perceptionProbe) && m_spawned && m_role > 0 && local && local->GetHealth() <= 0)
        {
            m_returnFireActive = m_returnFireDone = false;
            m_aimStarted = 0;
            int retry = 0;
            if (m_checkpointProbe && game.GetSynchedStorage())
                game.GetSynchedStorage()->GetGlobalValue(32012, retry);
            if (m_checkpointProbe && sample)
                CryLogAlways("[CrysisCoop] COOP checkpoint input role=%d t=%.3f action=%s retry=%d",
                    m_role, now, retry > 0 ? "wait" : "revive", retry);
            if (retry == 0)
                if (IPlayerInput* input = static_cast<CPlayer*>(local)->GetPlayerInput())
                    input->OnAction(game.Actions().attack1, eAAM_OnPress, 1);
        }
        if (m_role > 0 && !m_manual && local && local->GetHealth() > 0)
            if (IPlayerInput* input = static_cast<CPlayer*>(local)->GetPlayerInput())
            {
                auto* player = static_cast<CPlayer*>(local);
                input->OnAction(game.Actions().xi_movey, eAAM_OnHold, 0);
                input->OnAction(game.Actions().xi_movex, eAAM_OnHold, 0);
                IActor* returnTarget = (m_role == 1 && m_returnTarget) ? framework->GetIActorSystem()->GetActor(m_returnTarget) : nullptr;
                if (returnTarget && returnTarget->GetHealth() > 0 && !m_returnFireDone)
                {
                    if (!m_aimStarted)
                    {
                        m_aimStarted = now;
                        CryLogAlways("[CrysisCoop] AI returnFire aim role=1 target=%u", m_returnTarget);
                    }
                    const Vec3 eye = local->GetEntity()->GetWorldPos() + player->GetLocalEyePos();
                    auto* targetActor = static_cast<CActor*>(returnTarget);
                    float targetZ = 1.2f;
                    if (targetActor && (targetActor->GetStance() == STANCE_CROUCH || targetActor->GetStance() == STANCE_STEALTH)) targetZ = 0.7f;
                    else if (targetActor && targetActor->GetStance() == STANCE_PRONE) targetZ = 0.3f;
                    const Vec3 chest = returnTarget->GetEntity()->GetWorldPos() + Vec3(0, 0, targetZ);
                    player->SetViewRotation(Quat::CreateRotationVDir((chest - eye).GetNormalizedSafe()));
                    if (now - m_aimStarted >= 0.5f)
                    {
                        if (!m_returnFireActive)
                        {
                            m_returnFireActive = true;
                            CryLogAlways("[CrysisCoop] AI returnFire begin role=1 target=%u", m_returnTarget);
                        }
                        const bool press = (static_cast<int>((now - m_aimStarted) * 6.0f) % 2) == 0;
                        IWeapon* weapon = local->GetCurrentItem() ? local->GetCurrentItem()->GetIWeapon() : nullptr;
                        IFireMode* fire = weapon ? weapon->GetFireMode(weapon->GetCurrentFireMode()) : nullptr;
                        if (weapon && fire && (weapon->IsReloading() || fire->GetAmmoCount() == 0))
                        {
                            input->OnAction(game.Actions().attack1, eAAM_OnRelease, 0);
                            if (!weapon->IsReloading())
                                weapon->Reload(false);
                        }
                        else input->OnAction(game.Actions().attack1, press ? eAAM_OnPress : eAAM_OnRelease, press ? 1.0f : 0.0f);
                    }
                    else input->OnAction(game.Actions().attack1, eAAM_OnRelease, 0);
                }
                else
                {
                    input->OnAction(game.Actions().attack1, eAAM_OnRelease, 0);
                    if (m_returnFireActive && !m_returnFireDone)
                    {
                        m_returnFireDone = true;
                        CryLogAlways("[CrysisCoop] AI returnFire end role=1 target=%u", m_returnTarget);
                    }
                }
                if (!m_perceptionProbe && !m_speedModeSet && !player->GetSpectatorMode())
                {
                    input->OnAction(game.Actions().speedmode, eAAM_OnPress, 1);
                    m_speedModeSet = true;
                    CryLogAlways("[CrysisCoop] AI player speedmode role=%d", m_role);
                }
            }
        if (m_role > 0 && local && sample)
        {
            auto* player = static_cast<CPlayer*>(local);
            if (player->GetSpectatorMode() && !m_spawned)
                game.GetGameRules()->ChangeSpectatorMode(player, 0, 0, true);
            else if (!player->GetSpectatorMode() && player->GetHealth() > 0 && !m_spawned)
            {
                m_spawned = true;
                CryLogAlways("[CrysisCoop] AI spawned role=%d channel=%u", m_role, local->GetChannelId());
            }
        }
        if (!m_capturePath.empty() && !m_manual && local && m_spawned && gEnv->pRenderer)
        {
            if (m_viewActor != local->GetEntityId())
            {
                local->GetGameObject()->ReleaseView(static_cast<CPlayer*>(local));
                if (local->GetGameObject()->CaptureView(this)) m_viewActor = local->GetEntityId();
            }
            if (now >= m_nextCapture)
            {
                IEntity* observed = gEnv->pEntitySystem->FindEntityByName(m_campaignProbe == "Mounted" ? "NorthPoleGuard4" : "CoopEnemy1");
                IActor* subject = observed ? framework->GetIActorSystem()->GetActor(observed->GetId()) : nullptr;
                const bool shooting = subject && static_cast<CPlayer*>(subject)->GetActorStats()->inFiring > 9.8f;
                m_nextCapture = now + (shooting || m_perceptionProbe ? 0.05f : 0.5f);
                string filename;
                filename.Format("%s/frame-%04u.jpg", m_capturePath.c_str(), ++m_captureFrame);
                const bool saved = gEnv->pRenderer->ScreenShot(filename.c_str());
                CryLogAlways("[CrysisCoop] AI capture role=%d t=%.3f frame=%u saved=%d file=%s",
                    m_role, now, m_captureFrame, saved ? 1 : 0, filename.c_str());
                // High-rate perception diagnostics can lose console log lines.
                // Keep a flushed capture ledger so every JPEG remains accountable.
                if (m_captureLog)
                {
                    fprintf(m_captureLog, "[CrysisCoop] AI capture role=%d t=%.3f frame=%u saved=%d file=%s\n",
                        m_role, now, m_captureFrame, saved ? 1 : 0, filename.c_str());
                    fflush(m_captureLog);
                }
            }
        }
        if (sample)
        {
            if (m_manual && m_role == 0 && gEnv->bServer && !m_manualPlayersReady && !game.Intro().BlocksGameplay())
            {
                int readyPlayers = 0;
                IActorIteratorPtr players = framework->GetIActorSystem()->CreateActorIterator();
                while (IActor* actor = players->Next())
                    if (actor->IsPlayer() && actor->GetHealth() > 0 && !static_cast<CPlayer*>(actor)->GetSpectatorMode())
                        ++readyPlayers;
                // Until then players are not AI targets: soldiers draw on a sound or a
                // hit but never see anyone. A campaign level is played by whoever is
                // there (alone, after a teammate dropped, after a transition); only the
                // NPC test maps wait for both clients unless a lobby started them.
                auto* rules = static_cast<CCoopRules*>(game.GetGameRules());
                const int minimum = CoopMode::Campaign() || (rules && rules->Lobby().Started()) ? 1 : 2;
                if (readyPlayers >= minimum)
                {
                    m_manualPlayersReady = true;
                    CryLogAlways("[CrysisCoop] AI manual players ready humans=%d", readyPlayers);
                }
            }
            if (!m_manual && m_campaignProbe.empty())
            {
                if (m_role == 0 && gEnv->bServer && m_initialized && !m_fixturePlaced)
                {
                    m_fixturePlaced = PlacePlayers(game, m_perceptionProbe);
                    if (m_fixturePlaced)
                    {
                        m_placedAt = m_observationStarted = now;
                        game.GetServerSynchedStorage()->SetGlobalValue(ObservationReadyKey, 1);
                        CryLogAlways("[CrysisCoop] AI observation started role=0 t=%.3f", now);
                    }
                }
                if (m_role == 0 && gEnv->bServer && m_fixturePlaced && !m_validatorTested)
                    m_validatorTested = CheckShotValidator(game);
                if (!m_perceptionProbe && m_role == 0 && gEnv->bServer && m_fixturePlaced && now - m_placedAt >= (m_sessionProbe ? 30.0f : 12.0f))
                {
                    if (m_sessionProbe && m_returnTarget)
                        if (IActor* target = framework->GetIActorSystem()->GetActor(m_returnTarget))
                            if (target->GetHealth() <= 0) m_returnTarget = 0;
                    int checkpointProgress = 0;
                    if (m_checkpointProbe && game.GetServerSynchedStorage())
                        game.GetServerSynchedStorage()->GetGlobalValue(32010, checkpointProgress);
                    const bool checkpointHold = m_islandProbe ? (m_checkpointPhase < 3 ||
                        (m_checkpointPhase == 3 && checkpointProgress >= 1) ||
                        m_checkpointPhase == 4 || m_checkpointPhase == 5) : m_checkpointProbe && (m_checkpointPhase < 2 ||
                        (m_checkpointPhase == 2 && checkpointProgress >= 1) || m_checkpointPhase == 3 ||
                        (m_checkpointPhase == 4 && now - m_checkpointChanged < 2));
                    if (!checkpointHold)
                        PlaceReturnFire(game, m_returnTarget);
                }
                if (m_sessionProbe && m_role == 0 && m_fixturePlaced)
                {
                    CActor* first = game.GetGameRules()->GetActorByChannelId(1);
                    CActor* second = game.GetGameRules()->GetActorByChannelId(2);
                    if (first && second && !m_friendlyTested && now - m_placedAt >= 5)
                    {
                        HitInfo hit;
                        hit.shooterId = first->GetEntityId();
                        hit.targetId = second->GetEntityId();
                        hit.damage = 10000;
                        const int health = second->GetHealth();
                        game.GetGameRules()->ProcessServerHit(hit);
                        CryLogAlways("[CrysisCoop] COOP probe friendly before=%d after=%d", health, second->GetHealth());
                        m_friendlyTested = true;
                    }
                    if (!m_checkpointProbe && second && second->GetHealth() > 0 && !m_respawnTested && now - m_placedAt >= 55)
                    {
                        // Synthetic lethal hit exercises the real damage/death and
                        // client input revive path; it is not evidence of NPC aim.
                        HitInfo hit;
                        hit.targetId = second->GetEntityId();
                        hit.damage = 10000;
                        hit.type = game.GetGameRules()->GetHitTypeId("bullet");
                        hit.dir = Vec3(0, 0, -1);
                        hit.pos = second->GetEntity()->GetWorldPos();
                        game.GetGameRules()->ServerHit(hit);
                        CryLogAlways("[CrysisCoop] COOP probe lethal channel=2 health=%d", second->GetHealth());
                        m_respawnTested = true;
                    }
                    if (m_islandProbe) UpdateIsland(game, now);
                    else if (m_checkpointProbe) UpdateCheckpoint(game, now);
                }
            }
            int humans = 0, enemies = 0;
            if (m_role == 0 && gEnv->bServer && m_initialized)
            {
                RegisterVehicleAI(framework->GetIVehicleSystem());
                RegisterLevelAI();
            }
            IActorIteratorPtr it = framework->GetIActorSystem()->CreateActorIterator();
            while (IActor* actor = it->Next())
            {
                if (actor->IsPlayer()) ++humans; else ++enemies;
                if (m_role == 0 && gEnv->bServer && m_initialized)
                {
                    // Open manual spawns must not start the automated observation
                    // before both clients have reached the controlled placement.
                    // A dead soldier keeps its AI object, as in single player, only disabled. Deleting it
                    // mid-frame left the AI system's own lists pointing at a freed puppet (pure call crash).
                    if (!actor->IsPlayer() && actor->GetHealth() <= 0)
                    {
                        IAIObject* ai = actor->GetEntity()->GetAI();
                        if (ai && ai->IsEnabled())
                        {
                            ai->Event(AIEVENT_DISABLE, nullptr);
                            CryLogAlways("[CrysisCoop] AI dead disabled name=%s", actor->GetEntity()->GetName());
                        }
                    }
                    else if (actor->GetHealth() <= 0 || (actor->IsPlayer() &&
                        (m_campaignProbe == "Patrol" ||
                        (static_cast<CPlayer*>(actor)->GetSpectatorMode() ||
                        (m_manual ? !m_manualPlayersReady : !m_fixturePlaced)))))
                        UnregisterActorAI(actor);
                    else RegisterActorAI(actor);
                }
                // A weapon put away (AI:AIWeaponHolster, a scene) stays away until the AI draws it.
                if (m_role == 0 && gEnv->bServer && !actor->IsPlayer() && actor->GetHealth() > 0 && !actor->GetCurrentItem() &&
                    !static_cast<CActor*>(actor)->GetHolsteredItem() && !m_weaponRefused.count(actor->GetEntityId()))
                {
                    SmartScriptTable props;
                    const char* pack = "";
                    IScriptTable* script = actor->GetEntity()->GetScriptTable();
                    if (script && script->GetValue("Properties", props)) props->GetValue("equip_EquipmentPack", pack);
                    // No equipment pack is an unarmed character: Reckoning's pilots and deck crew.
                    if (!pack || !*pack)
                    {
                        m_weaponRefused.insert(actor->GetEntityId());
                        CryLogAlways("[CrysisCoop] AI equipped name=%s pack= weapon=none", actor->GetEntity()->GetName());
                        continue;
                    }
                    if (!m_equipHandled.count(actor->GetEntityId()))
                    {
                        m_equipHandled.insert(actor->GetEntityId());
                        framework->GetIItemSystem()->GetIEquipmentManager()->GiveEquipmentPack(actor, pack, false, true);
                        if (script)
                        {
                            Script::CallMethod(script, "AssignPrimaryWeapon");
                            Script::CallMethod(script, "CheckWeaponAttachments");
                        }
                    }
                    const char* primary = "FY71";
                    if (script) script->GetValue("primaryWeapon", primary);
                    if (!primary || !*primary) primary = "FY71";
                    static_cast<CActor*>(actor)->SelectItemByName(primary, false);
                    if (!actor->GetCurrentItem())
                    {
                        const EntityId weapon = framework->GetIItemSystem()->GiveItem(actor, primary, false, true, false);
                        IItem* given = framework->GetIItemSystem()->GetItem(weapon);
                        const bool owned = given && given->GetOwnerId() == actor->GetEntityId();
                        if (!owned)
                        {
                            m_weaponRefused.insert(actor->GetEntityId());
                            if (weapon) gEnv->pEntitySystem->RemoveEntity(weapon);
                        }
                    }
                    IItem* current = actor->GetCurrentItem();
                    // SinglePlayer:EquipActor: a soldier not marked gun-ready starts with the
                    // weapon on his back; his behaviour (InitAICombat) or the level's
                    // AI:AIWeaponDraw takes it out. Reckoning's carrier marines stand unarmed.
                    // Aliens keep theirs out (BasicAI:OnReset draws it for isAlien).
                    bool gunReady = false, alien = false;
                    if (script) script->GetValue("isAlien", alien);
                    if (current && !alien && (!script || !script->GetValue("bGunReady", gunReady) || !gunReady))
                        static_cast<CActor*>(actor)->HolsterItem(true);
                    CryLogAlways("[CrysisCoop] AI equipped name=%s pack=%s weapon=%s holstered=%d", actor->GetEntity()->GetName(), pack ? pack : "",
                        current ? current->GetEntity()->GetClass()->GetName() : "none", static_cast<CActor*>(actor)->GetHolsteredItem() ? 1 : 0);
                }
                // In combat a soldier has his gun out, as every SP attack behaviour draws it.
                else if (m_role == 0 && gEnv->bServer && !actor->IsPlayer() && actor->GetHealth() > 0 && !actor->GetCurrentItem() &&
                    static_cast<CActor*>(actor)->GetHolsteredItem() && m_equipHandled.count(actor->GetEntityId()))
                {
                    IAIObject* ai = actor->GetEntity()->GetAI();
                    IUnknownProxy* proxy = ai ? ai->GetProxy() : nullptr;
                    IPipeUser* pipe = ai ? ai->CastToIPipeUser() : nullptr;
                    if (proxy && pipe && proxy->GetAlertnessState() >= 2 && pipe->GetAttentionTargetType() == AITARGET_ENEMY)
                    {
                        static_cast<CActor*>(actor)->HolsterItem(false);
                        CryLogAlways("[CrysisCoop] AI weapon drawn name=%s", actor->GetEntity()->GetName());
                    }
                }
                if (m_quietLog) continue;
                IEntity* entity = actor->GetEntity();
                IAIObject* ai = entity->GetAI();
                IPipeUser* pipe = ai ? ai->CastToIPipeUser() : nullptr;
                IAIObject* target = pipe ? pipe->GetAttentionTarget() : nullptr;
                IActor* targetActor = target ? framework->GetIActorSystem()->GetActor(target->GetEntityID()) : nullptr;
                IItem* item = actor->GetCurrentItem();
                IWeapon* weapon = item ? item->GetIWeapon() : nullptr;
                IFireMode* fire = weapon ? weapon->GetFireMode(weapon->GetCurrentFireMode()) : nullptr;
                const Vec3 p = entity->GetWorldPos();
                auto* playerActor = static_cast<CPlayer*>(actor);
                auto* stats = static_cast<SPlayerStats*>(playerActor->GetActorStats());
                const int ragdoll = stats && stats->isRagDoll ? 1 : 0;
                const int articulated = entity->GetPhysics() && entity->GetPhysics()->GetType() == PE_ARTICULATED ? 1 : 0;
                CryLogAlways("[CrysisCoop] AI actor role=%d t=%.1f name=%s channel=%u ai=%d health=%d x=%.3f y=%.3f z=%.3f target=%u item=%s ammo=%d firing=%d id=%u targetChannel=%u targetType=%d ragdoll=%d articulated=%d stance=%d hidden=%d physics=%d",
                    m_role, now, entity->GetName(), actor->GetChannelId(), ai ? 1 : 0, actor->GetHealth(),
                    p.x, p.y, p.z, target ? target->GetEntityID() : 0,
                    item ? item->GetEntity()->GetClass()->GetName() : "none",
                    fire ? fire->GetAmmoCount() : -1, fire && fire->IsFiring() ? 1 : 0,
                    actor->GetEntityId(), targetActor ? targetActor->GetChannelId() : 0,
                    pipe ? static_cast<int>(pipe->GetAttentionTargetType()) : 0,
                    ragdoll, articulated, static_cast<int>(playerActor->GetStance()), entity->IsHidden() ? 1 : 0, entity->GetPhysics() ? 1 : 0);
                if (m_role == 0 && ai)
                {
                    CryLogAlways("[CrysisCoop] AI state name=%s enabled=%d type=%u aiTime=%.3f updated=%d proxyEnabled=%d character=%s",
                        entity->GetName(), ai->IsEnabled() ? 1 : 0, ai->GetAIType(),
                        gEnv->pAISystem->GetFrameStartTime().GetSeconds(), ai->IsUpdatedOnce() ? 1 : 0,
                        ai->GetProxy() && ai->GetProxy()->IsEnabled() ? 1 : 0,
                        ai->GetProxy() && ai->GetProxy()->GetCharacter() ? ai->GetProxy()->GetCharacter() : "none");
                    if (!actor->IsPlayer())
                    {
                        IActorIteratorPtr players = framework->GetIActorSystem()->CreateActorIterator();
                        while (IActor* player = players->Next())
                            if (player->IsPlayer() && player->GetEntity()->GetAI())
                            {
                                IPhysicalEntity* skip[2] = {};
                                int skipCount = 0;
                                if (entity->GetPhysics()) skip[skipCount++] = entity->GetPhysics();
                                if (player->GetEntity()->GetPhysics()) skip[skipCount++] = player->GetEntity()->GetPhysics();
                                const Vec3 eye = entity->GetWorldPos() + Vec3(0, 0, 1.6f);
                                const Vec3 chest = player->GetEntity()->GetWorldPos() + Vec3(0, 0, 1.2f);
                                ray_hit hit;
                                const int blocked = gEnv->pPhysicalWorld->RayWorldIntersection(eye, chest - eye,
                                    ent_terrain | ent_static | ent_rigid, rwi_stop_at_pierceable,
                                    &hit, 1, skip, skipCount);
                                CryLogAlways("[CrysisCoop] AI perception name=%s channel=%u hostile=%d fov=%d proxy=%d active=%d acquire=%d rayBlocked=%d",
                                    entity->GetName(), player->GetChannelId(),
                                    ai->IsHostile(player->GetEntity()->GetAI()) ? 1 : 0,
                                    ai->IsPointInFOVCone(player->GetEntity()->GetWorldPos() + Vec3(0, 0, 1.2f)) ? 1 : 0,
                                    ai->GetProxy() ? 1 : 0,
                                    ai->CastToIAIActor() && ai->CastToIAIActor()->IsActive() ? 1 : 0,
                                    ai->CastToIAIActor() && ai->CastToIAIActor()->CanAcquireTarget(player->GetEntity()->GetAI()) ? 1 : 0,
                                    blocked ? 1 : 0);
                            }
                    }
                }
            }
            if (!m_quietLog)
            {
                IEntityItPtr entities = gEnv->pEntitySystem->GetEntityIterator();
                while (IEntity* ent = entities->Next())
                    if (IItem* dropped = framework->GetIItemSystem()->GetItem(ent->GetId()))
                        if (!dropped->GetOwnerId() && stricmp(ent->GetClass()->GetName(), "FY71") == 0)
                        {
                            const Vec3 dp = ent->GetWorldPos();
                            CryLogAlways("[CrysisCoop] AI dropped role=%d item=%s id=%u phys=%d x=%.3f y=%.3f z=%.3f",
                                m_role, ent->GetClass()->GetName(), ent->GetId(), ent->GetPhysics() ? 1 : 0, dp.x, dp.y, dp.z);
                        }
                CryLogAlways("[CrysisCoop] AI sample role=%d humans=%d enemies=%d multiplayer=%d",
                    m_role, humans, enemies, gEnv->bMultiplayer ? 1 : 0);
            }
        }
    }
    if (!m_manual && !gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_joinholdtest"))
    {
        // Let both session clients finish their full observation before the
        // server disconnects them during shutdown.
        const float observationSeconds = m_islandProbe ? (m_role == 0 ? 155.0f : 150.0f) :
            ((m_sessionProbe || !m_campaignProbe.empty()) && m_role == 0 ? 95.0f : 90.0f);
        const bool observationComplete = m_observationStarted >= 0 && now - m_observationStarted >= observationSeconds;
        if (observationComplete || (m_observationStarted < 0 && now >= 180))
        {
            if (observationComplete)
                CryLogAlways("[CrysisCoop] AI observation complete role=%d duration=%.3f", m_role, now - m_observationStarted);
            CryLogAlways("[CrysisCoop] AIPROBE quit role=%d", m_role);
            // The engine's orderly shutdown unloads the whole level and keeps the
            // test waiting for a minute; the log is already on disk line by line.
            _exit(0);
        }
    }
}

// Exercises the ordinary interactor and input, without firing a graph's Used
// output directly. The deliberate stale request checks server-side rejection.
// Opt-in fixture: exercise the real camera test and the source entity's
// Trigger event. Neither the visibility result nor the entity event is faked.
void CAIProbe::UpdateCinematicProbe(CCoopGame& game, float now)
{
    if (!CoopMode::Rescue()) return;
    IEntity* target = gEnv->pEntitySystem->FindEntityByName("Player_LookAt_HeliCamp_Closer");
    IScriptTable* script = target ? target->GetScriptTable() : nullptr;
    auto* rules = static_cast<CCoopRules*>(game.GetGameRules());
    if (!target || !script || !rules) return;
    constexpr TSynchedKey PhaseKey = 32032;
    if (gEnv->bServer)
    {
        CActor* first = rules->GetActorByChannelId(1);
        CActor* second = rules->GetActorByChannelId(2);
        if (!first || !second || first->GetHealth() <= 0 || second->GetHealth() <= 0) return;
        if (m_cinematicProbeReady < 0) m_cinematicProbeReady = now;
        // Rescue's opening sequence is 35.5 seconds long.
        if (m_cinematicProbePlaced < 0 && now - m_cinematicProbeReady >= 43)
        {
            if (ICVar* ignore = gEnv->pConsole->GetCVar("ai_IgnorePlayer")) ignore->Set(1);
            for (CActor* actor : { first, second })
            {
                // The camp and reinforcement shapes cover the target's west
                // side. The south approach is outside both polygons.
                Vec3 pos = target->GetWorldPos() + Vec3(actor == first ? 18.0f : 28.0f, -70, 0);
                pos.z = gEnv->p3DEngine->GetTerrainElevation(pos.x, pos.y) + 0.2f;
                rules->MovePlayer(actor, pos, Ang3(ZERO));
                CryLogAlways("[CrysisCoop] CINEMATIC probe placed channel=%u pos=%.2f,%.2f,%.2f",
                    actor->GetChannelId(), pos.x, pos.y, pos.z);
            }
            m_cinematicProbePlaced = now;
            game.GetServerSynchedStorage()->SetGlobalValue(PhaseKey, 1);
        }
        if (m_cinematicProbePlaced < 0) return;
        if (now >= m_cinematicProbeNextLog)
        {
            m_cinematicProbeNextLog = now + 3;
            bool enabled = false, visible = false, triggered = false;
            script->GetValue("coopEnabled", enabled);
            script->GetValue("coopVisible", visible);
            script->GetValue("triggered", triggered);
            CryLogAlways("[CrysisCoop] CINEMATIC probe server enabled=%d visible=%d triggered=%d phase=%d",
                enabled ? 1 : 0, visible ? 1 : 0, triggered ? 1 : 0, m_cinematicProbePhase);
        }
        if (m_cinematicProbePhase == 0 && now - m_cinematicProbePlaced >= 5)
        {
            m_cinematicProbePhase = 2;
            game.GetServerSynchedStorage()->SetGlobalValue(PhaseKey, 2);
            CryLogAlways("[CrysisCoop] CINEMATIC probe looking channel=%d", m_cinematicProbePlayer);
        }
        bool triggered = false;
        if (m_cinematicProbePhase == 2 && m_cinematicProbeTriggered < 0 && script->GetValue("triggered", triggered) && triggered)
        {
            m_cinematicProbeTriggered = now;
            CryLogAlways("[CrysisCoop] CINEMATIC probe actual trigger entity=%s channel=%d", target->GetName(), m_cinematicProbePlayer);
        }
        // Synched storage carries the latest state, not a queue of every
        // intermediate value. Give both clients time to observe phase 2.
        if (m_cinematicProbePhase == 2 && m_cinematicProbeTriggered >= 0 && now - m_cinematicProbeTriggered >= 5)
        {
            m_cinematicProbePhase = 3;
            game.GetServerSynchedStorage()->SetGlobalValue(PhaseKey, 3);
        }
        return;
    }
    CPlayer* player = static_cast<CPlayer*>(game.GetIGameFramework()->GetClientActor());
    int phase = 0;
    if (!player || !game.GetSynchedStorage() || !game.GetSynchedStorage()->GetGlobalValue(PhaseKey, phase) || !phase) return;
    const bool toward = phase == 2 && player->GetChannelId() == m_cinematicProbePlayer;
    const Vec3 eye = player->GetEntity()->GetWorldPos() + player->GetLocalEyePos();
    Vec3 direction = (target->GetWorldPos() - eye).GetNormalizedSafe();
    if (!toward) direction = -direction;
    player->SetViewRotation(Quat::CreateRotationVDir(direction));
    if (phase != m_cinematicProbePhase)
    {
        m_cinematicProbePhase = phase;
        CryLogAlways("[CrysisCoop] CINEMATIC probe client channel=%u phase=%d toward=%d", player->GetChannelId(), phase, toward ? 1 : 0);
    }
    if (now >= m_cinematicProbeNextLog)
    {
        m_cinematicProbeNextLog = now + 3;
        bool checks[3] = {};
        int index = 0;
        for (const char* test : { "IsInRange", "IsVisible", "CheckZoom" })
        {
            if (gEnv->pScriptSystem->BeginCall(script, test))
            {
                gEnv->pScriptSystem->PushFuncParam(script);
                gEnv->pScriptSystem->EndCall(checks[index]);
            }
            ++index;
        }
        const Vec3 pos = player->GetEntity()->GetWorldPos();
        const Vec3 view = player->GetViewRotation().GetColumn1();
        CryLogAlways("[CrysisCoop] CINEMATIC probe client channel=%u phase=%d range=%d visible=%d zoom=%d pos=%.2f,%.2f,%.2f view=%.2f,%.2f,%.2f",
            player->GetChannelId(), phase, checks[0] ? 1 : 0, checks[1] ? 1 : 0, checks[2] ? 1 : 0,
            pos.x, pos.y, pos.z, view.x, view.y, view.z);
    }
}

void CAIProbe::UpdateUse(CCoopGame& game, float now, bool sample)
{
    auto* framework = game.GetIGameFramework();
    auto* rules = static_cast<CCoopRules*>(game.GetGameRules());
    IEntity* target = gEnv->pEntitySystem->FindEntityByName(m_useProbe.c_str());
    if (!target || !target->GetScriptTable()) return;
    if (gEnv->bServer)
    {
        CActor* first = rules->GetActorByChannelId(1);
        CActor* second = rules->GetActorByChannelId(2);
        if (!first || !second || first->GetHealth() <= 0 || second->GetHealth() <= 0) return;
        if (m_useReady < 0) m_useReady = now;
        // Village's opening lasts 34.2 seconds. Let it finish before placement.
        if (m_usePlaced < 0 && now - m_useReady >= 40)
        {
            if (ICVar* ignore = gEnv->pConsole->GetCVar("ai_IgnorePlayer")) ignore->Set(1);
            AABB bounds;
            target->GetWorldBounds(bounds);
            // A use-button ProximityTrigger is used from inside its box.
            const bool trigger = !strcmp(target->GetClass()->GetName(), "ProximityTrigger");
            for (CActor* actor : { first, second })
            {
                // The jammer's other side is blocked by its main chassis.
                const bool jammer = m_useProbe == "vehicles.asian_radar_jammer_console1";
                const float side = actor == first ? -0.35f : (jammer ? -1.1f : 0.35f);
                Vec3 position = trigger ? target->GetWorldPos() + Vec3(side, 0, 0) :
                    bounds.GetCenter() + target->GetWorldRotation() * Vec3(side, -1.6f, 0);
                position.z = target->GetWorldPos().z + 0.05f;
                rules->MovePlayer(actor, position, Ang3(ZERO));
                CryLogAlways("[CrysisCoop] USE probe placed channel=%u pos=%.3f,%.3f,%.3f bounds=%.3f,%.3f,%.3f",
                    actor->GetChannelId(), position.x, position.y, position.z, bounds.GetCenter().x, bounds.GetCenter().y, bounds.GetCenter().z);
            }
            Script::CallMethod(target->GetScriptTable(), trigger ? "Event_Disable" : "Event_DisableUsable");
            m_usePlaced = now;
            game.GetServerSynchedStorage()->SetGlobalValue(32031, 1);
        }
        if (m_usePlaced >= 0 && !m_useEnabled && now - m_usePlaced >= 4)
        {
            const bool trigger = !strcmp(target->GetClass()->GetName(), "ProximityTrigger");
            Script::CallMethod(target->GetScriptTable(), trigger ? "Event_Enable" : "Event_EnableUsable");
            game.GetServerSynchedStorage()->SetGlobalValue(32031, 2);
            m_useEnabled = true;
        }
        return;
    }
    CPlayer* player = static_cast<CPlayer*>(framework->GetClientActor());
    int phase = 0;
    if (!player || !game.GetSynchedStorage() || !game.GetSynchedStorage()->GetGlobalValue(32031, phase) || !phase) return;
    AABB bounds;
    target->GetWorldBounds(bounds);
    const Vec3 eye = player->GetEntity()->GetWorldPos() + Vec3(0, 0, 1.6f);
    if (!m_usePressed && phase == 2)
        player->SetViewRotation(Quat::CreateRotationVDir((bounds.GetCenter() - eye).GetNormalizedSafe()));
    ScriptHandle offered;
    const bool over = player->GetEntity()->GetScriptTable()->GetValue("OnUseEntityId", offered) && EntityId(offered.n) == target->GetId();
    int usable = -1;
    game.GetSynchedStorage()->GetEntityValue(target->GetId(), 32030, usable);
    int canUse = 0;
    const char* message = "";
    const char* state = "";
    IScriptSystem* scripts = gEnv->pScriptSystem;
    IScriptTable* targetScript = target->GetScriptTable();
    if (targetScript->GetValueType("IsUsable") == svtFunction && scripts->BeginCall(targetScript, "IsUsable"))
    {
        scripts->PushFuncParam(targetScript);
        scripts->PushFuncParam(player->GetEntity()->GetScriptTable());
        scripts->EndCall(canUse);
    }
    // A use trigger has no IsUsable: the interactor's lock offers it.
    else if (scripts->BeginCall(targetScript, "CoopCanUse"))
    {
        scripts->PushFuncParam(targetScript);
        scripts->EndCall(canUse);
    }
    if (scripts->BeginCall(targetScript, "GetState"))
    {
        scripts->PushFuncParam(targetScript);
        scripts->EndCall(state);
    }
    // ProximityTrigger offers its message only from its OccupiedUse state.
    SmartScriptTable stateTable;
    IScriptTable* messageTable = targetScript;
    if (targetScript->GetValueType("GetUsableMessage") != svtFunction && *state && targetScript->GetValue(state, stateTable))
        messageTable = stateTable;
    if (messageTable->GetValueType("GetUsableMessage") == svtFunction && scripts->BeginCall(messageTable, "GetUsableMessage"))
    {
        scripts->PushFuncParam(targetScript);
        scripts->PushFuncParam(canUse);
        scripts->EndCall(message);
    }
    if (sample)
        CryLogAlways("[CrysisCoop] USE probe channel=%u phase=%d offered=%d pressed=%d usable=%d canUse=%d message=%s state=%s",
            player->GetChannelId(), phase, over ? 1 : 0, m_usePressed ? 1 : 0, usable, canUse, message, state);
    if (phase == 2 && canUse == 2 && !m_useArmed)
    {
        m_useArmed = true;
        m_usePlaced = now;
    }
    const bool consumed = m_useArmed && phase == 2 && canUse == 0 && !m_useEnabled;
    if ((phase == 1 && !m_useStale) || consumed)
    {
        SmartScriptTable request(gEnv->pScriptSystem);
        request->SetValue("id", ScriptHandle(target->GetId()));
        request->SetValue("index", 2);
        rules->GetEntity()->GetScriptTable()->SetValue("coopUseRequest", request);
        m_useStale = true;
        if (consumed) m_useEnabled = true;
        CryLogAlways("[CrysisCoop] USE probe stale channel=%u consumed=%d", player->GetChannelId(), consumed ? 1 : 0);
    }
    // Keep the prompt on screen long enough for both clients' visual captures.
    if (phase == 2 && canUse == 2 && over && m_useArmed && now - m_usePlaced >= 4 &&
        !m_usePressed && player->GetChannelId() == m_usePlayer && player->GetPlayerInput())
    {
        player->GetPlayerInput()->OnAction(game.Actions().use, eAAM_OnPress, 1);
        player->GetPlayerInput()->OnAction(game.Actions().use, eAAM_OnRelease, 0);
        m_usePressed = true;
        CryLogAlways("[CrysisCoop] USE probe pressed channel=%u", player->GetChannelId());
    }
    if (sample && !m_capturePath.empty() && gEnv->pRenderer)
    {
        string file;
        file.Format("%s/frame-%04u.jpg", m_capturePath.c_str(), ++m_captureFrame);
        gEnv->pRenderer->ScreenShot(file.c_str());
    }
}

void CAIProbe::UpdateCampaign(CCoopGame& game, float now)
{
    auto* framework = game.GetIGameFramework();
    auto* rules = game.GetGameRules();
    const bool mounted = m_campaignProbe == "Mounted";
    const bool support = m_campaignProbe == "Support";
    const bool sight = m_campaignProbe == "Sight";
    if (m_role == 0 && sight && m_fixturePlaced)
    {
        // Show the camp the way its shape does while nobody is near, let its
        // soldiers settle into their idle behaviors, then step into view.
        if (m_sightShownAt == 0)
        {
            for (const char* name : {"Settlement1", "Settlement2", "Settlement3", "Settlement4"})
                if (IEntity* entity = gEnv->pEntitySystem->FindEntityByName(name)) entity->Hide(false);
            m_sightShownAt = now;
        }
        if (!m_campaignEntered && now - m_sightShownAt >= 5 && PlaceSightPlayers(game, "Settlement1", SightRange()))
        {
            m_campaignEntered = true;
            m_sightPlacedAt = m_observationStarted = now;
            ICVar* cvars[] = { gEnv->pConsole->GetCVar("ai_SOMSpeedRelaxed"), gEnv->pConsole->GetCVar("ai_SightRangeDarkIllumMod"),
                gEnv->pConsole->GetCVar("ai_SightRangeMediumIllumMod"), gEnv->pConsole->GetCVar("ai_UpdateAllAlways"),
                gEnv->pConsole->GetCVar("ai_UpdateInterval"), gEnv->pConsole->GetCVar("ai_MaxVisRaysPerFrame"),
                gEnv->pConsole->GetCVar("ai_IgnoreVisibilityChecks"), gEnv->pConsole->GetCVar("g_difficultyLevel") };
            string values;
            for (ICVar* var : cvars)
                if (var) values += string(" ") + var->GetName() + "=" + var->GetString();
            CryLogAlways("[CrysisCoop] CAMPAIGN sight cvars tod=%.3f%s", gEnv->p3DEngine->GetTimeOfDay()->GetTime(), values.c_str());
            IActorIteratorPtr all = framework->GetIActorSystem()->CreateActorIterator();
            while (IActor* actor = all->Next())
            {
                IAIObject* object = actor->GetEntity()->GetAI();
                IAIActor* ai = object ? object->CastToIAIActor() : nullptr;
                if (!ai || (!actor->IsPlayer() && strncmp(actor->GetEntity()->GetName(), "Settlement", 10) != 0)) continue;
                const AgentPerceptionParameters& p = ai->GetParameters().m_PerceptionParams;
                CryLogAlways("[CrysisCoop] CAMPAIGN sight params name=%s type=%u sight=%.1f fov=%.0f,%.0f env=%.2f,%.2f camo=%.2f vel=%.2f,%.2f stance=%.2f light=%d visual=%.2f persistence=%.2f",
                    actor->GetEntity()->GetName(), object->GetAIType(), p.sightRange, p.FOVPrimary, p.FOVSecondary,
                    p.sightEnvScaleNormal, p.sightEnvScaleAlarmed, p.camoScale, p.velBase, p.velScale, p.stanceScale,
                    p.isAffectedByLight ? 1 : 0, p.perceptionScale.visual, p.targetPersistence);
            }
        }
        // What the AI knows of each player's body: perception scales the
        // sight range by the target's stance and height.
        if (m_campaignEntered)
            for (int channel = 1; channel <= 2; ++channel)
                if (CActor* player = rules->GetActorByChannelId(channel))
                {
                    IAIObject* object = player->GetEntity()->GetAI();
                    IUnknownProxy* proxy = object ? object->GetProxy() : nullptr;
                    SAIBodyInfo body;
                    if (proxy) proxy->QueryBodyInfo(body);
                    const Vec3 base = player->GetEntity()->GetWorldPos();
                    CryLogAlways("[CrysisCoop] CAMPAIGN sight body t=%.2f channel=%d stance=%d actorStance=%d aiHeight=%.2f eyeHeight=%.2f size=%.2f,%.2f collider=%.2f,%.2f invulnerable=%d",
                        now, channel, static_cast<int>(body.stance), static_cast<int>(player->GetStance()),
                        object ? object->GetPos().z - base.z : -1.0f, body.vEyePos.z - base.z,
                        body.stanceSize.min.z, body.stanceSize.max.z, body.colliderSize.min.z, body.colliderSize.max.z,
                        static_cast<CPlayer*>(player)->GetNanoSuit() && static_cast<CPlayer*>(player)->GetNanoSuit()->IsInvulnerable() ? 1 : 0);
                }
        if (m_campaignEntered)
            for (const char* name : {"Settlement1", "Settlement2", "Settlement3", "Settlement4"})
            {
                IEntity* entity = gEnv->pEntitySystem->FindEntityByName(name);
                IAIObject* object = entity ? entity->GetAI() : nullptr;
                IPipeUser* pipe = object ? object->CastToIPipeUser() : nullptr;
                IUnknownProxy* proxy = object ? object->GetProxy() : nullptr;
                if (!pipe) continue;
                float distance = 1000;
                for (int channel = 1; channel <= 2; ++channel)
                    if (CActor* player = rules->GetActorByChannelId(channel))
                        distance = min(distance, (player->GetEntity()->GetWorldPos() - entity->GetWorldPos()).GetLength());
                CryLogAlways("[CrysisCoop] CAMPAIGN sight t=%.2f name=%s since=%.2f type=%d alert=%d distance=%.2f fov=%d",
                    now, name, now - m_sightPlacedAt, static_cast<int>(pipe->GetAttentionTargetType()),
                    proxy ? proxy->GetAlertnessState() : -1, distance,
                    rules->GetActorByChannelId(1) && object->IsPointInFOVCone(rules->GetActorByChannelId(1)->GetEntity()->GetWorldPos() + Vec3(0, 0, 1.2f)) ? 1 : 0);
            }
    }
    if (m_role == 0 && support && m_fixturePlaced && !m_campaignEntered && now - m_placedAt >= 2)
    {
        PlacePerceptionPlayer(game, 1, "Settlement1");
        PlacePerceptionPlayer(game, 2, "Settlement2");
        m_campaignEntered = true;
    }
    // Once the alerted patrol boat holds its attack point, stand the players on
    // the shore in the gunner's open view; behind the houses it only hears them.
    if (m_role == 0 && m_campaignProbe == "Boat" && m_fixturePlaced && !m_campaignEntered)
        if (IEntity* gunner = gEnv->pEntitySystem->FindEntityByName("Boat_Cove2_Gunner"))
            if (IEntity* boat = gEnv->pEntitySystem->FindEntityByName("Boat_Cove2"))
            {
                IActor* crew = framework->GetIActorSystem()->GetActor(gunner->GetId());
                pe_status_dynamics dynamics;
                const bool slow = boat->GetPhysics() && boat->GetPhysics()->GetStatus(&dynamics) && dynamics.v.GetLength() < 3.0f;
                CActor* pair[2] = {rules->GetActorByChannelId(1), rules->GetActorByChannelId(2)};
                if (crew && crew->GetLinkedVehicle() && slow && pair[0] && pair[1] && boat->GetAI() && boat->GetAI()->IsEnabled() &&
                    (boat->GetWorldPos() - Vec3(1496.956f, 2871.180f, 100)).GetLength2D() > 30 && now - m_placedAt > 20)
                {
                    const Vec3 eye = gunner->GetWorldPos() + Vec3(0, 0, 1.5f);
                    Vec3 found[2];
                    int count = 0;
                    for (int y = -40; y <= 40 && count < 2; y += 2)
                        for (int x = -40; x <= 40 && count < 2; x += 2)
                        {
                            Vec3 candidate = boat->GetWorldPos() + Vec3(float(x), float(y), 0);
                            const float distance = Vec3(float(x), float(y), 0).GetLength();
                            if (distance < 15 || distance > 40) continue;
                            candidate.z = gEnv->p3DEngine->GetTerrainElevation(candidate.x, candidate.y);
                            if (candidate.z < gEnv->p3DEngine->GetWaterLevel(&candidate) + 0.3f) continue;
                            if (count && (candidate - found[0]).GetLengthSquared() < 9) continue;
                            IPhysicalEntity* skip[] = {boat->GetPhysics(), gunner->GetPhysics()};
                            ray_hit hit;
                            if (gEnv->pPhysicalWorld->RayWorldIntersection(eye, candidate + Vec3(0, 0, 1.2f) - eye,
                                ent_terrain | ent_static | ent_rigid | ent_sleeping_rigid, rwi_stop_at_pierceable, &hit, 1, skip, 2)) continue;
                            found[count++] = candidate + Vec3(0, 0, 0.3f);
                        }
                    CryLogAlways("[CrysisCoop] CAMPAIGN shore search t=%.2f found=%d", now, count);
                    if (count == 2)
                    {
                        for (int index = 0; index < 2; ++index)
                        {
                            rules->MovePlayer(pair[index], found[index], Ang3(ZERO));
                            CryLogAlways("[CrysisCoop] CAMPAIGN shore channel=%u x=%.3f y=%.3f z=%.3f",
                                pair[index]->GetChannelId(), found[index].x, found[index].y, found[index].z);
                        }
                        m_campaignEntered = true;
                    }
                }
            }
    auto placePlayers = [&]()
    {
        bool held = false;
        if (rules->GetEntity()->GetScriptTable()->GetValue("coopHold", held) && held) return;
        if (m_phaseStarted == 0) m_phaseStarted = now;
        // The source opening briefly reasserts its landing transform while the
        // player collider settles. Begin the encounter after that has finished.
        if (now - m_phaseStarted < 5) return;
        CActor* pair[2] = {rules->GetActorByChannelId(1), rules->GetActorByChannelId(2)};
        if (!pair[0] || !pair[1] || pair[0]->GetHealth() <= 0 || pair[1]->GetHealth() <= 0 ||
            pair[0]->GetSpectatorMode() || pair[1]->GetSpectatorMode()) return;
        Vec3 positions[2] = {Vec3(1510, 2729, 101), Vec3(1525, 2729, 101)};
        if (mounted)
        {
            if (!m_campaignEntered)
            {
                // Enter after the opening releases area triggers, just as a
                // player walking here does. A start already inside misses Enter.
                for (int index = 0; index < 2; ++index)
                    rules->MovePlayer(pair[index], Vec3(1362.63f + 3.0f*index, 3301.34f, 140.1f), Ang3(ZERO));
                m_campaignEntered = true;
                return;
            }
            IEntity* gunner = gEnv->pEntitySystem->FindEntityByName("NorthPoleGuard4");
            if (!gunner || gunner->IsHidden() || !gunner->GetAI()) return;
            IActor* enemy = framework->GetIActorSystem()->GetActor(gunner->GetId());
            if (!enemy || !enemy->GetCurrentItem() || !static_cast<CItem*>(enemy->GetCurrentItem())->IsMounted())
            {
                const Vec3 p = gunner->GetWorldPos();
                CryLogAlways("[CrysisCoop] CAMPAIGN waiting for mounted gunner t=%.2f enabled=%d x=%.3f y=%.3f z=%.3f",
                    now, gunner->GetAI()->IsEnabled() ? 1 : 0, p.x, p.y, p.z);
                return;
            }
            int found = 0;
            const Vec3 origin = gunner->GetWorldPos();
            SMovementState state;
            enemy->GetMovementController()->GetMovementState(state);
            for (int y = -24; y <= 24 && found < 2; y += 2)
                for (int x = -24; x <= 24 && found < 2; x += 2)
                {
                    if (x*x + y*y < 25) continue;
                    Vec3 candidate;
                    Vec3 seed = origin + Vec3(float(x), float(y), 0);
                    seed.z = gEnv->p3DEngine->GetTerrainElevation(seed.x, seed.y) + 0.2f;
                    if (!gunner->GetAI()->GetValidPositionNearby(seed, candidate)) continue;
                    if (candidate.z < gEnv->p3DEngine->GetWaterLevel(&candidate) + 0.3f) continue;
                    const Vec3 toTarget = candidate + Vec3(0, 0, 1.2f) - state.weaponPosition;
                    const float pitch = RAD2DEG(atan2f(toTarget.z, toTarget.GetLength2D()));
                    if (toTarget.GetLengthSquared() > 25*25 || pitch < -8 || pitch > 12 ||
                        !gunner->GetAI()->IsPointInFOVCone(candidate + Vec3(0, 0, 1.2f)) ||
                        (found && (candidate - positions[0]).GetLengthSquared() < 6.25f)) continue;
                    IPhysicalEntity* skip[] = {gunner->GetPhysics(), enemy->GetCurrentItem()->GetEntity()->GetPhysics(), pair[0]->GetEntity()->GetPhysics()};
                    ray_hit hit;
                    if (gEnv->pPhysicalWorld->RayWorldIntersection(state.weaponPosition, toTarget,
                        ent_terrain | ent_static | ent_rigid | ent_sleeping_rigid, rwi_stop_at_pierceable, &hit, 1, skip, 3)) continue;
                    positions[found++] = candidate + Vec3(0, 0, 0.2f);
                }
            if (found != 2)
            {
                CryLogAlways("[CrysisCoop] CAMPAIGN mounted placement waiting t=%.2f found=%d muzzle=%.3f,%.3f,%.3f",
                    now, found, state.weaponPosition.x, state.weaponPosition.y, state.weaponPosition.z);
                return;
            }
        }
        else if (!support)
        {
            // The source settlement shape starts all three boat patrols.
            // This control keeps player AI unregistered to observe their
            // unalerted routes, without supplying route or driver commands.
            positions[0] = Vec3(1510, 2729, 101);
            positions[1] = Vec3(1525, 2729, 101);
        }
        // Sight opens the camp itself, far from the players' start.
        if (sight)
            for (int index = 0; index < 2; ++index) positions[index] = pair[index]->GetEntity()->GetWorldPos();
        for (int index = 0; index < 2; ++index)
        {
            rules->MovePlayer(pair[index], positions[index], Ang3(ZERO));
            // A long observation must not end in a team wipe. AI perception,
            // aim, mounted use and route decisions are entirely the source AI.
            if (CNanoSuit* suit = static_cast<CPlayer*>(pair[index])->GetNanoSuit())
                suit->SetInvulnerability(true);
            CryLogAlways("[CrysisCoop] CAMPAIGN placed mode=%s channel=%u x=%.3f y=%.3f z=%.3f",
                m_campaignProbe.c_str(), pair[index]->GetChannelId(), positions[index].x, positions[index].y, positions[index].z);
        }
        m_fixturePlaced = true;
        m_placedAt = m_observationStarted = now;
        game.GetServerSynchedStorage()->SetGlobalValue(ObservationReadyKey, 1);
        CryLogAlways("[CrysisCoop] AI observation started role=0 t=%.3f", now);
    };
    if (m_role == 0 && !m_fixturePlaced && !game.Intro().BlocksGameplay()) placePlayers();
    const char* const actors[] = {"NorthPoleGuard4", "Settlement1", "Settlement2", "Settlement3", "Settlement4",
        "Boat_Cove1_Driver", "Boat_Cove2_Driver", "LTV_Settlement_Driver", "LTV_Settlement_Gunner", "RoadPatrol1"};
    for (const char* name : actors)
    {
        IEntity* entity = gEnv->pEntitySystem->FindEntityByName(name);
        IActor* actor = entity ? framework->GetIActorSystem()->GetActor(entity->GetId()) : nullptr;
        if (!actor) continue;
        IAIObject* ai = entity->GetAI();
        IPipeUser* pipe = ai ? ai->CastToIPipeUser() : nullptr;
        IAIObject* target = pipe ? pipe->GetAttentionTarget() : nullptr;
        IActor* human = target ? framework->GetIActorSystem()->GetActor(target->GetEntityID()) : nullptr;
        IItem* item = actor->GetCurrentItem();
        IWeapon* weapon = item ? item->GetIWeapon() : nullptr;
        IFireMode* fire = weapon ? weapon->GetFireMode(weapon->GetCurrentFireMode()) : nullptr;
        SmartScriptTable behavior;
        const char* behaviorName = "none";
        if (entity->GetScriptTable() && entity->GetScriptTable()->GetValue("Behaviour", behavior))
            behavior->GetValue("Name", behaviorName);
        if (m_role == 0 && ai)
            CryLogAlways("[CrysisCoop] CAMPAIGN aistate t=%.2f name=%s hidden=%d enabled=%d", now, name, entity->IsHidden() ? 1 : 0, ai->IsEnabled() ? 1 : 0);
        CryLogAlways("[CrysisCoop] CAMPAIGN actor role=%d t=%.2f name=%s ai=%d health=%d behavior=%s targetChannel=%u targetType=%d item=%s mounted=%d fpModel=%d firing=%d",
            m_role, now, name, ai ? 1 : 0, actor->GetHealth(), behaviorName,
            human ? human->GetChannelId() : 0, pipe ? static_cast<int>(pipe->GetAttentionTargetType()) : 0,
            item ? item->GetEntity()->GetClass()->GetName() : "none", item && static_cast<CItem*>(item)->IsMounted() ? 1 : 0,
            item && item->GetEntity()->GetCharacter(0) ? 1 : 0, fire && fire->IsFiring() ? 1 : 0);
        if (m_role == 0 && strcmp(name, "NorthPoleGuard4") == 0)
        {
            IAIActor* aiActor = ai ? ai->CastToIAIActor() : nullptr;
            const SOBJECTSTATE* state = aiActor ? aiActor->GetState() : nullptr;
            IUnknownProxy* proxy = ai ? ai->GetProxy() : nullptr;
            IWeapon* proxyWeapon = proxy ? proxy->GetCurrentWeapon() : nullptr;
            IFireMode* proxyFire = proxyWeapon ? proxyWeapon->GetFireMode(proxyWeapon->GetCurrentFireMode()) : nullptr;
            SAIWeaponInfo weaponInfo;
            if (proxy) proxy->QueryWeaponInfo(weaponInfo);
            SMovementState movement;
            if (actor->GetMovementController()) actor->GetMovementController()->GetMovementState(movement);
            const Vec3 targetPos = target ? target->GetPos() : Vec3(ZERO);
            const Vec3 aim = state ? state->vAimTargetPos : Vec3(ZERO);
            const Vec3 shoot = state ? state->vShootTargetPos : Vec3(ZERO);
            CryLogAlways("[CrysisCoop] CAMPAIGN mounted t=%.2f targetName=%s targetAIType=%u targetEntity=%u targetPos=%.3f,%.3f,%.3f threat=%d fireMode=%d firePipe=%d fireRequest=%d aimValid=%d obstructed=%d isAiming=%d aim=%.3f,%.3f,%.3f shoot=%.3f,%.3f,%.3f actorCanFire=%d itemBusy=%d proxyEnabled=%d proxyMatches=%d proxyCanFire=%d proxyOutAmmo=%d proxyFiring=%d proxyReloading=%d lastShot=%.3f",
                now, target ? target->GetName() : "none", target ? target->GetAIType() : 0, target ? target->GetEntityID() : 0,
                targetPos.x, targetPos.y, targetPos.z, pipe ? static_cast<int>(pipe->GetAttentionTargetThreat()) : 0,
                pipe ? static_cast<int>(pipe->GetFireMode()) : 0, pipe && pipe->IsUsingPipe("fire_mounted_weapon") ? 1 : 0,
                state && state->fire ? 1 : 0, state && state->aimTargetIsValid ? 1 : 0, state && state->aimObstructed ? 1 : 0,
                movement.isAiming ? 1 : 0, aim.x, aim.y, aim.z, shoot.x, shoot.y, shoot.z,
                static_cast<CPlayer*>(actor)->CanFire() ? 1 : 0, item && item->IsBusy() ? 1 : 0,
                proxy && proxy->IsEnabled() ? 1 : 0, proxyWeapon && proxyWeapon == weapon ? 1 : 0,
                proxyWeapon && proxyWeapon->CanFire() ? 1 : 0, weaponInfo.outOfAmmo ? 1 : 0,
                proxyFire && proxyFire->IsFiring() ? 1 : 0, weaponInfo.isReloading ? 1 : 0, weaponInfo.lastShotTime.GetSeconds());
        }
    }
    // Compare the turret's direction on server and clients.
    if (IEntity* gunner = gEnv->pEntitySystem->FindEntityByName("Boat_Cove2_Gunner"))
        if (IActor* crew = framework->GetIActorSystem()->GetActor(gunner->GetId()))
            if (IVehicle* vehicle = crew->GetLinkedVehicle())
                if (IItem* gun = framework->GetIItemSystem()->GetItem(vehicle->GetCurrentWeaponId(gunner->GetId())))
                {
                    const Vec3 forward = gun->GetEntity()->GetWorldRotation().GetColumn1();
                    CryLogAlways("[CrysisCoop] CAMPAIGN turret role=%d t=%.2f yaw=%.1f pitch=%.1f",
                        m_role, now, RAD2DEG(atan2f(-forward.x, forward.y)), RAD2DEG(asinf(CLAMP(forward.z, -1.0f, 1.0f))));
                }
    // Vehicle crews: the seat weapon is the vehicle's, not the actor's item.
    if (m_role == 0)
        for (const char* name : {"Boat_Cove1_Gunner", "Boat_Cove2_Gunner", "Boat_Cove4_Gunner", "LTV_Settlement_Gunner"})
        {
            IEntity* entity = gEnv->pEntitySystem->FindEntityByName(name);
            IActor* actor = entity ? framework->GetIActorSystem()->GetActor(entity->GetId()) : nullptr;
            if (!actor) continue;
            IVehicle* vehicle = actor->GetLinkedVehicle();
            IAIObject* ai = entity->GetAI();
            IPipeUser* pipe = ai ? ai->CastToIPipeUser() : nullptr;
            IAIActor* aiActor = ai ? ai->CastToIAIActor() : nullptr;
            const SOBJECTSTATE* state = aiActor ? aiActor->GetState() : nullptr;
            IItem* seatItem = vehicle ? framework->GetIItemSystem()->GetItem(vehicle->GetCurrentWeaponId(entity->GetId())) : nullptr;
            IWeapon* seatWeapon = seatItem ? seatItem->GetIWeapon() : nullptr;
            IFireMode* seatFire = seatWeapon ? seatWeapon->GetFireMode(seatWeapon->GetCurrentFireMode()) : nullptr;
            IUnknownProxy* proxy = ai ? ai->GetProxy() : nullptr;
            IWeapon* proxyWeapon = proxy ? proxy->GetCurrentWeapon() : nullptr;
            SmartScriptTable behavior, aiTable;
            const char* behaviorName = "none";
            bool active = false;
            if (IScriptTable* table = entity->GetScriptTable())
            {
                if (table->GetValue("Behaviour", behavior)) behavior->GetValue("Name", behaviorName);
                if (table->GetValue("AI", aiTable)) aiTable->GetValue("bGunnerActive", active);
            }
            const char* pipes[] = {"heliMG_startfire", "heliMG_stopfire", "invehiclegunner_shoot2_start", "invehiclegunner_shoot_next",
                "vehicle_gunner_shoot", "devalue_target", "do_nothing"};
            string using_;
            for (const char* candidate : pipes)
                if (pipe && pipe->IsUsingPipe(candidate)) { if (!using_.empty()) using_ += ","; using_ += candidate; }
            const Vec3 shoot = state ? state->vShootTargetPos : Vec3(ZERO);
            CryLogAlways("[CrysisCoop] CAMPAIGN gunner t=%.2f name=%s vehicle=%s seat=%s behavior=%s active=%d pipes=%s targetType=%d fireMode=%d fireRequest=%d aimValid=%d obstructed=%d shoot=%.1f,%.1f,%.1f seatWeapon=%s owner=%u canFire=%d firing=%d ammo=%d proxyWeapon=%d",
                now, name, vehicle ? vehicle->GetEntity()->GetName() : "none",
                vehicle && vehicle->GetSeatForPassenger(entity->GetId()) ? vehicle->GetSeatForPassenger(entity->GetId())->GetSeatName() : "none",
                behaviorName, active ? 1 : 0, using_.empty() ? "-" : using_.c_str(),
                pipe ? static_cast<int>(pipe->GetAttentionTargetType()) : 0, pipe ? static_cast<int>(pipe->GetFireMode()) : 0,
                state && state->fire ? 1 : 0, state && state->aimTargetIsValid ? 1 : 0, state && state->aimObstructed ? 1 : 0,
                shoot.x, shoot.y, shoot.z, seatItem ? seatItem->GetEntity()->GetClass()->GetName() : "none",
                seatItem ? seatItem->GetOwnerId() : 0, seatWeapon && seatWeapon->CanFire() ? 1 : 0,
                seatFire && seatFire->IsFiring() ? 1 : 0, seatFire ? seatFire->GetAmmoCount() : -1,
                proxyWeapon ? (proxyWeapon == seatWeapon ? 2 : 1) : 0);
            if (ai && vehicle)
            {
                SMovementState movement;
                if (actor->GetMovementController()) actor->GetMovementController()->GetMovementState(movement);
                const Vec3 aiPos = ai->GetPos();
                Vec3 water = aiPos;
                const AgentParameters* params = aiActor ? &aiActor->GetParameters() : nullptr;
                string rays;
                for (int channel = 1; channel <= 2; ++channel)
                    if (CActor* player = rules->GetActorByChannelId(channel))
                    {
                        IPhysicalEntity* skip[] = {vehicle->GetEntity()->GetPhysics(), entity->GetPhysics()};
                        const Vec3 chest = player->GetEntity()->GetWorldPos() + Vec3(0, 0, 1.2f);
                        ray_hit hit;
                        const int blocked = gEnv->pPhysicalWorld->RayWorldIntersection(aiPos, chest - aiPos,
                            ent_terrain | ent_static | ent_rigid | ent_sleeping_rigid, rwi_stop_at_pierceable, &hit, 1, skip, 2);
                        string part;
                        part.Format("%s%d:dist=%.1f,blocked=%d,fov=%d", rays.empty() ? "" : ";", channel, (chest - aiPos).GetLength(),
                            blocked, ai->IsPointInFOVCone(chest) ? 1 : 0);
                        rays += part;
                    }
                CryLogAlways("[CrysisCoop] CAMPAIGN gunner eye t=%.2f name=%s aiPos=%.2f,%.2f,%.2f entity=%.2f,%.2f,%.2f eye=%.2f,%.2f,%.2f water=%.2f sight=%.1f fov=%.1f,%.1f rays=%s",
                    now, name, aiPos.x, aiPos.y, aiPos.z, entity->GetWorldPos().x, entity->GetWorldPos().y, entity->GetWorldPos().z,
                    movement.eyePosition.x, movement.eyePosition.y, movement.eyePosition.z, gEnv->p3DEngine->GetWaterLevel(&water),
                    params ? params->m_PerceptionParams.sightRange : -1.0f,
                    params ? params->m_PerceptionParams.FOVPrimary : -1.0f, params ? params->m_PerceptionParams.FOVSecondary : -1.0f,
                    rays.c_str());
            }
        }
    for (const char* name : {"Boat_Cove1", "Boat_Cove2", "Boat_Cove4", "LTV_Settlement", "LTV_Houses"})
    {
        IEntity* entity = gEnv->pEntitySystem->FindEntityByName(name);
        IVehicle* vehicle = entity ? framework->GetIVehicleSystem()->GetVehicle(entity->GetId()) : nullptr;
        if (!vehicle) continue;
        SmartScriptTable state, aiTable;
        const char* path = "none";
        int driverAI = -1;
        if (IScriptTable* table = entity->GetScriptTable())
        {
            if (table->GetValue("State", state)) state->GetValue("aiDriver", driverAI);
            if (table->GetValue("AI", aiTable)) aiTable->GetValue("tankClosePathName", path);
        }
        const Vec3 pos = entity->GetWorldPos();
        IAIObject* ai = entity->GetAI();
        float pathDistance = -1, pathLength = 0;
        if (m_role == 0 && strcmp(path, "none") != 0)
        {
            Vec3 nearest = pos;
            bool loop = false;
            gEnv->pAISystem->GetNearestPointOnPath(path, pos, nearest, loop, pathLength);
            if (pathLength > 0) pathDistance = (pos - nearest).GetLength2D();
        }
        CryLogAlways("[CrysisCoop] CAMPAIGN vehicle role=%d t=%.2f name=%s ai=%d enabled=%d driver=%u aiDriver=%d path=%s x=%.3f y=%.3f z=%.3f pathDistance=%.3f pathLength=%.3f",
            m_role, now, name, ai ? 1 : 0, ai && ai->IsEnabled() ? 1 : 0,
            vehicle->GetDriver() ? vehicle->GetDriver()->GetEntityId() : 0, driverAI, path, pos.x, pos.y, pos.z, pathDistance, pathLength);
        if (m_role == 0 && ai)
        {
            pe_status_dynamics dynamics;
            const float speed = entity->GetPhysics() && entity->GetPhysics()->GetStatus(&dynamics) ? dynamics.v.GetLength() : -1.0f;
            IAIActor* aiActor = ai->CastToIAIActor();
            const SOBJECTSTATE* state = aiActor ? aiActor->GetState() : nullptr;
            IPipeUser* pipe = ai->CastToIPipeUser();
            CryLogAlways("[CrysisCoop] CAMPAIGN drive t=%.2f name=%s speed=%.2f desired=%.2f urgency=%.2f moveDir=%.2f,%.2f,%.2f pathEnd=%.2f pathPoints=%d goalPipe=%d targetType=%d",
                now, name, speed, state ? state->fDesiredSpeed : -1.0f, state ? state->fMovementUrgency : -1.0f,
                state ? state->vMoveDir.x : 0.0f, state ? state->vMoveDir.y : 0.0f, state ? state->vMoveDir.z : 0.0f,
                state ? state->fDistanceToPathEnd : -1.0f, state ? static_cast<int>(state->remainingPath.size()) : -1,
                pipe ? pipe->GetGoalPipeId() : -1, pipe ? static_cast<int>(pipe->GetAttentionTargetType()) : 0);
            if (strncmp(name, "LTV", 3) == 0 && state && state->fDesiredSpeed > 1 && speed >= 0 && speed < 1.5f)
            {
                AABB box;
                entity->GetWorldBounds(box);
                box.Expand(Vec3(2, 2, 1));
                IPhysicalEntity** list = nullptr;
                const int count = gEnv->pPhysicalWorld->GetEntitiesInBox(box.min, box.max, list, ent_all);
                string near;
                for (int i = 0; i < count; ++i)
                {
                    IEntity* other = gEnv->pEntitySystem->GetEntityFromPhysics(list[i]);
                    if (other == entity || (other && other->GetParent() == entity)) continue;
                    pe_status_pos where;
                    list[i]->GetStatus(&where);
                    string part;
                    part.Format("%s%s(type=%d hidden=%d %.1f,%.1f,%.1f)", near.empty() ? "" : ";", other ? other->GetName() : "static",
                        list[i]->GetType(), other && other->IsHidden() ? 1 : 0, where.pos.x, where.pos.y, where.pos.z);
                    near += part;
                }
                const Vec3 forward = entity->GetWorldRotation().GetColumn1();
                CryLogAlways("[CrysisCoop] CAMPAIGN blocked t=%.2f name=%s forward=%.2f,%.2f near=%s",
                    now, name, forward.x, forward.y, near.c_str());
            }
        }
    }
    if (m_role == 0)
        for (int index = 1; index <= 12; ++index)
        {
            string name;
            name.Format("AIReinforcementSpot%d", index);
            IEntity* entity = gEnv->pEntitySystem->FindEntityByName(name.c_str());
            if (!entity || !entity->GetScriptTable()) continue;
            int enabled = -1;
            entity->GetScriptTable()->GetValue("bNowEnabled", enabled);
            CryLogAlways("[CrysisCoop] CAMPAIGN support t=%.2f name=%s ai=%d enabled=%d",
                now, name.c_str(), entity->GetAI() ? 1 : 0, enabled);
        }
}

void CAIProbe::UpdateIsland(CCoopGame& game, float now)
{
    CActor* first = game.GetGameRules()->GetActorByChannelId(1);
    CActor* second = game.GetGameRules()->GetActorByChannelId(2);
    auto* storage = game.GetServerSynchedStorage();
    if (!first || !second || !storage) return;
    int killed = -1, stage = -1, checkpoint = -1;
    storage->GetGlobalValue(32010, killed);
    storage->GetGlobalValue(32013, stage);
    storage->GetGlobalValue(32011, checkpoint);
    const bool alive = first->GetHealth() > 0 && second->GetHealth() > 0 &&
        !first->GetSpectatorMode() && !second->GetSpectatorMode();
    const CNanoSuit* suit1 = static_cast<CPlayer*>(first)->GetNanoSuit();
    const CNanoSuit* suit2 = static_cast<CPlayer*>(second)->GetNanoSuit();
    const bool vulnerable = (!suit1 || !suit1->IsInvulnerable()) && (!suit2 || !suit2->IsInvulnerable());
    const char* event = nullptr;
    bool lethalFirst = false, lethalSecond = false;
    auto move = [&](CActor* actor, const char* name, const Vec3& offset)
    {
        if (IEntity* marker = gEnv->pEntitySystem->FindEntityByName(name))
        {
            const Vec3 pos = marker->GetWorldPos() + offset;
            game.GetGameRules()->MovePlayer(actor, pos, Ang3(ZERO));
            CryLogAlways("[CrysisCoop] ISLAND probe move channel=%u marker=%s x=%.3f y=%.3f z=%.3f",
                actor->GetChannelId(), name, pos.x, pos.y, pos.z);
        }
    };
    switch (m_checkpointPhase)
    {
    case 0:
        if (alive && stage == 0 && now - m_placedAt >= 3)
        { move(second, "CoopIslandEntryTarget", Vec3(0,0,0.2f)); event = "entry-player2"; }
        break;
    case 1:
        if (alive && vulnerable && stage == 1 && now - m_checkpointChanged >= 3)
        { event = "single-initial"; lethalSecond = true; }
        break;
    case 2:
        if (alive && vulnerable && now - m_checkpointChanged >= 3) event = "single-initial-recovered";
        break;
    case 3:
        if (alive && vulnerable && killed == 1)
        { event = "wipe-partial"; lethalFirst = lethalSecond = true; }
        break;
    case 4:
        if (alive && stage == 0 && killed == 0)
        { move(first, "CoopIslandEntryTarget", Vec3(0,0,0.2f)); event = "rollback-entry-player1"; }
        break;
    case 5:
        if (alive && stage == 1 && now - m_checkpointChanged >= 3) event = "rollback-recovered";
        break;
    case 6:
        if (alive && killed == 3 && stage == 2)
        { move(first, "CoopIslandRally", Vec3(0,0,0.2f)); event = "rally-player1-only"; }
        break;
    case 7:
        if (alive && stage == 2 && now - m_checkpointChanged >= 3)
        { move(second, "CoopIslandRally", Vec3(4,0,0.2f)); event = "rally-player2"; }
        break;
    case 8:
        if (alive && vulnerable && stage == 3 && checkpoint == 1 && now - m_checkpointChanged >= 3)
        { event = "single-complete"; lethalSecond = true; }
        break;
    case 9:
        if (alive && vulnerable && now - m_checkpointChanged >= 3)
        { event = "wipe-complete"; lethalFirst = lethalSecond = true; }
        break;
    case 10:
        if (alive && stage == 3 && checkpoint == 1) event = "complete-recovered";
        break;
    }
    if (!event) return;
    if (lethalFirst || lethalSecond)
    {
        m_returnTarget = 0;
        storage->SetGlobalValue(ReturnFireKey, 0);
        CActor* pair[2] = { first, second };
        for (int i = 0; i < 2; ++i)
            if (i == 0 ? lethalFirst : lethalSecond)
            {
                HitInfo hit;
                hit.targetId = pair[i]->GetEntityId();
                hit.damage = 10000;
                hit.type = game.GetGameRules()->GetHitTypeId("bullet");
                hit.dir = Vec3(0,0,-1);
                hit.pos = pair[i]->GetEntity()->GetWorldPos();
                game.GetGameRules()->ServerHit(hit);
                if (i == 1) CryLogAlways("[CrysisCoop] COOP probe lethal channel=2 health=%d", second->GetHealth());
            }
        if ((lethalFirst && first->GetHealth() > 0) || (lethalSecond && second->GetHealth() > 0)) return;
    }
    CryLogAlways("[CrysisCoop] ISLAND probe event=%s stage=%d killed=%d health1=%d health2=%d t=%.3f",
        event, stage, killed, first->GetHealth(), second->GetHealth(), now);
    ++m_checkpointPhase;
    m_checkpointChanged = now;
}

void CAIProbe::UpdateCheckpoint(CCoopGame& game, float now)
{
    CActor* first = game.GetGameRules()->GetActorByChannelId(1);
    CActor* second = game.GetGameRules()->GetActorByChannelId(2);
    auto* storage = game.GetServerSynchedStorage();
    if (!first || !second || !storage) return;
    int killed = -1;
    storage->GetGlobalValue(32010, killed);
    const bool bothAlive = first->GetHealth() > 0 && second->GetHealth() > 0;
    const CNanoSuit* firstSuit = static_cast<CPlayer*>(first)->GetNanoSuit();
    const CNanoSuit* secondSuit = static_cast<CPlayer*>(second)->GetNanoSuit();
    const bool vulnerable = (!firstSuit || !firstSuit->IsInvulnerable()) &&
        (!secondSuit || !secondSuit->IsInvulnerable());
    const char* event = nullptr;
    bool lethalFirst = false, lethalSecond = false;
    switch (m_checkpointPhase)
    {
    case 0:
        if (now - m_placedAt >= 8 && bothAlive && vulnerable && killed == 0)
        { event = "single-initial"; lethalSecond = true; }
        break;
    case 1:
        if (bothAlive && now - m_checkpointChanged >= 3) event = "single-initial-recovered";
        break;
    case 2:
        if (bothAlive && vulnerable && killed == 1)
        { event = "wipe-partial"; lethalFirst = lethalSecond = true; }
        break;
    case 3:
        if (bothAlive && killed == 0 && !first->GetSpectatorMode() && !second->GetSpectatorMode())
        {
            bool restored = true;
            for (int i = 1; i <= 3; ++i)
            {
                string name;
                name.Format("CoopEnemy%d", i);
                IEntity* entity = gEnv->pEntitySystem->FindEntityByName(name.c_str());
                IActor* enemy = entity ? game.GetIGameFramework()->GetIActorSystem()->GetActor(entity->GetId()) : nullptr;
                restored = restored && enemy && enemy->GetHealth() > 0;
            }
            if (restored) event = "wipe-partial-recovered";
        }
        break;
    case 4:
        if (bothAlive && vulnerable && killed == 3)
        { event = "single-complete"; lethalSecond = true; }
        break;
    case 5:
        if (bothAlive && now - m_checkpointChanged >= 3) event = "single-complete-recovered";
        break;
    case 6:
        if (bothAlive && vulnerable && now - m_checkpointChanged >= 5)
        { event = "wipe-complete"; lethalFirst = lethalSecond = true; }
        break;
    case 7:
        if (bothAlive) event = "wipe-complete-recovered";
        break;
    }
    if (!event) return;
    if (m_checkpointPhase == 2)
    {
        m_returnTarget = 0;
        storage->SetGlobalValue(ReturnFireKey, 0);
    }
    // Deliberately synthetic lethal hits, using the ordinary Lua death path.
    // Recovery is entirely the production respawn path, never a probe revive.
    CActor* pair[2] = { first, second };
    for (int i = 0; i < 2; ++i)
        if (i == 0 ? lethalFirst : lethalSecond)
        {
            HitInfo hit;
            hit.targetId = pair[i]->GetEntityId();
            hit.damage = 10000;
            hit.type = game.GetGameRules()->GetHitTypeId("bullet");
            hit.dir = Vec3(0, 0, -1);
            hit.pos = pair[i]->GetEntity()->GetWorldPos();
            game.GetGameRules()->ServerHit(hit);
            if (i == 1) CryLogAlways("[CrysisCoop] COOP probe lethal channel=2 health=%d", second->GetHealth());
        }
    if ((lethalFirst && first->GetHealth() > 0) || (lethalSecond && second->GetHealth() > 0))
    {
        CryLogAlways("[CrysisCoop] COOP checkpoint probe rejected event=%s health1=%d health2=%d",
            event, first->GetHealth(), second->GetHealth());
        return;
    }
    CryLogAlways("[CrysisCoop] COOP checkpoint probe event=%s killed=%d health1=%d health2=%d t=%.3f",
        event, killed, first->GetHealth(), second->GetHealth(), now);
    ++m_checkpointPhase;
    m_checkpointChanged = now;
}

void CAIProbe::UpdatePerception(CCoopGame& game, float now, bool sample)
{
    auto* framework = game.GetIGameFramework();
    if (m_role == 0 && m_fixturePlaced && game.GetServerSynchedStorage())
    {
        const float elapsed = now - m_placedAt;
        const int phase = elapsed < 8 ? 0 : elapsed < 20 ? 1 : elapsed < 32 ? 2 : elapsed < 44 ? 3 : 4;
        if (phase != m_perceptionPhase)
        {
            m_perceptionPhase = phase;
            m_phaseStarted = now;
            m_nextPerceptionPlacement = now;
            game.GetServerSynchedStorage()->SetGlobalValue(PerceptionPhaseKey, phase);
            CryLogAlways("[CrysisCoop] AI perception phase=%d t=%.3f", phase, now);
        }
        if ((phase == 2 || phase == 3) && now >= m_nextPerceptionPlacement)
        {
            const int channel = phase == 2 ? 1 : 2;
            bool acquired = false;
            IActorIteratorPtr enemies = framework->GetIActorSystem()->CreateActorIterator();
            while (IActor* enemy = enemies->Next())
                if (!enemy->IsPlayer() && enemy->GetEntity()->GetAI())
                    if (IPipeUser* pipe = enemy->GetEntity()->GetAI()->CastToIPipeUser())
                        if (IAIObject* target = pipe->GetAttentionTarget())
                            if (IActor* human = framework->GetIActorSystem()->GetActor(target->GetEntityID()))
                                acquired = acquired || (human->GetChannelId() == channel && pipe->GetAttentionTargetType() == AITARGET_VISUAL);
            if (!acquired) PlacePerceptionPlayer(game, channel);
            m_nextPerceptionPlacement = now + 3;
        }
    }
    if (m_role > 0 && game.GetSynchedStorage())
    {
        int phase = -1;
        if (game.GetSynchedStorage()->GetGlobalValue(PerceptionPhaseKey, phase))
        {
            CPlayer* local = static_cast<CPlayer*>(framework->GetClientActor());
            IPlayerInput* input = local ? local->GetPlayerInput() : nullptr;
            CNanoSuit* suit = local ? local->GetNanoSuit() : nullptr;
            const bool cloak = phase == 1 || (phase == 2 && m_role == 2) || (phase == 3 && m_role == 1);
            const bool retry = suit && now >= m_nextSuitAction &&
                (cloak ? !suit->GetCloak()->IsActive() && suit->GetSuitEnergy() >= 30 : suit->GetCloak()->IsActive());
            if ((phase != m_perceptionPhase || retry) && input && local->GetHealth() > 0 && !local->GetSpectatorMode())
            {
                input->OnAction(cloak ? game.Actions().suitcloak : game.Actions().defensemode, eAAM_OnPress, 1);
                if (phase != m_perceptionPhase) m_phaseStarted = now;
                m_perceptionPhase = phase;
                m_nextSuitAction = now + 1;
                CryLogAlways("[CrysisCoop] AI perception action role=%d phase=%d cloak=%d", m_role, phase, cloak ? 1 : 0);
            }
        }
    }
    if (!sample || m_perceptionPhase < 0) return;
    auto* actors = framework->GetIActorSystem();
    IActorIteratorPtr it = actors->CreateActorIterator();
    while (IActor* actor = it->Next())
    {
        auto* player = static_cast<CPlayer*>(actor);
        if (actor->IsPlayer())
        {
            CNanoSuit* suit = player->GetNanoSuit();
            IAIObject* object = actor->GetEntity()->GetAI();
            IAIActor* ai = object ? object->CastToIAIActor() : nullptr;
            if (suit)
                CryLogAlways("[CrysisCoop] AI perception probe role=%d phase=%d channel=%u mode=%d state=%d scale=%.3f targetScale=%.3f health=%d energy=%.3f",
                    m_role, m_perceptionPhase, actor->GetChannelId(), static_cast<int>(suit->GetMode()),
                    suit->GetCloak()->GetState(), ai ? ai->GetParameters().m_fCloakScale : -1.0f,
                    ai ? ai->GetParameters().m_fCloakScaleTarget : -1.0f, actor->GetHealth(), suit->GetSuitEnergy());
        }
        else if (m_role == 0 && actor->GetEntity()->GetAI())
        {
            IPipeUser* pipe = actor->GetEntity()->GetAI()->CastToIPipeUser();
            IAIObject* target = pipe ? pipe->GetAttentionTarget() : nullptr;
            CPlayer* targetPlayer = target ? static_cast<CPlayer*>(actors->GetActor(target->GetEntityID())) : nullptr;
            float distance = 10000;
            bool bothCloaked = true;
            IActorIteratorPtr players = actors->CreateActorIterator();
            while (IActor* human = players->Next())
                if (human->IsPlayer())
                {
                    distance = min(distance, (human->GetEntity()->GetWorldPos() - actor->GetEntity()->GetWorldPos()).GetLength());
                    CNanoSuit* suit = static_cast<CPlayer*>(human)->GetNanoSuit();
                    bothCloaked = bothCloaked && suit && suit->GetCloak()->IsActive();
                }
            if (targetPlayer)
                distance = (targetPlayer->GetEntity()->GetWorldPos() - actor->GetEntity()->GetWorldPos()).GetLength();
            const bool cloak = targetPlayer && targetPlayer->GetNanoSuit()
                ? targetPlayer->GetNanoSuit()->GetCloak()->IsActive() : bothCloaked;
            CryLogAlways("[CrysisCoop] AI perception target phase=%d name=%s channel=%u type=%d distance=%.3f cloak=%d phaseElapsed=%.3f",
                m_perceptionPhase, actor->GetEntity()->GetName(), targetPlayer ? targetPlayer->GetChannelId() : 0,
                pipe ? static_cast<int>(pipe->GetAttentionTargetType()) : 0, distance, cloak ? 1 : 0, now - m_phaseStarted);
        }
    }
}

void CAIProbe::UpdateView(SViewParams& params)
{
    if (IActor* local = g_pGame->GetIGameFramework()->GetClientActor())
        static_cast<CPlayer*>(local)->UpdateView(params);
}

void CAIProbe::PostUpdateView(SViewParams& params)
{
    if (IActor* local = g_pGame->GetIGameFramework()->GetClientActor())
        static_cast<CPlayer*>(local)->PostUpdateView(params);
    if (m_vehicleProbe)
    {
        if (IEntity* subject = gEnv->pEntitySystem->FindEntityByName(m_role == 1 ? "LTV_Settlement" : "Boat_Cove2"))
        {
            params.position = subject->GetWorldPos() + Vec3(4, -5, 3.5f);
            params.rotation = Quat::CreateRotationVDir((subject->GetWorldPos() + Vec3(0, 0, 1.3f) - params.position).GetNormalizedSafe());
            params.fov = DEG2RAD(60.0f);
            params.blend = false;
        }
        return;
    }
    if (!m_campaignProbe.empty())
    {
        const char* name = m_campaignProbe == "Mounted" ? "NorthPoleGuard4" :
            m_campaignProbe == "Support" ? (m_role == 1 ? "Settlement1" : "LTV_Settlement") :
            m_campaignProbe == "Sight" ? "Settlement1" :
            m_campaignProbe == "Boat" ? "Boat_Cove2" : (m_role == 1 ? "Boat_Cove1" : "Boat_Cove2");
        if (IEntity* subject = gEnv->pEntitySystem->FindEntityByName(name))
        {
            params.position = subject->GetWorldPos() + (m_campaignProbe == "Mounted" ? Vec3(3, -4, 1.8f) : Vec3(6, -7, 5));
            params.rotation = Quat::CreateRotationVDir((subject->GetWorldPos() + Vec3(0, 0, 1) - params.position).GetNormalizedSafe());
            params.fov = DEG2RAD(65.0f);
            params.blend = false;
        }
        return;
    }
    // Change only the final render camera, after player aim/weapon processing.
    if (IEntity* subject = gEnv->pEntitySystem->FindEntityByName("CoopEnemy1"))
    {
        params.position = subject->GetWorldPos() + Vec3(4, -4, 3);
        params.rotation = Quat::CreateRotationVDir((subject->GetWorldPos() + Vec3(0, 0, 0.8f) - params.position).GetNormalizedSafe());
        params.fov = DEG2RAD(60.0f);
        params.blend = false;
    }
}

void CAIProbe::OnLoadingError(ILevelInfo*, const char* error)
{
    m_loaded = false;
    CryLogAlways("[CrysisCoop] AI loading error=%s", error);
}
void CAIProbe::OnLevelNotFound(const char* name)
{
    CryLogAlways("[CrysisCoop] AI level not found=%s", name);
}
void CAIProbe::OnHit(const HitInfo& hit)
{
    IEntity* shooter = gEnv->pEntitySystem->GetEntity(hit.shooterId);
    IEntity* target = gEnv->pEntitySystem->GetEntity(hit.targetId);
    CryLogAlways("[CrysisCoop] AI hit role=%d shooter=%u target=%u damage=%.2f bullet=%d shooterName=%s targetName=%s remote=%d",
        m_role, hit.shooterId, hit.targetId, hit.damage, hit.bulletType,
        shooter ? shooter->GetName() : "none", target ? target->GetName() : "none", hit.remote ? 1 : 0);
}
void CAIProbe::Shutdown(CCoopGame& game)
{
    if (s_spawnRegistrationAdded && gEnv->pEntitySystem) gEnv->pEntitySystem->RemoveSink(&s_spawnRegistration);
    s_spawnRegistrationAdded = s_spawnRegistration.enabled = false;
    if (m_captureLog)
    {
        fclose(m_captureLog);
        m_captureLog = nullptr;
    }
    if (m_role < 0)
    {
        game.GetIGameFramework()->GetILevelSystem()->RemoveListener(this);
        return;
    }
    if (m_viewActor)
        if (IActor* local = game.GetIGameFramework()->GetClientActor())
        {
            local->GetGameObject()->ReleaseView(this);
            local->GetGameObject()->CaptureView(static_cast<CPlayer*>(local));
        }
    if (m_listening && game.GetGameRules())
        game.GetGameRules()->RemoveHitListener(this);
    game.GetIGameFramework()->GetILevelSystem()->RemoveListener(this);
    m_role = -1;
}
