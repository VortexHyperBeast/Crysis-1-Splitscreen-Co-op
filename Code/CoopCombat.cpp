#include "StdAfx.h"
#include "SplitScreen.h"
#include "CoopCombat.h"
#include "CoopRules.h"
#include "CoopMode.h"
#include "CoopRadar.h"
#include "CoopAIActivation.h"
#include "CoopRevive.h"
#include <IAISystem.h>
#include <IMaterialEffects.h>
#include "ItemSharedParams.h"
#include "Game.h"
#include "GameCVars.h"
#include "WeaponSystem.h"
#include "Projectile.h"
#include "Weapon.h"
#include "Actor.h"
#include "CoopGrunt.h"
#include <deque>
#include <map>
#include <set>
#include <IItemSystem.h>
#include <ICmdLine.h>
#include <IVehicleSystem.h>
#include "CoopText.h"
#include <windows.h>

namespace
{
constexpr TSynchedKey FriendlyFireKey = 32018;
constexpr TSynchedKey FriendlyNpcKey = 32019;
constexpr TSynchedKey ShowKillsKey = 32063;

IActor* Actor(EntityId id)
{
    return g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(id);
}

IActor* SourcePlayer(EntityId id)
{
    auto* framework = g_pGame->GetIGameFramework();
    for (int depth = 0; id && depth < 3; ++depth)
    {
        if (IActor* actor = Actor(id)) return actor->IsPlayer() ? actor : nullptr;
        if (IVehicle* vehicle = framework->GetIVehicleSystem()->GetVehicle(id))
        {
            IActor* driver = vehicle->GetDriver();
            return driver && driver->IsPlayer() ? driver : nullptr;
        }
        if (IItem* item = framework->GetIItemSystem()->GetItem(id)) id = item->GetOwnerId();
        else if (CProjectile* projectile = g_pGame->GetWeaponSystem()->GetProjectile(id)) id = projectile->GetOwnerId();
        else return nullptr;
    }
    return nullptr;
}

bool Species(IEntity* entity, int& species)
{
    SmartScriptTable properties;
    IScriptTable* script = entity ? entity->GetScriptTable() : nullptr;
    return script && script->GetValue("Properties", properties) && properties->GetValue("species", species);
}

IActor* ReferencePlayer()
{
    IActor* fallback = nullptr;
    IActorIteratorPtr actors = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
    while (IActor* actor = actors->Next())
        if (actor->IsPlayer())
        {
            if (actor->GetEntity()->GetAI()) return actor;
            fallback = actor;
        }
    return fallback;
}

int ScriptDamageScale(IFunctionHandler* handler)
{
    ScriptHandle shooter, target;
    if (!handler->GetParams(shooter, target)) return handler->EndFunction(1.0f);
    return handler->EndFunction(CoopCombat::DamageScale(EntityId(shooter.n), EntityId(target.n)));
}

int ScriptIsPlayerSource(IFunctionHandler* handler)
{
    ScriptHandle source;
    return handler->EndFunction(handler->GetParam(1, source) && SourcePlayer(EntityId(source.n)) != nullptr);
}

int ScriptReferencePlayer(IFunctionHandler* handler)
{
    IActor* player = ReferencePlayer();
    if (!player) return handler->EndFunction();
    return handler->EndFunction(ScriptHandle(player->GetEntityId()));
}

// AI.ProcessBalancedDamage, which the campaign rules apply to every AI hit:
// the rate-of-death balancing set by the difficulty. The AI system takes the
// multiplayer path otherwise, like at registration.
int ScriptBalancedDamage(IFunctionHandler* handler)
{
    ScriptHandle shooter, target;
    float damage = 0;
    const char* type = "";
    if (!handler->GetParam(1, shooter) || !handler->GetParam(2, target) || !handler->GetParam(3, damage))
        return handler->EndFunction(damage);
    handler->GetParam(4, type);
    IEntity* shooterEntity = gEnv->pEntitySystem->GetEntity(EntityId(shooter.n));
    IEntity* targetEntity = gEnv->pEntitySystem->GetEntity(EntityId(target.n));
    if (!gEnv->pAISystem || !shooterEntity || !targetEntity) return handler->EndFunction(damage);
    const bool multiplayer = gEnv->bMultiplayer;
    gEnv->bMultiplayer = false;
    const float balanced = gEnv->pAISystem->ProcessBalancedDamage(shooterEntity, targetEntity, damage, type ? type : "");
    gEnv->bMultiplayer = multiplayer;
    CryLogAlways("[CrysisCoop] COOP AI damage shooter=%s target=%s type=%s raw=%.1f balanced=%.1f",
        shooterEntity->GetName(), targetEntity->GetName(), type ? type : "", damage, balanced);
    return handler->EndFunction(balanced);
}

bool IgnoreExplosion(const ExplosionInfo& explosion, IEntity* target)
{
    // A destroyed barrel can lose its instigator. Its blast must still be
    // harmless to allies; story Kill/Death events keep their original path.
    return (!explosion.shooterId && CoopCombat::IsFriendlyNpc(target)) ||
        CoopCombat::DamageScale(explosion.shooterId, target->GetId()) == 0;
}

// InstantAction inherits the original explosion and collision paths, which
// call entity.Server.OnHit directly instead of ProcessServerHit. Keep their
// native damage calculations, adding the same team ratio as TeamInstantAction.
const char DamageScript[] = R"lua(
local rules = g_gameRules;
if rules and rules.CoopDamageScale and not rules.coopDamageInstalled then
    local explosionDamage = rules.CalcExplosionDamage;
    rules.CalcExplosionDamage = function(self, entity, explosion, obstruction)
        local ratio = self:CoopDamageScale(explosion.shooterId or NULL_ENTITY, entity.id);
        if ratio <= 0 then return 0; end;
        return ratio * explosionDamage(self, entity, explosion, obstruction);
    end;
    local collisionDamage = rules.GetCollisionDamageMult;
    rules.GetCollisionDamageMult = function(self, entity, collider, hit)
        local ratio = self:CoopDamageScale(collider and collider.id or NULL_ENTITY, entity.id);
        if ratio <= 0 then return 0; end;
        return ratio * collisionDamage(self, entity, collider, hit);
    end;
    -- SinglePlayer:GetDamageAbsorption: campaign armor uses g_suitArmorHealthValue
    -- and absorbs at least 30% of every hit even at zero energy (for players and
    -- nanosuit AI alike), instead of InstantAction's 1.5x drain with a 0% floor.
    rules.GetDamageAbsorption = SinglePlayer.GetDamageAbsorption;
    -- SinglePlayer:ProcessActorDamage for players: AI hits go through the
    -- difficulty's damage balancing and armor absorbs as in the campaign. The
    -- campaign player has g_playerHealthValue health; a multiplayer player has
    -- 100 and the network carries no more, so each hit keeps its share.
    local actorDamage = rules.ProcessActorDamage;
    rules.ProcessActorDamage = function(self, hit)
        local target = hit.target;
        if not (target and target.actor and target.actor:IsPlayer()) then
            -- SinglePlayer:ProcessActorDamage: the story's squadmates (Prophet,
            -- Psycho, Strickland...) are invulnerable; InstantAction drops that.
            if target and target.actor and target.Properties and target.Properties.bInvulnerable == 1 then
                return target.actor:GetHealth() <= 0;
            end;
            return actorDamage(self, hit);
        end;
        -- An invulnerable suit (spawn protection) takes no damage, as in SinglePlayer:OnHit.
        if self.game:IsInvulnerable(target.id) then return target.actor:GetHealth() <= 0; end;
        -- A downed player (CoopRevive.cpp) takes no more damage; they bleed out instead.
        if self.CoopReviveAbsorbs and self:CoopReviveAbsorbs(target.id) then return false; end;
        local shooter = hit.shooter;
        local damage = (g_dmgMult or 1) * hit.damage;
        if shooter and shooter.actor and not shooter.actor:IsPlayer() then
            damage = self:CoopBalancedDamage(shooter.id, target.id, damage, hit.type or "");
        end;
        -- Relay melee hits that did not come through AlienMeleePush or Trooper_x:MeleeDamage
        -- (e.g. Shark, BasicAlien, or weapon melee whose client raycast missed).
        if (hit.type == "melee" or hit.type == "trooper_melee") and damage > 0 and
            not (CoopAliens and CoopAliens.inMeleeRelay == target.id) and self.CoopAlienEvent then
            local ch = self.game and self.game:GetChannelId(target.id) or 0;
            self:CoopAlienEvent({
                entity = hit.shooterId or target.id,
                shooter = target.id,
                kind = "meleehit",
                value = damage,
                channel = ch,
            });
        end;
        damage = damage * (1 - SinglePlayer.GetDamageAbsorption(self, target, hit));
        local full = math.max(1, tonumber(System.GetCVar("g_playerHealthValue")) or 100);
        local health = math.floor(target.actor:GetHealth() - damage * target.actor:GetMaxHealth() / full);
        -- A lethal hit puts the player down while a teammate is still standing.
        if health <= 0 and self.CoopDownPlayer and
            self:CoopDownPlayer(target.id, hit.shooterId or NULL_ENTITY, hit.weaponId or NULL_ENTITY, hit.typeId or 0) then
            return false;
        end;
        target.actor:SetHealth(health);
        return health <= 0;
    end;
    -- SinglePlayer:OnCollision checks IsMultiplayer() and compares entity.id to
    -- g_localActorId (nil on a headless server). Without campaign semantics,
    -- bigObject hits (such as Core's charging Aliens, Living.mass = 800, or
    -- falling trees) gave every player the 3x NPC damage multiplier and skipped
    -- SP collision protections. Run OnCollision with campaign rules and the
    -- struck player as g_localActorId, restoring both during ProcessDeath.
    local onCollision = rules.OnCollision;
    if onCollision then
        rules.OnCollision = function(self, entity, hit)
            local savedMp = rawget(self, "IsMultiplayer");
            local savedLocal = g_localActorId;
            local savedDeath = rawget(self, "ProcessDeath");
            local isPlayer = entity and entity.actor and entity.actor:IsPlayer();
            local activeLocal = (isPlayer and entity.id) or self:CoopReferencePlayer() or savedLocal;
            local fakeMp = function() return false; end;
            rawset(self, "IsMultiplayer", fakeMp);
            g_localActorId = activeLocal;
            local deathFn = self.ProcessDeath;
            if deathFn then
                rawset(self, "ProcessDeath", function(...)
                    rawset(self, "IsMultiplayer", savedMp);
                    g_localActorId = savedLocal;
                    local r = { pcall(deathFn, ...) };
                    rawset(self, "IsMultiplayer", fakeMp);
                    g_localActorId = activeLocal;
                    if not r[1] then System.LogAlways("[CrysisCoop] COLLISION death error "..tostring(r[2])); return; end;
                    return unpack(r, 2);
                end);
            end;
            local ok, err = pcall(onCollision, self, entity, hit);
            rawset(self, "ProcessDeath", savedDeath);
            rawset(self, "IsMultiplayer", savedMp);
            g_localActorId = savedLocal;
            if not ok then System.LogAlways("[CrysisCoop] COLLISION script error "..tostring(err)); end;
        end;
    end;
    -- SinglePlayer:ClientViewShake gates on g_localActor (nil on a headless server),
    -- silently dropping server-side shakes (alien melee, auto-destruct, crashes,
    -- shark bites). Relay non-explosion server shakes to living players in radius.
    local clientShake = rules.ClientViewShake;
    if clientShake then
        rules.ClientViewShake = function(self, pos, radius, amount, duration, frequency, source)
            if g_localActor then return clientShake(self, pos, radius, amount, duration, frequency, source); end;
            if source == "explosion" or (CoopAliens and CoopAliens.suppressShake) then return; end;
            if not (pos and radius and radius > 0 and amount and amount > 0) then return; end;
            local players = self.game and self.game:GetPlayers();
            if not players then return; end;
            local r2 = radius * radius;
            local px, py, pz = pos.x or 0, pos.y or 0, pos.z or 0;
            for _, p in pairs(players) do
                if p and p.actor and p.actor:GetHealth() > 0 then
                    local pp = p:GetWorldPos();
                    if pp then
                        local dx, dy, dz = pp.x - px, pp.y - py, pp.z - pz;
                        if dx * dx + dy * dy + dz * dz < r2 then
                            local ch = self.game:GetChannelId(p.id) or 0;
                            if ch > 0 then
                                self:CoopAlienEvent({
                                    entity = self.id,
                                    kind = "shake",
                                    pos = { x = px, y = py, z = pz },
                                    dir = { x = radius, y = amount, z = duration or 0.25 },
                                    value = frequency or 0.05,
                                    channel = ch,
                                });
                            end;
                        end;
                    end;
                end;
            end;
        end;
    end;
    -- The campaign applies no hit-zone table to a player hit by AI.
    local calcDamage = rules.CalcDamage;
    rules.CalcDamage = function(self, material, damage, tbl, assist)
        if tbl and tbl == self.DamageAIToPlayer then return damage or 0; end;
        return calcDamage(self, material, damage, tbl, assist);
    end;
    -- InstantAction only runs the network kill. Campaign NPCs also need their
    -- scripted death: AI group/spawner accounting and the delayed Dead output
    -- feeding mission graphs. Every lethal hit path calls ProcessDeath.
    local processDeath = rules.ProcessDeath;
    rules.ProcessDeath = function(self, hit)
        local target = hit.target;
        if target and target.actor and not target.actor:IsPlayer() and target.Kill then
            target:Kill(true, hit.shooterId, hit.weaponId);
        end;
        return processDeath(self, hit);
    end;
    -- A downed player who bleeds out dies to whoever put them down (InstantAction:KillPlayer
    -- would make it a suicide): the death camera, the kill feed and death_time for the respawn.
    rules.CoopKillDowned = function(self, targetId, shooterId, weaponId, typeId)
        local player = System.GetEntity(targetId);
        if not (player and player.actor) then return; end;
        local hit = self.killHit;
        hit.pos = player:GetWorldPos(hit.pos);
        hit.dir = g_Vectors.v000;
        hit.radius = 0;
        hit.partId = -1;
        hit.target = player;
        hit.targetId = player.id;
        hit.shooter = System.GetEntity(shooterId) or player;
        hit.shooterId = hit.shooter.id;
        hit.weapon = System.GetEntity(weaponId) or hit.shooter;
        hit.weaponId = hit.weapon.id;
        hit.materialId = 0;
        hit.damage = 0;
        hit.typeId = (typeId ~= 0 and typeId) or self.game:GetHitTypeId("normal");
        hit.type = self.game:GetHitType(hit.typeId) or "normal";
        self:ProcessDeath(hit);
    end;
    rules.coopDamageInstalled = true;
end;
)lua";

// Scripts/Entities/actor: a freezing beam's frost (Player:OnFrost) builds up only in
// single player, which also frosts the screen as it builds (BasicActor.Client:OnUpdate).
// Multiplayer froze a player only through a beam strong enough to freeze at once (the
// Hunter's); a weaker one (the Warrior's freeze turret) never froze anyone.
const char FrostScript[] = R"lua(
-- Marked on the tables: a reloaded actor script needs it again.
if Player and BasicActor and BasicActor.Client and not (Player.coopFrost and BasicActor.Client.coopFrost) then
Player.coopFrost = true;
BasicActor.Client.coopFrost = true;
local function AsCampaign(fn)
  return function(self, ...)
    local rules = g_gameRules;
    if not rules then return fn(self, ...); end;
    local saved = rawget(rules, "IsMultiplayer");
    rawset(rules, "IsMultiplayer", function() return false; end);
    local result = { pcall(fn, self, ...) };
    rawset(rules, "IsMultiplayer", saved);
    if not result[1] then System.LogAlways("[CrysisCoop] FROST script error "..tostring(result[2])); return; end;
    return unpack(result, 2);
  end;
end;
-- The server adds the frost; Patch 1.2 leaves Player:OnPreFreeze commented out.
if CryAction.IsServer() and Player.OnFrost then Player.OnFrost = AsCampaign(Player.OnFrost); end;
-- Track local client melee hits handled by BasicActor.Client.OnHit (e.g. CMelee)
-- so server-relayed melee feedback does not double-trigger.
if not CryAction.IsServer() and BasicActor.Client.OnHit then
  local origClientOnHit = BasicActor.Client.OnHit;
  BasicActor.Client.OnHit = function(self, hit, ...)
    if self == g_localActor and hit and (hit.type == "melee" or hit.type == "trooper_melee") then
      self._coopMeleeAt = _time;
    end;
    return origClientOnHit(self, hit, ...);
  end;
end;
-- BasicActor.Client:OnUpdate as in single player. Player:OnFrost plays the frost
-- stages' sound for its local player, which the server's frost never is: its own
-- client plays them as the frost arrives.
local frostStages = { 0.2, 0.4, 0.6, 0.8 };
BasicActor.Client.OnUpdate = function(self, frameTime)
  local frozenAmount = self.actor:GetFrozenAmount();
  local isFrozen = self.actorStats.isFrozen;
  local isClient = self.actor:IsLocalClient();
  local previous = self.prevFrozenAmount or 0;
  if (isFrozen or frozenAmount > 0.05) then
    if (isFrozen) then
      if (not self._frost_params) then self._frost_params = {}; end;
      self._frost_params.speedMultiplier = 1 - frozenAmount;
      self.actor:SetParams(self._frost_params);
    end;
    if (isClient) then
      System.SetScreenFx("ScreenFrost_CenterAmount", 1);
      System.SetScreenFx("ScreenFrost_Amount", math.min(1, 1.5 * frozenAmount));
    end;
  elseif (isClient and previous > 0.1 and frozenAmount <= 0.1) then
    System.SetScreenFx("ScreenFrost_CenterAmount", 0);
    System.SetScreenFx("ScreenFrost_Amount", 0);
  end;
  if (isClient and not isFrozen and frozenAmount < 1 and frozenAmount > previous and self.actor:IsPlayer()) then
    local now = System.GetCurrTime();
    if (now - (self.lastFrostSound or 0) > 0.1) then
      for i, stage in ipairs(frostStages) do
        if (previous < stage and frozenAmount >= stage) then
          self:PlaySoundEvent("sounds/interface:hud:freeze_burst", g_Vectors.v000, g_Vectors.v010, 0, SOUND_SEMANTIC_HUD);
          self.lastFrostSound = now;
          break;
        end;
      end;
    end;
  end;
  self.prevFrozenAmount = frozenAmount;
end;
end;
)lua";
}

void CoopCombat::InstallFrostScript()
{
    IScriptSystem* scripts = gEnv->pScriptSystem;
    if (!scripts) return;
    // The actor scripts load with the first actor.
    SmartScriptTable player, actor, client;
    if (!scripts->GetGlobalValue("Player", player) || !scripts->GetGlobalValue("BasicActor", actor) ||
        !actor->GetValue("Client", client)) return;
    bool playerDone = false, clientDone = false;
    if (player->GetValue("coopFrost", playerDone) && playerDone && client->GetValue("coopFrost", clientDone) && clientDone) return;
    scripts->ExecuteBuffer(FrostScript, sizeof(FrostScript) - 1, "CoopFrost");
    CryLogAlways("[CrysisCoop] FROST campaign freezing installed server=%d", gEnv->bServer ? 1 : 0);
}

bool CoopCombat::Active()
{
    CGameRules* rules = g_pGame ? g_pGame->GetGameRules() : nullptr;
    return rules && static_cast<CCoopRules*>(rules)->IsCoop();
}

namespace
{
struct RemoteShot
{
    Vec3 hit;
    int predictionHandle;
};
struct RemoteShots
{
    std::deque<RemoteShot> pending;
    float next = 0;
    EntityId owner = 0;
    float heldSince = -1;
    bool stopPending = false;
};
std::map<EntityId, RemoteShots> s_remoteShots;

void FlushRemoteStop(RemoteShots& shots, CWeapon* weapon)
{
    if (!shots.stopPending || !shots.pending.empty()) return;
    shots.stopPending = false;
    weapon->NetStopFire();
}

bool ShotLog()
{
    static const bool enabled = gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_shotlog") != nullptr;
    return enabled;
}

// The server's weapon fires nothing while it reloads, melees, throws or
// draws, and its AI has no animation to wait for when it raises the weapon.
// The client's NPC plays both a little later, so its shots wait for them.
enum class ShotHold { None, Animation, Aim };
ShotHold HoldShots(EntityId ownerId)
{
    IActor* owner = g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(ownerId);
    if (!owner || !IsCoopGrunt(owner->GetEntity())) return ShotHold::None;
    CCoopGrunt* grunt = static_cast<CCoopGrunt*>(owner);
    if (grunt->WeaponAnimationBusy()) return ShotHold::Animation;
    return grunt->AimReady() ? ShotHold::None : ShotHold::Aim;
}
// A weapon that stays down this long has lowered again; its shots are dropped
// rather than fired from a barrel pointing at the ground.
const float AimHoldLimit = 0.6f;

float ShotInterval(CWeapon* weapon)
{
    IFireMode* mode = weapon->GetFireMode(weapon->GetCurrentFireMode());
    const float rate = mode ? mode->GetFireRate() : 0;
    return rate > 0 ? 60.0f / rate : 0;
}
}

bool CoopCombat::QueueRemoteShot(CWeapon* weapon, const Vec3& hit, int predictionHandle)
{
    if (gEnv->bServer || !Active()) return false;
    // The local player's own shots are simulated here; NPCs' and other
    // players' shots are replayed from the server's messages.
    IActor* owner = weapon->GetOwnerActor();
    if (!owner || owner->IsClient()) return false;
    const float interval = ShotInterval(weapon);
    const float now = gEnv->pTimer->GetCurrTime();
    RemoteShots& shots = s_remoteShots[weapon->GetEntityId()];
    shots.owner = owner->GetEntityId();
    const ShotHold hold = HoldShots(shots.owner);
    if (ShotLog())
        CryLogAlways("[CrysisCoop] SHOT received t=%.3f frame=%d weapon=%s owner=%s interval=%.3f queued=%d",
            now, gEnv->pRenderer ? gEnv->pRenderer->GetFrameID(false) : 0, weapon->GetEntity()->GetClass()->GetName(),
            owner->GetEntity()->GetName(), interval, int(shots.pending.size()));
    if (hold != ShotHold::None)
    {
        // Held until the clip leaves its state or the weapon is up; the newest burst is kept.
        if (shots.pending.empty()) shots.heldSince = now;
        if (shots.pending.size() >= 8) shots.pending.pop_front();
        shots.pending.push_back({hit, predictionHandle});
        return true;
    }
    // Behind by more than a burst means a stall; catch up rather than lag on.
    if (interval <= 0 || shots.pending.size() >= 8) return false;
    if (shots.pending.empty() && now >= shots.next)
    {
        shots.next = now + interval;
        return false;
    }
    shots.pending.push_back({hit, predictionHandle});
    return true;
}

void CoopCombat::UpdateRemoteShots()
{
    if (s_remoteShots.empty()) return;
    const float now = gEnv->pTimer->GetCurrTime();
    IItemSystem* items = g_pGame->GetIGameFramework()->GetIItemSystem();
    for (auto it = s_remoteShots.begin(); it != s_remoteShots.end();)
    {
        RemoteShots& shots = it->second;
        IItem* item = items->GetItem(it->first);
        CWeapon* weapon = item ? static_cast<CWeapon*>(item->GetIWeapon()) : nullptr;
        if (!weapon || (shots.pending.empty() && !shots.stopPending && now >= shots.next + 1.0f))
        {
            it = s_remoteShots.erase(it);
            continue;
        }
        const float interval = ShotInterval(weapon);
        const ShotHold hold = shots.pending.empty() ? ShotHold::None : HoldShots(shots.owner);
        if (hold != ShotHold::None)
        {
            if (shots.heldSince < 0) shots.heldSince = now;
            if (hold == ShotHold::Aim && now - shots.heldSince > AimHoldLimit)
            {
                shots.pending.clear();
                shots.heldSince = -1;
                FlushRemoteStop(shots, weapon);
            }
            ++it;
            continue;
        }
        shots.heldSince = -1;
        while (!shots.pending.empty() && now >= shots.next)
        {
            const RemoteShot shot = shots.pending.front();
            shots.pending.pop_front();
            shots.next = max(shots.next, now - interval) + interval;
            if (ShotLog())
                CryLogAlways("[CrysisCoop] SHOT released t=%.3f frame=%d weapon=%s left=%d", now,
                    gEnv->pRenderer ? gEnv->pRenderer->GetFrameID(false) : 0, weapon->GetEntity()->GetClass()->GetName(),
                    int(shots.pending.size()));
            weapon->NetShoot(shot.hit, shot.predictionHandle);
        }
        FlushRemoteStop(shots, weapon);
        ++it;
    }
}

bool CoopCombat::DeferRemoteStop(CWeapon* weapon)
{
    if (gEnv->bServer || !Active()) return false;
    auto found = s_remoteShots.find(weapon->GetEntityId());
    if (found == s_remoteShots.end() || found->second.pending.empty()) return false;
    found->second.stopPending = true;
    return true;
}

bool CoopCombat::CancelRemoteStop(CWeapon* weapon)
{
    auto found = s_remoteShots.find(weapon->GetEntityId());
    if (found == s_remoteShots.end() || !found->second.stopPending) return false;
    found->second.stopPending = false;
    return true;
}

void CoopCombat::DropRemoteShots(EntityId ownerId)
{
    for (auto& entry : s_remoteShots)
    {
        RemoteShots& shots = entry.second;
        if (shots.owner != ownerId || shots.pending.empty()) continue;
        shots.pending.clear();
        shots.next = 0;
        shots.heldSince = -1;
    }
}

namespace
{
struct PendingItemPickup
{
    Matrix34 origin;
    float deadline = -1.0f;
    bool hidden = false;
};

std::map<EntityId, PendingItemPickup> s_itemPickups;
// Dropped items that keep out of player collisions until no player stands in them.
std::set<EntityId> s_playerCollisionPending;

// Physical bounds: the headless server's render bounds do not follow the bodies.
bool PhysicalBounds(IEntity* entity, AABB& bounds)
{
    IPhysicalEntity* pe = entity ? entity->GetPhysics() : nullptr;
    pe_status_pos status;
    if (!pe || !pe->GetStatus(&status)) return false;
    bounds = AABB(status.pos + status.BBox[0], status.pos + status.BBox[1]);
    return true;
}

bool OverlapsPlayer(IEntity* entity)
{
    AABB bounds;
    if (!PhysicalBounds(entity, bounds)) return false;
    bounds.Expand(Vec3(0.1f));
    IActorIteratorPtr actors = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
    while (IActor* actor = actors->Next())
    {
        AABB player;
        if (actor->IsPlayer() && PhysicalBounds(actor->GetEntity(), player) && player.IsIntersectBox(bounds)) return true;
    }
    return false;
}

void SetPlayerCollisionFlags(IEntity* entity, bool collide)
{
    IPhysicalEntity* pe = entity->GetPhysics();
    if (!pe) return;
    pe_params_part pp;
    if (collide)
    {
        pp.flagsCond = geom_colltype0;
        pp.flagsOR = geom_colltype_player;
    }
    else
    {
        pp.flagsAND = ~geom_colltype_player;
    }
    pe->SetParams(&pp);
}

void DisableItemPhysics(IEntity* entity)
{
    if (!entity) return;
    entity->EnablePhysics(false);
    if (IPhysicalEntity* pe = entity->GetPhysics())
    {
        pe_params_flags pf;
        pf.flagsOR = pef_disabled;
        pe->SetParams(&pf);
    }
}

void RestoreItemPhysics(IEntity* entity, const Matrix34& origin, bool unhide)
{
    if (!entity) return;
    IItem* item = g_pGame->GetIGameFramework()->GetIItemSystem()->GetItem(entity->GetId());
    if (item && item->GetOwnerId()) return;
    entity->SetWorldTM(origin, ENTITY_XFORM_USER);
    if (unhide) entity->Hide(false);
    entity->EnablePhysics(true);
    if (IPhysicalEntity* pe = entity->GetPhysics())
    {
        pe_params_flags pf;
        pf.flagsAND = ~pef_disabled;
        pe->SetParams(&pf);
    }
    entity->SetWorldTM(origin, ENTITY_XFORM_USER);
    // The player who reached for it usually stands on it.
    CoopCombat::SetDroppedItemPlayerCollision(entity, true);
}
}

void CoopCombat::BeginItemPickup(IEntity* entity)
{
    if (!Active() || gEnv->bServer || !entity) return;
    s_itemPickups[entity->GetId()] = {entity->GetWorldTM(), -1.0f, false};
    DisableItemPhysics(entity);
}

void CoopCombat::FinishItemPickup(IEntity* entity)
{
    if (!Active() || gEnv->bServer || !entity) return;
    const EntityId id = entity->GetId();
    auto it = s_itemPickups.find(id);
    if (it == s_itemPickups.end()) it = s_itemPickups.emplace(id, PendingItemPickup{entity->GetWorldTM(), -1.0f, false}).first;
    it->second.deadline = gEnv->pTimer->GetCurrTime() + 1.0f;
    DisableItemPhysics(entity);
    if (!entity->IsHidden())
    {
        entity->Hide(true);
        it->second.hidden = true;
    }
}

void CoopCombat::CancelItemPickup(EntityId id)
{
    auto it = s_itemPickups.find(id);
    if (it == s_itemPickups.end()) return;
    const PendingItemPickup pending = it->second;
    s_itemPickups.erase(it);
    RestoreItemPhysics(gEnv->pEntitySystem->GetEntity(id), pending.origin, pending.hidden);
}

void CoopCombat::ClearItemPickup(EntityId id)
{
    s_itemPickups.erase(id);
}

bool CoopCombat::IsPickingUpItem(EntityId id)
{
    return Active() && !gEnv->bServer && s_itemPickups.find(id) != s_itemPickups.end();
}

void CoopCombat::KeepItemPickupDisabled(IEntity* entity, bool updateOrigin)
{
    if (!Active() || gEnv->bServer || !entity) return;
    auto it = s_itemPickups.find(entity->GetId());
    if (it == s_itemPickups.end()) return;
    if (updateOrigin) it->second.origin = entity->GetWorldTM();
    DisableItemPhysics(entity);
}

void CoopCombat::UpdateItemPickups()
{
    for (auto it = s_playerCollisionPending.begin(); it != s_playerCollisionPending.end();)
    {
        IEntity* entity = gEnv->pEntitySystem->GetEntity(*it);
        IItem* item = entity ? g_pGame->GetIGameFramework()->GetIItemSystem()->GetItem(*it) : nullptr;
        if (!entity || (item && item->GetOwnerId()))
            it = s_playerCollisionPending.erase(it);
        else if (!OverlapsPlayer(entity))
        {
            SetPlayerCollisionFlags(entity, true);
            it = s_playerCollisionPending.erase(it);
        }
        else
            ++it;
    }
    if (s_itemPickups.empty()) return;
    const float now = gEnv->pTimer->GetCurrTime();
    for (auto it = s_itemPickups.begin(); it != s_itemPickups.end();)
    {
        IEntity* entity = gEnv->pEntitySystem->GetEntity(it->first);
        if (!entity)
        {
            it = s_itemPickups.erase(it);
            continue;
        }
        if (it->second.deadline >= 0 && now >= it->second.deadline)
        {
            const PendingItemPickup pending = it->second;
            it = s_itemPickups.erase(it);
            RestoreItemPhysics(entity, pending.origin, pending.hidden);
            continue;
        }
        ++it;
    }
}

void CoopCombat::SetDroppedItemPlayerCollision(IEntity* entity, bool collide)
{
    if (!Active() || !entity) return;
    const bool blocked = collide && OverlapsPlayer(entity);
    SetPlayerCollisionFlags(entity, collide && !blocked);
    if (blocked) s_playerCollisionPending.insert(entity->GetId());
    else s_playerCollisionPending.erase(entity->GetId());
}

bool CoopCombat::DropExchangeItem(CActor* player, IItem* item)
{
    IInventory* inventory = player ? player->GetInventory() : nullptr;
    if (!inventory || !item) return false;
    const EntityId id = item->GetEntityId();
    const bool current = inventory->GetCurrentItem() == id;
    // ClDrop must not select again: by then the offhand has holstered the hand.
    if (!player->DropItem(id, 8.0f, false)) return false;
    if (!current) return true;
    IItemSystem* items = g_pGame->GetIGameFramework()->GetIItemSystem();
    IItem* last = items->GetItem(inventory->GetLastItem());
    CItem* binoculars = player->GetItemByClass(CItem::sBinocularsClass);
    if (last && last != item && last->CanSelect() && (!binoculars || binoculars->GetEntityId() != last->GetEntityId()))
        player->SelectLastItem(false);
    else
        player->SelectNextItem(1, false);
    if (inventory->GetCurrentItem() == id) items->SetActorItem(player, (EntityId)0, false);
    return true;
}

bool CoopCombat::HasUnanimatedCollider(IEntity* entity)
{
    return entity && !strcmp(entity->GetClass()->GetName(), "Hunter");
}

void CoopCombat::RocketCollision(CProjectile& rocket, const SGameObjectEvent& event)
{
    if (gEnv->bServer || event.event != eGFE_OnCollision || !event.ptr || !Active()) return;
    const EventPhysCollision* collision = static_cast<const EventPhysCollision*>(event.ptr);
    IEntity* target = collision->iForeignData[1] == PHYS_FOREIGN_ID_ENTITY ? static_cast<IEntity*>(collision->pForeignData[1]) : nullptr;
    IActor* local = g_pGame->GetIGameFramework()->GetClientActor();
    if (!local || rocket.GetOwnerId() != local->GetEntityId() || !HasUnanimatedCollider(target)) return;
    // The particle touches the model over several frames; report the first contact.
    static EntityId reported[8] = {};
    static int next = 0;
    const EntityId id = rocket.GetEntityId();
    for (EntityId done : reported) if (done == id) return;
    reported[next++ % 8] = id;
    if (CGameRules* rules = g_pGame->GetGameRules())
        static_cast<CCoopRules*>(rules)->SendRocketImpact(id, target->GetId(), collision->pt, collision->n);
}

bool CoopCombat::IsFriendlyNpc(IEntity* entity, IActor* player)
{
    if (!entity) return false;
    IActor* target = Actor(entity->GetId());
    if (!target || target->IsPlayer()) return false;
    if (!gEnv->bServer)
    {
        bool friendly = false;
        auto* storage = g_pGame->GetSynchedStorage();
        if (storage && storage->GetEntityValue(entity->GetId(), FriendlyNpcKey, friendly)) return friendly;
    }
    if (!player) player = ReferencePlayer();
    // Use the original directional AI test, including scripted hostility.
    if (player && entity->GetAI() && player->GetEntity()->GetAI())
        return !entity->GetAI()->IsHostile(player->GetEntity()->GetAI(), false);
    // Scene actors and actors waiting for registration still have their level
    // properties. Species 0 is the original player's species (Player.lua).
    int targetSpecies = -1, playerSpecies = 0;
    if (player) Species(player->GetEntity(), playerSpecies);
    return Species(entity, targetSpecies) && targetSpecies == playerSpecies;
}

bool CoopCombat::ShowKills()
{
    if (gEnv->bServer)
    {
        static const bool show = gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_showkills") != nullptr;
        return show;
    }
    int show = 0;
    if (auto* storage = g_pGame->GetSynchedStorage()) storage->GetGlobalValue(ShowKillsKey, show);
    return show != 0;
}

namespace
{
// Co-op texts are UTF-8; a player's name is UTF-8 or, from older profiles, Latin-1.
wstring Wide(const char* text)
{
    wstring result;
    if (!text || !*text) return result;
    wchar_t decoded[256];
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, decoded, 256) > 0)
        result = decoded;
    else
        for (const char* c = text; *c; ++c) result += wchar_t(static_cast<unsigned char>(*c));
    return result;
}
}

wstring CoopCombat::KillName(EntityId id)
{
    IActor* actor = id ? Actor(id) : nullptr;
    if (!actor) return wstring();
    IEntity* entity = actor->GetEntity();
    if (actor->IsPlayer()) return Wide(entity->GetName());
    // Level names (beach_Soldier_1) are the designers' labels, not names: an NPC
    // is named by what it is, read from its class and its archetype.
    string archetype = entity->GetArchetype() ? entity->GetArchetype()->GetName() : "";
    archetype.MakeLower();
    const auto has = [&archetype](const char* part) { return archetype.find(part) != string::npos; };
    // The squad and the story's characters go by their call signs and names.
    static const char* const characters[][2] = {
        { "sykes", "Psycho" }, { "barnes", "Prophet" }, { "hawker", "Jester" },
        { "kyong", "Kyong" }, { "strickland", "Strickland" }, { "morrison", "Morrison" },
    };
    if (has("squad_mates."))
        for (const auto& character : characters)
            if (has(character[0])) return Wide(character[1]);
    const char* className = entity->GetClass()->GetName();
    int alien = 0;
    const char* kind = nullptr;
    if (!stricmp(className, "Trooper")) kind = "kill_trooper";
    else if (!stricmp(className, "Scout")) kind = "kill_scout";
    else if (!stricmp(className, "Hunter")) kind = "kill_hunter";
    else if (entity->GetScriptTable() && entity->GetScriptTable()->GetValue("isAlien", alien) && alien) kind = "kill_alien";
    else if (has("animals.")) kind = "kill_animal";
    else if (has("asian_new."))
    {
        if (has("\\suit.")) kind = "kill_nanosuit";
        else if (has("\\sniper.")) kind = "kill_sniper";
        else if (has("driver_heli")) kind = "kill_pilot";
        else if (has("\\driver.")) kind = "kill_driver";
        else if (has("leader\\")) kind = "kill_officer";
        else if (has("\\elite.")) kind = "kill_special_forces";
        else kind = "kill_korean";
    }
    else if (has("scientist") || has("gillespie")) kind = "kill_scientist";
    else if (has("us.pilot.")) kind = "kill_pilot";
    else if (has("us.crew.") || has("us.deckhandler.")) kind = "kill_crew";
    else if (has("us.grunt")) kind = "kill_us_soldier";
    else if (!stricmp(className, "Civilian")) kind = "kill_civilian";
    else if (IsFriendlyNpc(entity)) kind = "kill_ally";
    else kind = "kill_soldier";
    return Wide(CoopText::Get(kind));
}

float CoopCombat::FriendlyFireRatio()
{
    if (gEnv->bServer) return max(0.0f, g_pGameCVars->g_friendlyfireratio);
    float ratio = 0;
    if (auto* storage = g_pGame->GetSynchedStorage()) storage->GetGlobalValue(FriendlyFireKey, ratio);
    return max(0.0f, ratio);
}

// IVehicle::HasFriendlyPassenger: a seated NPC the player's AI is not hostile to.
bool CoopCombat::HasFriendlyCrew(IVehicle* vehicle, IActor* player)
{
    if (!vehicle) return false;
    for (int index = 1; index <= vehicle->GetLastSeatId(); ++index)
        if (IVehicleSeat* seat = vehicle->GetSeatById(index))
            if (IActor* passenger = Actor(seat->GetPassenger()))
                if (passenger != player && IsFriendlyNpc(passenger->GetEntity(), player)) return true;
    return false;
}

float CoopCombat::DamageScale(EntityId shooterId, EntityId targetId)
{
    if (!Active() || !shooterId || shooterId == targetId) return 1;
    IEntity* target = gEnv->pEntitySystem->GetEntity(targetId);
    // Split-screen: Paradise Lost fails when Barnes dies, and a team restart cannot bring
    // him back (his death also shuts the level's exit). He takes no damage.
    if (target && SplitScreen::AutoStartPlayers() > 0 && CoopMode::Ice() && !stricmp(target->GetName(), "Barnes"))
        return 0;
    // Exodus fails when both marine jeeps are wrecked, and a restart cannot bring them or the
    // marines back: the team would have no way on. They take no damage.
    if (target && SplitScreen::AutoStartPlayers() > 0 && CoopMode::Sphere() &&
        (!stricmp(target->GetName(), "Marines_LTV_1") || !stricmp(target->GetName(), "Marines_LTV_2") || !stricmp(target->GetName(), "AB2_Prophet_LTV")))
        return 0;
    // Paradise Lost: Barnes' mounted alien gun was killing the team (3 of 4 players after the scout intro). His fire never hurts a player.
    if (SplitScreen::AutoStartPlayers() > 0 && CoopMode::Ice() && target && Actor(targetId) && Actor(targetId)->IsPlayer())
        if (IEntity* source = gEnv->pEntitySystem->GetEntity(shooterId))
            if (!stricmp(source->GetName(), "Barnes")) return 0;
    IActor* shooter = SourcePlayer(shooterId);
    // Exploding props have no actor owner. Protect friendly NPCs from that
    // collateral too, while retaining hits from enemy AI and scripted events.
    if (!shooter)
        return !Actor(shooterId) && IsFriendlyNpc(target) ? 0.0f : 1.0f;
    if (IsFriendlyNpc(target, shooter)) return 0;
    // CVehicle::OnHit ignores the single player's hits on a vehicle with a
    // friendly passenger (the allies' VTOLs, tanks and LTVs); multiplayer and a
    // server without a client actor skip that test.
    if (HasFriendlyCrew(g_pGame->GetIGameFramework()->GetIVehicleSystem()->GetVehicle(targetId), shooter)) return 0;
    IActor* actor = Actor(targetId);
    // Every connected player belongs to the co-op party, including a player
    // whose spawn/team RMI has not reached this client yet.
    if (actor && actor->IsPlayer() && actor != shooter)
        return FriendlyFireRatio();
    // Split-screen: enemies take a quarter more punishment for each extra player,
    // as if their health were raised (Far Cry 1 / Area 51 split-screen mods).
    const int players = SplitScreen::AutoStartPlayers();
    if (actor && players > 1 && actor->GetHealth() > 0)
        return 1.0f / (1.0f + 0.25f * float(players - 1));
    return 1;
}

bool CoopCombat::IsAutoAimTarget(IEntity* entity, IActor* player)
{
    if (!entity || !player) return false;
    IAIObject* playerAI = player->GetEntity()->GetAI();
    auto hostile = [&](IAIObject* ai)
    {
        if (ai && playerAI) return ai->IsHostile(playerAI, false);
        // A client has no AI: the server's radar sends what IsHostile says.
        int state = 0;
        return CoopRadar::State(entity->GetId(), state) && (state & CCoopRadar::Hostile) != 0;
    };
    if (IActor* actor = Actor(entity->GetId()))
    {
        if (actor->IsPlayer() || actor->GetHealth() <= 0.f) return false;
        int state = 0;
        if (!entity->GetAI() && !CoopRadar::State(entity->GetId(), state))
            return !IsFriendlyNpc(entity, player);
        return hostile(entity->GetAI());
    }
    // SP judges a vehicle by its own AI, which the radar reads from its driver.
    IVehicle* vehicle = g_pGame->GetIGameFramework()->GetIVehicleSystem()->GetVehicle(entity->GetId());
    return vehicle && vehicle->GetStatus().health > 0.f && hostile(entity->GetAI());
}

void CoopCombat::UpdateLockProbe()
{
    // -coop_lockprobe: how many live, visible NPCs this client's lock-on accepts.
    static const bool enabled = gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_lockprobe") != nullptr;
    static float next = 0;
    IActor* player = g_pGame->GetIGameFramework()->GetClientActor();
    const float now = gEnv->pTimer->GetCurrTime();
    if (!enabled || !player || now < next) return;
    next = now + 5;
    int npcs = 0, targets = 0, aliens = 0, alienTargets = 0;
    IActorIteratorPtr actors = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
    while (IActor* actor = actors->Next())
    {
        IEntity* entity = actor->GetEntity();
        if (actor->IsPlayer() || actor->GetHealth() <= 0 || entity->IsHidden()) continue;
        int isAlien = 0;
        const bool alien = entity->GetScriptTable() && entity->GetScriptTable()->GetValue("isAlien", isAlien) && isAlien;
        const bool target = IsAutoAimTarget(entity, player);
        ++npcs; targets += target; aliens += alien; alienTargets += alien && target;
    }
    CryLogAlways("[CrysisCoop] LOCKPROBE npcs=%d targets=%d aliens=%d alienTargets=%d", npcs, targets, aliens, alienTargets);
}

bool CoopCombat::ShouldLowerWeapon(IEntity* entity, IActor* player)
{
    if (!Active() || !entity || !player || !player->IsPlayer() || entity == player->GetEntity()) return false;
    if (IsFriendlyNpc(entity, player)) return true;
    // Player fire keeps the multiplayer controls. Its damage is governed by
    // the server ratio; the campaign's weapon lock is only for NPC allies.
    if (Actor(entity->GetId())) return false;
    SmartScriptTable properties;
    int noFriendlyFire = 0;
    if (entity->GetScriptTable() && entity->GetScriptTable()->GetValue("Properties", properties) &&
        properties->GetValue("bNoFriendlyFire", noFriendlyFire) && noFriendlyFire) return true;
    return HasFriendlyCrew(g_pGame->GetIGameFramework()->GetIVehicleSystem()->GetVehicle(entity->GetId()), player);
}

void CoopCombat::ExplosionSkips(const ExplosionInfo& explosion, std::vector<IPhysicalEntity*>& skips)
{
    if (!Active()) return;
    IActorIteratorPtr actors = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
    while (IActor* actor = actors->Next())
        if (IgnoreExplosion(explosion, actor->GetEntity()))
            if (IPhysicalEntity* physics = actor->GetEntity()->GetPhysics()) skips.push_back(physics);
}

void CoopCombat::FilterExplosion(const ExplosionInfo& explosion, CGameRules::TExplosionAffectedEntities& affected)
{
    if (!Active()) return;
    for (auto it = affected.begin(); it != affected.end(); )
        if (IgnoreExplosion(explosion, it->first)) it = affected.erase(it);
        else ++it;
}

namespace
{
std::map<EntityId, float> s_rapidSoundAt;
}

void CoopCombat::OnServerWeaponSound(IEntity* itemEntity, IEntity* ownerEntity, float aiRadius)
{
    if (!gEnv->bServer || !Active() || !gEnv->pAISystem || !itemEntity || aiRadius <= 0.0f) return;
    IAIObject* aiOwner = ownerEntity ? ownerEntity->GetAI() : nullptr;
    IActor* ownerActor = ownerEntity ? Actor(ownerEntity->GetId()) : nullptr;
    const bool playerSource = ownerEntity && SourcePlayer(ownerEntity->GetId()) != nullptr;
    if (ownerActor)
    {
        if (IVehicle* vehicle = ownerActor->GetLinkedVehicle())
        {
            if (vehicle->GetEntity() && vehicle->GetEntity()->GetAI())
                aiOwner = vehicle->GetEntity()->GetAI();
        }
    }
    const Vec3 pos = itemEntity->GetWorldPos();
    if (playerSource && aiRadius >= 20.0f)
        CCoopAIActivation::WakeAround(pos, aiRadius);
    gEnv->pAISystem->SoundEvent(pos, aiRadius, AISE_WEAPON, aiOwner);
}

bool CoopCombat::AllowRapidSound(EntityId weaponId)
{
    if (!gEnv->pTimer || !weaponId) return false;
    const float now = gEnv->pTimer->GetCurrTime();
    float& last = s_rapidSoundAt[weaponId];
    if (last > 0.0f && now - last < 0.35f) return false;
    last = now;
    return true;
}

void CoopCombat::OnServerShot(EntityId shooterId, const Vec3& pos, const Vec3& dir, float range)
{
    if (!gEnv->bServer || !Active()) return;
    if (SourcePlayer(shooterId))
        CCoopAIActivation::WakeNearRay(pos, dir, range, 25.0f);
}

void CoopCombat::OnServerBulletHit(EntityId shooterId, const Vec3& pos, float soundRadius)
{
    if (!gEnv->bServer || !Active()) return;
    if (SourcePlayer(shooterId))
        CCoopAIActivation::WakeAround(pos, max(soundRadius, 30.0f));
}

void CoopCombat::OnServerExplosion(EntityId shooterId, const Vec3& pos, float radius)
{
    if (!gEnv->bServer || !Active()) return;
    if (!shooterId || SourcePlayer(shooterId))
        CCoopAIActivation::WakeAround(pos, clamp_tpl(radius * 10.0f, 100.0f, 300.0f));
}

void CoopCombat::OnServerHit(EntityId shooterId, EntityId targetId, const Vec3& pos)
{
    if (!gEnv->bServer || !Active() || !SourcePlayer(shooterId)) return;
    IActor* target = Actor(targetId);
    if (target && !target->IsPlayer())
    {
        CCoopAIActivation::WakeActor(targetId);
        CCoopAIActivation::WakeAround(pos, 25.0f);
    }
}

void CoopCombat::OnClientDamageIndicator(EntityId, EntityId)
{
    if (gEnv->bServer || !Active()) return;
    IActor* local = g_pGame->GetIGameFramework()->GetClientActor();
    if (!local || local->GetHealth() <= 0 || CCoopRevive::Downed(local->GetEntityId())) return;
    if (IMaterialEffects* effects = g_pGame->GetIGameFramework()->GetIMaterialEffects())
    {
        const TMFXEffectId id = effects->GetEffectIdByName("player_fx", "player_damage_armormode");
        if (id != InvalidEffectId)
        {
            SMFXRunTimeEffectParams params;
            params.pos = local->GetEntity()->GetWorldPos();
            params.soundSemantic = eSoundSemantic_HUD;
            effects->ExecuteEffect(id, params);
        }
    }
}

namespace
{
// The predicate of CCoopRules::m_coop; the rules do not exist yet when a level starts loading.
bool CampaignItems()
{
    const ICmdLine* command = gEnv->pSystem->GetICmdLine();
    return gEnv->bMultiplayer && (CoopMode::Ai() || command->FindArg(eCLAT_Pre, "coop_sessionprobe")) &&
        !command->FindArg(eCLAT_Pre, "coop_netprobe");
}
}

void CCoopItemConfiguration::Init(IGameFramework* framework)
{
    // Registered after CGame::Init, so this runs after CWeaponSystem::OnLoadingStart.
    framework->GetILevelSystem()->AddListener(this);
}

void CCoopItemConfiguration::Shutdown(IGameFramework* framework)
{
    framework->GetILevelSystem()->RemoveListener(this);
}

void CCoopItemConfiguration::OnLoadingStart(ILevelInfo* level)
{
    s_itemPickups.clear();
    s_playerCollisionPending.clear();
    s_rapidSoundAt.clear();
    // CCoopIntro, registered before this listener, has already resolved the level's mode.
    if (!CampaignItems()) return;
    IItemSystem* items = g_pGame->GetIGameFramework()->GetIItemSystem();
    CryLogAlways("[CrysisCoop] COOP item configuration items='%s' ammo='%s' -> single-player",
        items ? items->GetConfiguration() : "", g_pGame->GetWeaponSystem()->GetConfiguration());
    if (items) items->SetConfiguration("");
    g_pGame->GetWeaponSystem()->SetConfiguration("");
    g_pGame->GetItemSharedParamsList()->Reset();
}

void CCoopItemConfiguration::OnLoadingComplete(ILevel*)
{
    if (!CampaignItems()) return;
    IItemSystem* items = g_pGame->GetIGameFramework()->GetIItemSystem();
    CryLogAlways("[CrysisCoop] COOP item configuration loaded items='%s' ammo='%s'",
        items ? items->GetConfiguration() : "", g_pGame->GetWeaponSystem()->GetConfiguration());
}

void CCoopCombat::UpdateServer(float frameTime, CGameRules& rules)
{
    if (!m_scriptInstalled && rules.GetEntity()->GetScriptTable())
    {
        IScriptTable::SUserFunctionDesc function;
        function.sFunctionName = "CoopDamageScale";
        function.nParamIdOffset = 1;
        function.pFunctor = functor_ret(&ScriptDamageScale);
        IScriptTable* script = rules.GetEntity()->GetScriptTable();
        script->AddFunction(function);
        function.sFunctionName = "CoopBalancedDamage";
        function.pFunctor = functor_ret(&ScriptBalancedDamage);
        script->AddFunction(function);
        function.sFunctionName = "CoopIsPlayerSource";
        function.pFunctor = functor_ret(&ScriptIsPlayerSource);
        script->AddFunction(function);
        function.sFunctionName = "CoopReferencePlayer";
        function.pFunctor = functor_ret(&ScriptReferencePlayer);
        script->AddFunction(function);
        gEnv->pScriptSystem->ExecuteBuffer(DamageScript, sizeof(DamageScript) - 1, "CoopCombat");
        script->GetValue("coopDamageInstalled", m_scriptInstalled);
        if (m_scriptInstalled) static_cast<CCoopRules&>(rules).RefreshCollisionScript();
    }
    auto* storage = g_pGame->GetServerSynchedStorage();
    if (!storage) return;
    storage->SetGlobalValue(FriendlyFireKey, CoopCombat::FriendlyFireRatio());
    storage->SetGlobalValue(ShowKillsKey, CoopCombat::ShowKills() ? 1 : 0);
    // Multiplayer destroys a vehicle its driver left once Respawn.bAbandon's
    // timer runs out, after an alarm (CVehicle::ClAbandonWarning). Every level
    // vehicle has the property; the campaign never abandons one. Vehicles are
    // scanned only when their number changes (level load, a spawned vehicle).
    IVehicleSystem* vehicleSystem = g_pGame->GetIGameFramework()->GetIVehicleSystem();
    const uint32 vehicleCount = vehicleSystem->GetVehicleCount();
    if (vehicleCount != m_abandonVehicles)
    {
        m_abandonVehicles = vehicleCount;
        IVehicleIteratorPtr vehicles = vehicleSystem->CreateVehicleIterator();
        while (IVehicle* vehicle = vehicles->Next())
        {
            SmartScriptTable properties, respawn;
            int abandon = 0;
            IScriptTable* script = vehicle->GetEntity()->GetScriptTable();
            if (script && script->GetValue("Properties", properties) && properties->GetValue("Respawn", respawn) &&
                respawn->GetValue("bAbandon", abandon) && abandon)
                respawn->SetValue("bAbandon", 0);
        }
    }
    m_relationshipTimer -= frameTime;
    if (m_relationshipTimer > 0) return;
    m_relationshipTimer = 0.1f;
    IActor* reference = ReferencePlayer();
    IActorIteratorPtr actors = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
    while (IActor* actor = actors->Next())
        if (!actor->IsPlayer())
            storage->SetEntityValue(actor->GetEntityId(), FriendlyNpcKey, CoopCombat::IsFriendlyNpc(actor->GetEntity(), reference));
}
