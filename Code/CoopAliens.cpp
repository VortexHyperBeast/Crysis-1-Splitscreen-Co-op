#include "StdAfx.h"
#include "CoopAliens.h"
#include "CoopRules.h"
#include "CoopMode.h"
#include "Game.h"
#include "NanoSuit.h"
#include "Player.h"
#include "CompatibilityAlienMovementController.h"
#include <IAgent.h>
#include <IMaterialEffects.h>
#include <IScriptSystem.h>
#include <ICryAnimation.h>
#include <ICmdLine.h>
#include <IPhysics.h>
#include <type_traits>

namespace
{
// Scripts/Entities/AI/Aliens: each alien class keeps its reaction to a hit in
// Client:OnHit (the damage signals its behaviours dodge and hide on), its death
// burst in Kill, and some of its AI in its client timers. On the headless server:
// - a hit runs the class's own Client:OnHit with what only draws or plays for
//   the local player silenced, before the class's Server:OnHit, as the source's
//   client hit precedes its server hit; every client then runs the same handler
//   for its blood, pain and hit sounds, with the AI and the push left to the server;
// - Kill passes the class's death presentation on to the clients;
// - the sounds the AI's scripts play on an alien (a dodge's acceleration) and
//   its particle effects play on every client;
// - the AI timers the classes handle in their client tables run on the server.
const char AlienScript[] = R"lua(
if not CoopAliens then
CoopAliens = { deaths = {} };
local A = CoopAliens;
local function noop() end;

-- The client timers of Trooper_x that drive its AI: dodge and melee jumps,
-- conversations, the self-destruction. Its presentation timers stay on clients.
A.aiTimers = { "TROOPER_JUMP_TIMER", "TROOPER_END_JUMP_DODGE_TIMER", "TROOPER_DEPHYSICALIZE_TIMER",
  "TROOPER_MELEE_SPECIAL_TIMER", "TROOPER_END_MELEE_TIMER", "TROOPER_CONVERSATION_REQUEST_TIMER",
  "TROOPER_CONVERSATION_CHECK_TIMER", "TROOPER_CONVERSATION_ANSWER_TIMER",
  "TROOPER_WARMUP_AUTODESTRUCT_TIMER", "TROOPER_AUTODESTRUCT_TIMER" };

function A.Call(fn, ...)
  local ok, err = pcall(fn, ...);
  if not ok then System.LogAlways("[CrysisCoop] ALIEN script error "..tostring(err)); end;
  return ok, err;
end;

-- Runs fn with some of entity's methods replaced for the call.
function A.With(entity, stubs, fn, ...)
  local saved = {};
  for name, stub in pairs(stubs) do saved[name] = rawget(entity, name); rawset(entity, name, stub); end;
  local ok, err = pcall(fn, ...);
  for name in pairs(stubs) do rawset(entity, name, saved[name]); end;
  if not ok then System.LogAlways("[CrysisCoop] ALIEN script error "..tostring(err)); end;
  return ok, err;
end;

function A.Send(entity, kind, t)
  t.entity = entity.id;
  t.kind = kind;
  -- A failed presentation relay must not interrupt Kill/OnHit before the
  -- source script updates AI groups, spawners and mission Dead outputs.
  local rules = g_gameRules;
  return A.Call(rules and rules.CoopAlienEvent, rules, t);
end;

local function vec(v) return v and { x = v.x, y = v.y, z = v.z } or { x = 0, y = 0, z = 0 }; end;

-- A hit the source passes through its client side: bullets, melee, frost.
local function ClientHit(hit)
  return not hit.explosion and hit.type ~= "collision" and hit.type ~= "fall" and hit.type ~= "event";
end;

local serverStubs = { MakeBloodSplats = noop, SetAttachmentEffect = noop, PlaySoundEvent = noop };

-- Trooper_x:MeleeDamage works out a player's damage from where the player looks
-- only for g_localActor, and pushes and shakes that player. A headless server
-- has no g_localActor: it reads the player the trooper struck as one for the
-- damage, the game rules see no local player, and the push and shake play on
-- the struck player's own client.
function A.PatchMelee(C)
  local meleeDamage = C.MeleeDamage;
  if not meleeDamage then return; end;
  C.MeleeDamage = function(self, impulse, meleeType)
    local target = self.AI and self.AI.meleeTarget;
    if g_localActor or not target or not g_gameRules then return meleeDamage(self, impulse, meleeType); end;
    local player = target.actor and target.actor:IsPlayer();
    local rules = g_gameRules;
    local server, client = rules.Server.OnHit, rules.Client and rules.Client.OnHit;
    local push, turn, strength;
    local asLocal = player and target or { id = 0 };
    local function Push(_, part, pos, dir, amount) push = vec(dir); strength = amount; end;
    local function Turn(_, angular) turn = vec(angular); end;
    local function Unlocal(fn, fixDamage)
      return function(r, h, ...)
        -- Trooper_x:MeleeDamage line 1111 accidentally multiplies the oblique
        -- (0 <= dot <= 0.7) interpolation by melee.damage (80), yielding
        -- 3200-6400 damage and one-shotting full nanosuit energy + health.
        if fixDamage and player and h and h.target == target and h.damage and
            self.melee and self.melee.damage and self.melee.damage > 1 then
          local cap = self.melee.damage * (self.melee.damageMultiplier or 1);
          if h.damage > cap * 1.5 then h.damage = h.damage / self.melee.damage; end;
        end;
        g_localActor = nil;
        local result = { pcall(fn, r, h, ...) };
        g_localActor = asLocal;
        if not result[1] then System.LogAlways("[CrysisCoop] ALIEN script error "..tostring(result[2])); return; end;
        return unpack(result, 2);
      end;
    end;
    rules.Server.OnHit = Unlocal(server, true);
    if client then rules.Client.OnHit = Unlocal(client, false); end;
    g_localActor = asLocal;
    local hit = self.temp_hit;
    if hit then hit.targetId = nil; end;
    local prevMelee = A.inMeleeRelay;
    A.inMeleeRelay = player and target.id or nil;
    A.With(target, { AddImpulse = Push }, A.With, target.actor or {}, { AddAngularImpulse = Turn, CameraShake = noop },
      A.With, self, { PlaySoundEvent = noop }, meleeDamage, self, impulse, meleeType);
    A.inMeleeRelay = prevMelee;
    g_localActor = nil;
    rules.Server.OnHit = server;
    if client then rules.Client.OnHit = client; end;
    if hit and hit.targetId == target.id then
      System.LogAlways("[CrysisCoop] ALIEN melee hit name="..tostring(self:GetName()).." target="..tostring(target:GetName())..
        " damage="..tostring(hit.damage));
      A.Send(self, "melee", { shooter = target.id, dir = push, pos = turn, value = strength or 0, flags = push and 0 or 1 });
    end;
  end;
end;

-- AI_Utils:AlienMeleePush (Core flying Aliens and reloading Grunts) creates a
-- server melee hit and then applies pain sound, camera shake and view jolt
-- directly on the enemy actor. On a headless server none of those reach the
-- struck player's client; capture and replay them on that client.
function A.PatchMeleePush()
  if A.meleePushPatched or not (AI_Utils and AI_Utils.AlienMeleePush) then return; end;
  A.meleePushPatched = true;
  local push = AI_Utils.AlienMeleePush;
  AI_Utils.AlienMeleePush = function(self, entity, enemy, amount)
    if g_localActor or not (entity and enemy and enemy.actor and enemy.actor:IsPlayer()) then
      return push(self, entity, enemy, amount);
    end;
    local shakeAmt, shakeDur, shakeFreq, angImp, angDur;
    local function Shake(_, amt, dur, freq) shakeAmt, shakeDur, shakeFreq = amt, dur, freq; end;
    local function Turn(_, ang, _, dur) angImp = vec(ang); angDur = dur; end;
    local pain = BasicActor and BasicActor.DoPainSounds;
    local didPain = false;
    if BasicActor and pain then
      BasicActor.DoPainSounds = function(actor, ...)
        if actor == enemy then didPain = true; return; end;
        return pain(actor, ...);
      end;
    end;
    local prevMelee = A.inMeleeRelay;
    A.inMeleeRelay = enemy.id;
    local ok = A.With(enemy.actor, { CameraShake = Shake, AddAngularImpulse = Turn }, push, self, entity, enemy, amount);
    A.inMeleeRelay = prevMelee;
    if BasicActor and pain then BasicActor.DoPainSounds = pain; end;
    if ok and (shakeAmt or angImp or didPain) then
      local rules = g_gameRules;
      local skip = rules and ((rules.game and rules.game:IsInvulnerable(enemy.id)) or
        (rules.CoopReviveAbsorbs and rules:CoopReviveAbsorbs(enemy.id)));
      if not skip then
        local ch = rules and rules.game and rules.game:GetChannelId(enemy.id) or 0;
        A.Send(entity, "meleepush", {
          shooter = enemy.id,
          pos = angImp or vec(nil),
          dir = { x = shakeDur or 0.5, y = shakeFreq or 0.1, z = angDur or 2.5 },
          value = shakeAmt or 40,
          flags = didPain and 1 or 0,
          channel = ch,
        });
      end;
    end;
  end;
end;

-- BasicAlien:MeleeCustom (Scout melee and any BasicAlien:MeleeDamage user)
-- applies push, camera shake and view jolt directly on the struck actor on the
-- server; capture and replay them on the struck player's client.
function A.PatchMeleeCustom(C)
  local custom = C.MeleeCustom;
  if not custom then return; end;
  C.MeleeCustom = function(self, entity, pos, dir)
    if g_localActor or not (entity and entity.actor and entity.actor:IsPlayer()) then
      return custom(self, entity, pos, dir);
    end;
    local pushDir, pushAmt, shakeAmt, angImp;
    local function Push(_, part, p, d, amt) pushDir = vec(d); pushAmt = amt; end;
    local function Shake(_, amt) shakeAmt = amt; end;
    local function Turn(_, ang) angImp = vec(ang); end;
    local ok = A.With(entity, { AddImpulse = Push }, A.With, entity.actor,
      { CameraShake = Shake, AddAngularImpulse = Turn }, custom, self, entity, pos, dir);
    if ok and (pushDir or shakeAmt or angImp) then
      local rules = g_gameRules;
      local skip = rules and ((rules.game and rules.game:IsInvulnerable(entity.id)) or
        (rules.CoopReviveAbsorbs and rules:CoopReviveAbsorbs(entity.id)));
      if not skip then
        local ch = rules and rules.game and rules.game:GetChannelId(entity.id) or 0;
        A.Send(self, "meleecustom", {
          shooter = entity.id,
          pos = angImp or vec(nil),
          dir = pushDir or vec(nil),
          value = shakeAmt or 20,
          part = pushAmt and math.floor(pushAmt + 0.5) or 0,
          channel = ch,
        });
      end;
    end;
  end;
end;

-- Trooper behaviours and TrooperFunctions directly reference g_localActor
-- (nil on headless server), breaking dodges, freeze-shatter checks, jump-melee
-- targeting and squad chatter. Bind g_localActor to the relevant player for
-- each call and restore it on exit.
local function RefPlayer(entity, prefer)
  if prefer and prefer.actor and prefer.actor:IsPlayer() then return prefer; end;
  local target = entity and entity.id and AI and AI.GetAttentionTargetEntity and AI.GetAttentionTargetEntity(entity.id);
  if target and target.actor and target.actor:IsPlayer() then return target; end;
  local rules = g_gameRules;
  local id = rules and rules.CoopReferencePlayer and rules:CoopReferencePlayer();
  return id and System.GetEntity(id) or nil;
end;

local function WithPlayer(tbl, key, pick, requirePlayer)
  if not tbl or type(tbl[key]) ~= "function" then return; end;
  local mark = "coopLocal_"..key;
  if rawget(tbl, mark) then return; end;
  rawset(tbl, mark, true);
  local orig = tbl[key];
  tbl[key] = function(...)
    if g_localActor then return orig(...); end;
    local player = pick(...);
    if not player then
      if requirePlayer then return; end;
      return orig(...);
    end;
    if not player.AI then player.AI = {}; end;
    if not player.actorStats then player.actorStats = {}; end;
    g_localActor = player;
    local res = { pcall(orig, ...) };
    g_localActor = nil;
    if not res[1] then System.LogAlways("[CrysisCoop] ALIEN script error "..tostring(res[2])); return; end;
    return unpack(res, 2);
  end;
end;

function A.PatchTrooperBehaviors()
  local pickBeh = function(_, e, s) return RefPlayer(e, s); end;
  local pickEnt = function(e) return RefPlayer(e); end;
  local pickEntArg = function(e, a) return RefPlayer(e, a); end;
  if AIBehaviour then
    WithPlayer(AIBehaviour.TrooperAttackMoar, "OnPlayerLooking", pickBeh, true);
    WithPlayer(AIBehaviour.TrooperAttackSwitchPosition, "OnPlayerLooking", pickBeh, true);
    WithPlayer(AIBehaviour.TrooperAvoidExplosion, "IS_PLAYER_ENGAGED", pickBeh, false);
    WithPlayer(AIBehaviour.TROOPERDEFAULT, "OnPlayerFrozen", pickBeh, true);
    WithPlayer(AIBehaviour.TROOPERDEFAULT, "OnPlayerUnFrozen", pickBeh, true);
    WithPlayer(AIBehaviour.TROOPERDEFAULT, "REQUEST_CONVERSATION", pickBeh, true);
    WithPlayer(AIBehaviour.TrooperHide, "OnPlayerUnFrozen", pickBeh, true);
    WithPlayer(AIBehaviour.TrooperRetreat, "OnPlayerUnFrozen", pickBeh, true);
  end;
  WithPlayer(_G, "Trooper_CheckMelee", pickEntArg, false);
  WithPlayer(_G, "Trooper_ReevaluateShooterTarget", pickEntArg, false);
  WithPlayer(_G, "Trooper_DoubleJumpMelee2", pickEnt, false);
  WithPlayer(_G, "Trooper_DoubleJumpMelee", pickEnt, false);
  WithPlayer(_G, "Trooper_JumpMelee", pickEnt, false);
  WithPlayer(_G, "Trooper_SetConversation", pickEnt, true);
end;

-- SCOUTDEFAULT places a Scout before the player's camera and asks whether it
-- is in the player's view, right after it reads the Scout's attention target.
-- A headless server has no camera: its view is the eyes of the player the
-- alien AI last looked up as a target.
function A.PatchView()
  if A.viewPatched then return; end;
  A.viewPatched = true;
  local getTarget, cameraDir = AI.GetAttentionTargetEntity, System.GetViewCameraDir;
  local viewer;
  AI.GetAttentionTargetEntity = function(...)
    local target = getTarget(...);
    viewer = target;
    return target;
  end;
  System.GetViewCameraDir = function(...)
    local v = viewer;
    if v and v.actor and v.actor:IsPlayer() and v.actor:GetHealth() > 0 then
      local dir = v.actor:GetHeadDir();
      if dir then return { x = dir.x, y = dir.y, z = dir.z }; end;
    end;
    return cameraDir(...);
  end;
end;

-- What a class's Server:OnHit shows of a hit on the alien itself: the plasma its
-- vulnerable spots leak (BasicAlien:ProcessVulnerableSpots) and the plates it loses
-- (Hunter_x:ProcessDetachableSpots). On a headless server they attach and hide
-- where nobody sees; each client replays the calls the server's hit made, on its
-- own pose of the alien (the plate nearest the hit is the one the shooter saw).
-- Returns which of them ran (flags: 1 vulnerable spots, 2 plates) and the result.
A.spots = { "ProcessVulnerableSpots", "ProcessDetachableSpots" };

local function ServerHit(self, onHit, hit)
  local made = {};
  local saved = {};
  for i, name in ipairs(A.spots) do
    local fn = self[name];
    if fn then
      saved[name] = rawget(self, name);
      rawset(self, name, function(s, h, ...) made[i] = true; return fn(s, h, ...); end);
    end;
  end;
  local prevShake = A.suppressShake;
  A.suppressShake = true;
  local ok, result = pcall(onHit, self, hit);
  A.suppressShake = prevShake;
  for name, fn in pairs(saved) do rawset(self, name, fn); end;
  if not ok then
    System.LogAlways("[CrysisCoop] ALIEN script error "..tostring(result));
    result = false;
  end;
  return (made[1] and 1 or 0) + (made[2] and 2 or 0), result;
end;

-- A client: the spots and plates the server's hit reached (Server:OnHit order).
local function ClientSpots(e, flags, hit)
  if (flags == 1 or flags == 3) and e.ProcessVulnerableSpots then A.Call(e.ProcessVulnerableSpots, e, hit); end;
  if flags >= 2 and e.ProcessDetachableSpots then A.Call(e.ProcessDetachableSpots, e, hit); end;
end;

function A.PatchClass(C, name)
  A.PatchMelee(C);
  A.PatchMeleeCustom(C);
  local onHit = C.Server.OnHit;
  local clientHit = C.Client.OnHit;
  C.Server.OnHit = function(self, hit)
    local relay;
    if clientHit and ClientHit(hit) and self.actor and self.actor:GetHealth() > 0 then
      A.With(self, serverStubs, clientHit, self, hit, true);
      relay = { shooter = hit.shooterId or (hit.shooter and hit.shooter.id), weapon = hit.weaponId,
        pos = vec(hit.pos), dir = vec(hit.dir), value = hit.damage or 0, part = hit.partId or -1 };
    end;
    local flags, result = ServerHit(self, onHit, hit);
    if relay then
      relay.text = (hit.type or "").."|"..(hit.material_type or "");
      relay.flags = flags;
      A.Send(self, "hit", relay);
    elseif flags ~= 0 then
      -- An explosion: its part and material are the ones Server:OnHit looked up.
      A.Send(self, "spots", { pos = vec(hit.pos), dir = vec(hit.dir), value = hit.damage or 0,
        part = hit.partId or -1, text = "|"..(hit.material_type or ""), flags = flags });
    end;
    return result;
  end;
  local kill = C.Kill;
  if kill then
    C.Kill = function(self, ragdoll, shooterId, weaponId)
      local explosion = self.lastHit and self.lastHit.explosion;
      A.Send(self, "kill", { pos = vec(self:GetWorldPos()), flags = explosion and 1 or 0 });
      return kill(self, ragdoll, shooterId, weaponId);
    end;
  end;
  local base = name and name:gsub("_x$", "");
  if not C.WarmupAutoDestructionTime and not A.deaths[base or ""] then
    -- Scout_x: its crash and self-destruction effects are world particles its
    -- Kill and polled warmup spawn, which a headless server plays nowhere.
    for _, method in ipairs({ "Kill", "WarmupAutoDestruct", "AutoDestruct" }) do
      local fn = C[method];
      if fn then
        C[method] = function(self, ...)
          local spawn = Particle.SpawnEffect;
          Particle.SpawnEffect = function(effect, pos, dir, scale, ...)
            if type(effect) == "string" and pos then
              A.Send(self, "effect", { text = effect, pos = vec(pos), dir = vec(dir or g_Vectors.v001), value = scale or 1 });
            end;
            return spawn(effect, pos, dir, scale, ...);
          end;
          local result = { pcall(fn, self, ...) };
          Particle.SpawnEffect = spawn;
          if not result[1] then System.LogAlways("[CrysisCoop] ALIEN script error "..tostring(result[2])); return; end;
          return unpack(result, 2);
        end;
      end;
    end;
    return;
  end;
  -- Trooper_x: the charge before the self-destruction and its blast.
  local warmup = C.WarmupAutoDestruct;
  if warmup then
    C.WarmupAutoDestruct = function(self)
      A.Send(self, "charge", { text = "alien_special.Trooper.death_chargeup", value = 1 });
      return warmup(self);
    end;
  end;
  local destruct = C.AutoDestruct;
  if destruct then
    C.AutoDestruct = function(self)
      local pos = self:GetWorldPos() or self.explosionPos;
      if pos then
        pos = vec(pos);
        pos.z = pos.z + 1;
        A.Send(self, "effect", { text = "alien_special.Trooper.death_explosion", pos = pos, dir = vec(nil), value = 1 });
      end;
      return destruct(self);
    end;
  end;
end;

local function IsLoop(flags)
  return flags and SOUND_LOOP and band(flags, SOUND_LOOP) ~= 0;
end;

function A.PatchEntity(e, C)
  rawset(e, "coopAlien", true);
  local play = e.PlaySoundEvent;
  if play then
    rawset(e, "PlaySoundEvent", function(self, name, offset, dir, flags, semantic, ...)
      if name and name ~= "" and not IsLoop(flags) then
        A.Send(self, "sound", { text = name, pos = vec(offset), dir = vec(dir or g_Vectors.v010),
          flags = flags or 0, semantic = semantic or 0 });
      end;
      return play(self, name, offset, dir, flags, semantic, ...);
    end);
  end;
  local select = e.SelectPipe;
  if select then
    rawset(e, "SelectPipe", function(self, priority, pipe, ...)
      if type(pipe) == "string" and (pipe:find("Dodge") or pipe:find("Hide")) then
        System.Log("[CrysisCoop] ALIEN pipe name="..tostring(self:GetName()).." pipe="..pipe);
      end;
      return select(self, priority, pipe, ...);
    end);
  end;
  local ids = {};
  for _, name in ipairs(A.aiTimers) do
    local id = _G[name];
    if id then ids[id] = true; end;
  end;
  local handler = C.Client and C.Client.OnTimer;
  if not next(ids) or not handler then return; end;
  local setTimer, killTimer = e.SetTimer, e.KillTimer;
  local timers = {};
  rawset(e, "SetTimer", function(self, id, ms, ...)
    if not ids[id] then return setTimer(self, id, ms, ...); end;
    if timers[id] then Script.KillTimer(timers[id]); end;
    timers[id] = Script.SetTimer(ms or 0, function()
      timers[id] = nil;
      A.Call(handler, self, id, ms);
    end);
  end);
  rawset(e, "KillTimer", function(self, id, ...)
    if timers[id] then Script.KillTimer(timers[id]); timers[id] = nil; end;
    return killTimer(self, id, ...);
  end);
end;

-- The server: every alien class and entity the level has loaded so far.
function A.Patch()
  A.PatchView();
  A.PatchMeleePush();
  A.PatchTrooperBehaviors();
  local classes = 0;
  for name, C in pairs(_G) do
    if type(C) == "table" and C.isAlien == 1 and type(C.Server) == "table" and type(C.Client) == "table" and
        type(C.Server.OnHit) == "function" and not rawget(C, "coopAliens") then
      rawset(C, "coopAliens", true);
      A.PatchClass(C, name);
      classes = classes + 1;
      System.Log("[CrysisCoop] ALIEN class patched "..name);
    end;
  end;
  local entities = 0;
  for name, C in pairs(_G) do
    if type(C) == "table" and rawget(C, "coopAliens") then
      local list = System.GetEntitiesByClass(name);
      if list then
        for _, e in pairs(list) do
          if not rawget(e, "coopAlien") then A.PatchEntity(e, C); entities = entities + 1; end;
        end;
      end;
    end;
  end;
  return classes + entities;
end;

-- Kill's presentation, after the AI and physics part the server ran.
function A.deaths.Alien(e, explosion, pos)
  if explosion then
    Particle.SpawnEffect("alien_special.AlienBlood.alien_explode", pos, g_Vectors.v001, 1.0);
    return;
  end;
  e.bleeding = 10.0;
  e.nextBleed = 0.0;
  e:CloneMaterial(0);
  e.mtlGlowDir = -2;
  e.mtlBodyGlow = e:GetMaterialFloat(0, 0, "glow");
  e.mtlHeadGlow = e:GetMaterialFloat(0, 1, "glow");
  e:SetTimer(ALIEN_AFTER_DEAD_GLOW_TIMER, 1);
  e:LoadParticleEffect(-1, "alien_special.Alienblood.dead_alien", { SpawnPeriod = 0, Scale = 3, CountScale = 1,
    bCountPerUnit = 0, bSizePerUnit = 0, AttachType = "none", AttachForm = "none", bPrime = 0 });
end;

function A.deaths.Trooper(e)
  e:SetAttachmentEffect(0, "damage_effect_1", "alien_special.Trooper.WoundedPlasma_death", g_Vectors.v000, g_Vectors.v010, 1, 0);
end;

-- Hunter_x:Kill: its glow fades, its weak points go dark, the body shakes the deck as it lands.
function A.deaths.Hunter(e)
  local item = e.inventory and e.inventory:GetCurrentItem();
  if item and item.item then item.item:Quiet(); end;
  e:SetGlow(HUNTER_GLOW_DEAD, 1.5, 1.0);
  for i = 1, 3 do e:ResetAttachment(0, "weak_point_effect_0"..i); end;
  e.deadbodyTouchGround = e.isPissed and 4.53 or 2.62;
end;

-- Hunter_x keeps what its AI waits on in Client:OnUpdate: isPlayingAnimation (DoShootWeapon,
-- DoScream and CanHoldObject refuse while it runs) and pissedOffTime (its high pose ends
-- with it). A headless server never runs that update, so a Hunter fired or reared up once
-- and never again. CCoopHunter runs it there, with the local presentation silenced.
function A.ClientUpdate(e, frameTime)
  local update = e.Client and e.Client.OnUpdate;
  if not update or rawget(e, "coopUpdateFailed") then return; end;
  local prevShake = A.suppressShake;
  A.suppressShake = true;
  local ok = A.With(e, serverStubs, update, e, frameTime);
  A.suppressShake = prevShake;
  if not ok then rawset(e, "coopUpdateFailed", true); end;
end;

local clientStubs = { AddImpulse = noop };

-- A client: the server's event on one of its aliens.
function A.Receive(t)
  local e = t.entity and System.GetEntity(t.entity);
  local kind = t.kind;
  if kind == "effect" then
    Particle.SpawnEffect(t.text, t.pos, t.dir, t.value);
    return;
  end;
  if kind == "shake" then
    if g_gameRules and g_gameRules.ClientViewShake and t.pos and t.dir then
      g_gameRules:ClientViewShake(t.pos, t.dir.x, t.dir.y, t.dir.z, t.value);
    end;
    return;
  end;
  if kind == "meleepush" or kind == "meleehit" or kind == "meleecustom" then
    local target = t.shooter and System.GetEntity(t.shooter);
    if not g_localActor or target ~= g_localActor then return; end;
    if kind == "meleehit" and _time - (target._coopMeleeAt or -1) < 0.15 then return; end;
    local armor = target.actor:GetArmor() or 0;
    local impact = (armor > 10) and "sounds/physics:bullet_impact:mat_armor_fp" or "sounds/physics:bullet_impact:mat_flesh_fp";
    target:PlaySoundEvent(impact, g_Vectors.v000, g_Vectors.v010, SOUND_2D, SOUND_SEMANTIC_PLAYER_FOLEY);
    local alive = target.actor:GetHealth() > 0;
    if kind == "meleepush" then
      target.actor:CameraShake(t.value > 0 and t.value or 40, (t.dir and t.dir.x > 0) and t.dir.x or 0.5,
        (t.dir and t.dir.y > 0) and t.dir.y or 0.1, g_Vectors.v000);
      if alive and t.pos and (t.pos.x ~= 0 or t.pos.y ~= 0 or t.pos.z ~= 0) then
        target.actor:AddAngularImpulse(t.pos, 0.0, (t.dir and t.dir.z > 0) and t.dir.z or 2.5);
      end;
      if alive and (t.flags or 0) % 2 == 1 and BasicActor and BasicActor.DoPainSounds then
        A.Call(BasicActor.DoPainSounds, target);
      end;
    elseif kind == "meleecustom" then
      if t.part and t.part > 0 and t.dir then
        target:AddImpulse(-1, target:GetWorldPos(), t.dir, t.part, 1);
      end;
      target.actor:CameraShake(t.value > 0 and t.value or 20, 0.5, 0.1, g_Vectors.v000);
      if alive and t.pos and (t.pos.x ~= 0 or t.pos.y ~= 0 or t.pos.z ~= 0) then
        target.actor:AddAngularImpulse(t.pos, 0.0, 1.5);
      end;
    else
      target.actor:CameraShake(33, 0.35, 0.2, g_Vectors.v000);
      if alive and armor <= 0 and BasicActor and BasicActor.DoPainSounds then
        A.Call(BasicActor.DoPainSounds, target);
      end;
    end;
    target.viewBlur = 0.5;
    target.viewBlurAmt = tonumber(System.GetCVar("cl_hitBlur")) or 0.25;
    return;
  end;
  if kind == "kill" and t.flags == 1 and not (e and e.class == "Alien") then
    -- The blast removes the alien on the server; its burst does not need it.
    if not e then Particle.SpawnEffect("alien_special.AlienBlood.alien_explode", t.pos, g_Vectors.v001, 1.0); end;
  end;
  if not e then return; end;
  if kind == "hit" or kind == "spots" then
    -- text: the hit's type and the material it struck.
    local hitType, material = string.match(t.text or "", "^([^|]*)|?(.*)$");
    local hit = { target = e, targetId = e.id, shooterId = t.shooter, shooter = t.shooter and System.GetEntity(t.shooter),
      weaponId = t.weapon, weapon = t.weapon and System.GetEntity(t.weapon), pos = t.pos, dir = t.dir,
      normal = { x = -t.dir.x, y = -t.dir.y, z = -t.dir.z }, partId = t.part, damage = t.value, type = hitType or "",
      material_type = material ~= "" and material or nil, materialId = 0, radius = 0, remote = true };
    local handler = kind == "hit" and e.Client and e.Client.OnHit;
    if handler then
      local signal = AI.Signal;
      AI.Signal = noop;
      A.With(e, clientStubs, handler, e, hit, true);
      AI.Signal = signal;
    end;
    ClientSpots(e, t.flags or 0, hit);
  elseif kind == "kill" then
    A.Call(BasicActor.DoPainSounds, e, 1);
    if BasicAlien and BasicAlien.StopSounds then A.Call(BasicAlien.StopSounds, e); end;
    local death = A.deaths[e.class];
    if death then A.Call(death, e, t.flags == 1, t.pos); end;
  elseif kind == "melee" then
    -- Trooper_x:MeleeDamage's push, shake and impact for the local player it struck.
    local target = t.shooter and System.GetEntity(t.shooter);
    if not g_localActor or not target then return; end;
    if t.flags == 1 then
      if target.vehicle and target:IsEntityOnVehicle(g_localActor.id) then
        g_localActor.actor:CameraShake(random(20, 30), 0.2, 0.13, g_Vectors.v000);
      end;
      return;
    end;
    if target ~= g_localActor then return; end;
    e:PlaySoundEvent("sounds/physics:bullet_impact:mat_armor_fp", g_Vectors.v000, g_Vectors.v010, SOUND_2D, SOUND_SEMANTIC_PLAYER_FOLEY);
    target:AddImpulse(-1, target:GetPos(), t.dir, t.value, 1);
    target.actor:AddAngularImpulse(t.pos, 0.0, 0.4);
    target.actor:CameraShake(45, 0.3, 0.13, g_Vectors.v000);
    target.viewBlur = 0.5;
    target.viewBlurAmt = tonumber(System.GetCVar("cl_hitBlur")) or 0.25;
    if target.actor:GetHealth() > 0 and (target.actor:GetArmor() or 0) <= 0 and BasicActor and BasicActor.DoPainSounds then
      A.Call(BasicActor.DoPainSounds, target);
    end;
  elseif kind == "sound" then
    e:PlaySoundEvent(t.text, t.pos, t.dir, t.flags, t.semantic);
  elseif kind == "charge" then
    e:LoadParticleEffect(-1, t.text, { SpawnPeriod = 0, Scale = t.value, CountScale = 1, bCountPerUnit = 0,
      bSizePerUnit = 0, AttachType = "none", AttachForm = "none", bPrime = 0 });
  end;
end;
end;
)lua";

int ScriptAlienEvent(IFunctionHandler* handler)
{
    SmartScriptTable table;
    if (!handler->GetParam(1, table)) return handler->EndFunction();
    CCoopAliens::Params params;
    ScriptHandle id;
    if (table->GetValue("entity", id)) params.entity = EntityId(id.n);
    if (table->GetValue("shooter", id)) params.shooter = EntityId(id.n);
    if (table->GetValue("weapon", id)) params.weapon = EntityId(id.n);
    const char* text = nullptr;
    if (table->GetValue("kind", text) && text) params.kind = text;
    if (table->GetValue("text", text) && text) params.text = text;
    table->GetValue("pos", params.pos);
    table->GetValue("dir", params.dir);
    table->GetValue("value", params.value);
    table->GetValue("part", params.part);
    table->GetValue("flags", params.flags);
    table->GetValue("semantic", params.semantic);
    int channel = 0;
    table->GetValue("channel", channel);
    if (!params.entity || params.kind.empty()) return handler->EndFunction();
    if (auto* rules = static_cast<CCoopRules*>(g_pGame->GetGameRules())) rules->SendAlienEvent(params, channel);
    {
        IEntity* entity = gEnv->pEntitySystem->GetEntity(params.entity);
        if (!CoopMode::QuietLog()) CryLogAlways("[CrysisCoop] ALIEN event sent kind=%s name=%s text=%s value=%.1f flags=%d",
            params.kind.c_str(), entity ? entity->GetName() : "?", params.text.c_str(), params.value, params.flags);
    }
    return handler->EndFunction();
}

bool Installed()
{
    SmartScriptTable aliens;
    return gEnv->pScriptSystem->GetGlobalValue("CoopAliens", aliens);
}

Vec3 SafeNormal(const Vec3& v, const Vec3& fallback)
{
    return v.GetLengthSquared() > 1e-6f ? v.GetNormalized() : fallback;
}
}

void CCoopAliens::Params::SerializeWith(TSerialize ser)
{
    ser.Value("entity", entity, 'eid');
    ser.Value("shooter", shooter, 'eid');
    ser.Value("weapon", weapon, 'eid');
    ser.Value("kind", kind);
    if (strncmp(kind.c_str(), "w:", 2) == 0)
    {
        uint32 high = uint32(guid >> 32), low = uint32(guid & 0xffffffffu);
        ser.Value("guidHigh", high);
        ser.Value("guidLow", low);
        guid = uint64(high) << 32 | low;
        // Raw ids: these objects are not net-bound, so the 'eid' policy would send 0.
        for (EntityId& id : ref)
        {
            uint32 raw = id;
            ser.Value("ref", raw);
            id = EntityId(raw);
        }
    }
    ser.Value("text", text);
    ser.Value("pos", pos);
    ser.Value("dir", dir);
    ser.Value("value", value);
    ser.Value("part", part);
    ser.Value("flags", flags);
    ser.Value("semantic", semantic);
}

namespace
{
// -coop_alienpos: every peer logs each alien it has, to compare where the
// server's and each client's copy are and whether they live.
bool TraceAlienPositions()
{
    static const bool enabled = gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_alienpos") != nullptr;
    return enabled;
}

void LogAlienPositions()
{
    static float next = 0;
    const float now = gEnv->pTimer->GetCurrTime();
    if (!TraceAlienPositions() || now < next) return;
    next = now + 2;
    IActorIteratorPtr actors = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
    while (IActor* actor = actors->Next())
    {
        IEntity* entity = actor->GetEntity();
        const char* type = entity->GetClass()->GetName();
        if (stricmp(type, "Scout") && stricmp(type, "Trooper") && stricmp(type, "Alien") && stricmp(type, "Hunter") &&
            stricmp(type, "Observer") && stricmp(type, "Warrior")) continue;
        const Vec3 pos = entity->GetWorldPos();
        pe_status_dynamics dynamics;
        IPhysicalEntity* physics = entity->GetPhysics();
        const bool moving = physics && physics->GetStatus(&dynamics);
        const float mode = !stricmp(type, "Scout") ? static_cast<CCoopScout*>(actor)->MovementMode() : 0;
        CryLogAlways("[CrysisCoop] ALIENPOS side=%s name=%s id=%u class=%s pos=%.1f,%.1f,%.1f speed=%.1f health=%d hidden=%d physics=%d mode=%.1f",
            gEnv->bServer ? "server" : "client", entity->GetName(), entity->GetId(), type, pos.x, pos.y, pos.z,
            moving ? dynamics.v.GetLength() : -1.0f, actor->GetHealth(), entity->IsHidden(), physics ? physics->GetType() : -1, mode);
    }
}

// -coop_trooperprobe (Exodus, scripts/trooper-test.ps1): once the team has played
// a while, it enters the original AB1_Meet_Keegan trigger, which starts the
// hillside's Trooper waves, invulnerable so the fight lasts. Later the probe kills
// the first wave's Troopers and Scout once, so the Scouts carry in the next wave.
void TrooperProbe(CCoopRules& rules)
{
    static const ICmdLineArg* arg = gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_trooperprobe");
    if (!arg || !gEnv->bServer) return;
    static float seen = 0, placed = 0;
    static bool killed = false;
    const float now = gEnv->pTimer->GetCurrTime();
    std::vector<CActor*> players;
    IActorIteratorPtr actors = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
    while (IActor* actor = actors->Next())
        if (actor->IsPlayer() && actor->GetHealth() > 0 && !static_cast<CActor*>(actor)->GetSpectatorMode())
            players.push_back(static_cast<CActor*>(actor));
    if (players.size() < 2) { seen = 0; return; }
    if (!seen) seen = now;
    const Vec3 keegan(3354.3f, 2804.8f, 257.5f);
    if (!placed && now - seen > 20)
    {
        placed = now;
        for (size_t i = 0; i < players.size(); ++i)
        {
            rules.MovePlayer(players[i], keegan + Vec3(0, float(i) * 2, 0.2f), Ang3(0, 0, gf_PI * 0.5f));
            CryLogAlways("[CrysisCoop] ALIEN probe placed channel=%d", players[i]->GetChannelId());
        }
    }
    if (!placed) return;
    for (CActor* player : players)
        if (CNanoSuit* suit = static_cast<CPlayer*>(player)->GetNanoSuit())
            if (!suit->IsInvulnerable()) suit->SetInvulnerability(true);
    if (killed || now - placed < 100) return;
    killed = true;
    std::vector<IActor*> targets;
    actors = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
    while (IActor* actor = actors->Next())
        if ((!stricmp(actor->GetEntity()->GetClass()->GetName(), "Trooper") || !stricmp(actor->GetEntity()->GetClass()->GetName(), "Scout")) &&
            actor->GetHealth() > 0 && !actor->GetEntity()->IsHidden() && actor->GetEntity()->GetWorldPos().GetDistance(keegan) < 250)
            targets.push_back(actor);
    for (IActor* actor : targets)
    {
        HitInfo hit(players[0]->GetEntityId(), actor->GetEntityId(), 0);
        hit.damage = 100000;
        hit.type = rules.GetHitTypeId("bullet");
        hit.pos = actor->GetEntity()->GetWorldPos();
        hit.dir = Vec3(0, 1, 0);
        hit.normal = -hit.dir;
        rules.ServerHit(hit);
        CryLogAlways("[CrysisCoop] ALIEN probe killed name=%s", actor->GetEntity()->GetName());
    }
}
}

void CCoopAliens::Init(CCoopRules& rules)
{
    // CoopAliens survives map changes, but g_gameRules and its native methods
    // do not. Bind before level scripts or incoming events can use the bridge.
    if (!gEnv->bServer) return;
    IScriptTable::SUserFunctionDesc function;
    function.sFunctionName = "CoopAlienEvent";
    function.nParamIdOffset = 1;
    function.pFunctor = functor_ret(&ScriptAlienEvent);
    rules.GetEntity()->GetScriptTable()->AddFunction(function);
}

void CCoopAliens::Update(CCoopRules& rules)
{
    LogAlienPositions();
    TrooperProbe(rules);
    IScriptTable* script = rules.GetEntity()->GetScriptTable();
    if (!script || !gEnv->pScriptSystem) return;
    if (!Installed())
        gEnv->pScriptSystem->ExecuteBuffer(AlienScript, sizeof(AlienScript) - 1, "CoopAliens");
    // Only the headless server lacks the client side; a listen server has it.
    if (!gEnv->bServer || gEnv->bClient) return;
    const float now = gEnv->pTimer->GetCurrTime();
    if (now < m_nextInstall) return;
    m_nextInstall = now + 1.0f;
    SmartScriptTable aliens;
    HSCRIPTFUNCTION patch = nullptr;
    if (!gEnv->pScriptSystem->GetGlobalValue("CoopAliens", aliens) || !aliens->GetValue("Patch", patch) || !patch)
    {
        CryLogAlways("[CrysisCoop] ALIEN script missing");
        return;
    }
    int patched = 0;
    Script::CallReturn(gEnv->pScriptSystem, patch, patched);
    gEnv->pScriptSystem->ReleaseFunc(patch);
    if (patched) CryLogAlways("[CrysisCoop] ALIEN patched classes and entities=%d", patched);
}

void CCoopAliens::Receive(const Params& params)
{
    if (params.kind == "kill" && TraceAlienPositions())
        if (IEntity* entity = gEnv->pEntitySystem->GetEntity(params.entity))
            if (!stricmp(entity->GetClass()->GetName(), "Scout"))
            {
                const Vec3 pos = entity->GetWorldPos();
                CryLogAlways("[CrysisCoop] ALIEN death position name=%s error=%.2f server=%.1f,%.1f,%.1f client=%.1f,%.1f,%.1f",
                    entity->GetName(), pos.GetDistance(params.pos), params.pos.x, params.pos.y, params.pos.z, pos.x, pos.y, pos.z);
            }
    if (params.kind == "navjump")
    {
        IActor* actor = g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(params.entity);
        if (actor && actor->GetHealth() > 0 && !stricmp(actor->GetEntity()->GetClass()->GetName(), "Trooper"))
            static_cast<CCoopTrooper*>(actor)->ReceiveNavJump(params);
        if (!CoopMode::QuietLog()) CryLogAlways("[CrysisCoop] ALIEN navjump received name=%s animation=%s seconds=%.2f",
            actor ? actor->GetEntity()->GetName() : "?", params.text.c_str(), params.value);
        return;
    }
    if (params.kind == "jump" || params.kind == "jumpend" || params.kind == "jumpland")
    {
        IActor* actor = g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(params.entity);
        if (actor && actor->GetHealth() > 0 && !stricmp(actor->GetEntity()->GetClass()->GetName(), "Trooper"))
            static_cast<CCoopTrooper*>(actor)->ReceiveJump(params);
        if (!CoopMode::QuietLog()) CryLogAlways("[CrysisCoop] ALIEN %s received name=%s velocity=%.1f,%.1f,%.1f flags=%d",
            params.kind.c_str(), actor ? actor->GetEntity()->GetName() : "?", params.dir.x, params.dir.y, params.dir.z, params.flags);
        return;
    }
    if (params.kind == "signal")
    {
        // A grab's animation signal the server's grab handler set on its graph.
        IActor* actor = g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(params.entity);
        if (actor && actor->GetHealth() > 0)
        {
            static_cast<CActor*>(actor)->SetAnimationInput("Signal", params.text.c_str());
            if (!stricmp(actor->GetEntity()->GetClass()->GetName(), "Trooper"))
                static_cast<CCoopTrooper*>(actor)->ReceiveSignal(params.text.c_str());
        }
        if (!CoopMode::QuietLog()) CryLogAlways("[CrysisCoop] ALIEN signal received name=%s text=%s",
            actor ? actor->GetEntity()->GetName() : "?", params.text.c_str());
        return;
    }
    if (!Installed()) gEnv->pScriptSystem->ExecuteBuffer(AlienScript, sizeof(AlienScript) - 1, "CoopAliens");
    SmartScriptTable table(gEnv->pScriptSystem);
    table->SetValue("entity", ScriptHandle(params.entity));
    if (params.shooter) table->SetValue("shooter", ScriptHandle(params.shooter));
    if (params.weapon) table->SetValue("weapon", ScriptHandle(params.weapon));
    table->SetValue("kind", params.kind.c_str());
    table->SetValue("text", params.text.c_str());
    table->SetValue("pos", params.pos);
    table->SetValue("dir", params.dir);
    table->SetValue("value", params.value);
    table->SetValue("part", params.part);
    table->SetValue("flags", params.flags);
    table->SetValue("semantic", params.semantic);
    SmartScriptTable aliens;
    HSCRIPTFUNCTION receive = nullptr;
    if (gEnv->pScriptSystem->GetGlobalValue("CoopAliens", aliens) && aliens->GetValue("Receive", receive) && receive)
    {
        Script::Call(gEnv->pScriptSystem, receive, table);
        gEnv->pScriptSystem->ReleaseFunc(receive);
    }
    {
        IEntity* entity = gEnv->pEntitySystem->GetEntity(params.entity);
        if (!CoopMode::QuietLog()) CryLogAlways("[CrysisCoop] ALIEN event received kind=%s name=%s text=%s flags=%d",
            params.kind.c_str(), entity ? entity->GetName() : "?", params.text.c_str(), params.flags);
    }
}

namespace
{
// Scripts/Entities/AI/Aliens/Scout_x and Animations/graphs/Scout-new.xml: the
// items a grab handler carries, by the CarryItem input it sets.
const char* const CarryItems[] = { "none", "troopers", "lightObject" };
const int CarryCount = int(sizeof(CarryItems) / sizeof(CarryItems[0]));

int CarryIndex(const char* value)
{
    for (int i = 0; i < CarryCount; ++i)
        if (value && !stricmp(value, CarryItems[i])) return i;
    return -1;
}

// When the source clip gives a grab's event (clip length from scout.dba, the
// event's normalized time from scout_body_EventDataBase.animevents, after the
// graph's 0.2 s transition into the state):
// - CarryItem troopers -> none: DropTroopers, fly_droptrooper_02 (1.6 s), ObjectThrown at 0.978;
// - Signal dropLightObject: fly_throwLightobject_01 (1.933 s), ObjectThrown at 0.325;
// - Signal grabLightObject: fly_grabLightobject_01 (1.933 s), ObjectGrabbed at 0.75.
const float DropTroopersDelay = 0.2f + 1.6f * 0.978f;
const float ThrowLightObjectDelay = 0.2f + 1.933f * 0.32472f;
const float GrabLightObjectDelay = 0.2f + 1.933f * 0.75f;

bool HeadlessServer()
{
    return gEnv->bMultiplayer && gEnv->bServer && !gEnv->bClient;
}

// Within 200 m of a living player (any, or none in the game yet).
bool NearPlayer(const Vec3& pos)
{
    // The players' positions, gathered once a frame for every alien.
    static std::vector<Vec3> players;
    static int64 frame = -1;
    if (frame != gEnv->pTimer->GetFrameStartTime().GetValue())
    {
        frame = gEnv->pTimer->GetFrameStartTime().GetValue();
        players.clear();
        IActorIteratorPtr actors = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
        while (IActor* actor = actors->Next())
            if (actor->IsPlayer() && actor->GetHealth() > 0 && !static_cast<CActor*>(actor)->GetSpectatorMode())
                players.push_back(actor->GetEntity()->GetWorldPos());
    }
    for (const Vec3& player : players)
        if (player.GetSquaredDistance(pos) < 200.0f * 200.0f) return true;
    return players.empty();
}

bool GrabEvent(const char* name)
{
    return name && (!stricmp(name, "ObjectGrabbed") || !stricmp(name, "ObjectThrown") || !stricmp(name, "StartIK"));
}

// Trooper_x's melee: the clip's MeleeDamage event deals the hit, and
// JumpMeleeGround launches the leap before it. Its AI (MeleeAttack) is the server's.
bool MeleeEvent(const char* name)
{
    return name && (!stricmp(name, "MeleeDamage") || !stricmp(name, "JumpMeleeGround"));
}

// The clips Animations/graphs/Trooper.xml picks from for an AI signal (one state
// at random): when MeleeDamage comes (normalized time from
// trooper_eventdatabase.animevents times the clip's length in trooper.dba, over
// its playback speed, after the state's transition; -1: none) with its parameter,
// how long the clip plays, and the speed its root moves the alien sideways
// (trooper.dba's root speed; + right, - left).
struct SignalClip { float hit; int param; float seconds; float slide; };
struct AlienSignal
{
    const char* signal;
    bool leap;
    // The state's template moves the alien by the clip (MovementControlMethod Animation).
    bool animationMoves;
    SignalClip clips[3];
    int count;
    // Seconds the graph plays a lead-in state before the signal's state; its clip
    // and events start after it.
    float lead = 0;
};
const AlienSignal AlienSignals[] = {
    // MeleeAttack01..03: trooper_meleeAttack_01..03 (1.0, 1.067, 1.2 s), 0.2 s transition.
    { "meleeAttack", false, false, { { 0.2f + 1.0f * 0.5249f, 1, 1.2f, 0 }, { 0.2f + 1.067f * 0.56088f, 2, 1.267f, 0 },
        { 0.2f + 1.2f * 0.27378f, 3, 1.4f, 0 } }, 3 },
    // MeleeJump01..03: trooper_jumpMeleeAttack_01..03 (1.233, 1.233 at 0.9 speed, 1.2 s).
    { "meleeJumpAttack", false, true, { { 1.233f * 0.60924f, 4, 1.233f, 0 }, { 1.233f * 0.57128f / 0.9f, 4, 1.233f / 0.9f, 0 },
        { 1.2f * 0.63466f, 4, 1.2f, 0 } }, 3 },
    // JumpMeleeGround: trooper_chargeToJumpMeleeAttack_01 (1.233 s), JumpMeleeGround at 0.
    // From VertIdle and VertMoveFast the graph goes through VertToJumpMeleeGround
    // (trooper_flyVertTocharge_01, 1.0 s, left at 0.9) first.
    { "jumpMeleeGround", true, false, { { 1.233f * 0.5076f, 4, 1.233f, 0 } }, 1, 0.9f },
    // DodgeLeft/Right, DodgeShortLeft/Right (AlienMovementHAnimation: the clip moves
    // the alien horizontally): trooper_flyVertDodge_left/right_01 (0.833 s, 6.54 and
    // 6.75 m/s), _02 (0.667 s at 4.50, 0.633 s at 4.74 m/s).
    { "dodgeLeft", false, true, { { -1, 0, 0.8333f, -6.540f } }, 1 },
    { "dodgeRight", false, true, { { -1, 0, 0.8333f, 6.748f } }, 1 },
    { "dodgeShortLeft", false, true, { { -1, 0, 0.6667f, -4.502f } }, 1 },
    { "dodgeShortRight", false, true, { { -1, 0, 0.6333f, 4.737f } }, 1 },
};

const AlienSignal* FindAlienSignal(const char* value)
{
    for (const AlienSignal& entry : AlienSignals)
        if (value && !stricmp(value, entry.signal)) return &entry;
    return nullptr;
}

// The Jump event of the clip x_JumpStart[Direction] (Animations/graphs/Trooper.xml)
// plays for CTrooper::ProcessMovement's AngleX/AngleZ, in seconds into the clip
// (trooper_eventdatabase.animevents times trooper.dba's clip length). x_Fly[Direction]
// selects the direction: AngleX 120..180 Back, 75..105 Vert, 1..40 by AngleZ
// ForwardLow (-45..45), Left (-135..-45) or Right (45..135), otherwise ForwardHigh.
float JumpStartEvent(float angleX, float angleZ)
{
    if (angleX >= 120.0f) return 0.0f;                         // trooper_jumpStart_backward_01
    if (angleX >= 75.0f && angleX <= 105.0f) return 0.6f * 0.16945f; // trooper_jumpStart_Vert_01
    if (angleX >= 1.0f && angleX <= 40.0f)
    {
        if (angleZ >= -45.0f && angleZ <= 45.0f) return 0.8333f * 0.2226f;      // _FwdLow_01
        if (angleZ >= -135.0f && angleZ < -45.0f) return 0.9333f * 0.23247f;    // _FwdHigh_left_01
        if (angleZ > 45.0f && angleZ <= 135.0f) return 0.8333f * 0.23247f;      // _FwdHigh_right_01
    }
    return 1.0f * 0.16945f;                                    // trooper_jumpStart_FwdHigh_01
}

// Animations/graphs/Trooper.xml's Action keys, which CTrooper::SetParams'
// overrideFlyAction names (TrooperGrabbedByScout: grabbedByScout, then idle).
const char* const FlyActions[] = { "idle", "grabbedByScout", "fly", "fly30", "fly60", "fly90", "flyLeft", "flyNoStart",
    "flyRight", "grabStruggleFP", "land", "onRock1_5", "reboot", "stayOnCeiling", "stayOnCeiling5", "stayOnRock",
    "stayOnWallLeft", "stayOnWallRight" };
const int FlyActionCount = int(sizeof(FlyActions) / sizeof(FlyActions[0]));

// A Trooper's smart-object link (Libs/SmartObjects.xml, eAT_AnimationSignal,
// navigation rule) plays the Signal state of Animations/graphs/Trooper.xml, whose
// clip (TentacleAlienIdleToIdleGhost: movement by animation) carries it to the
// link's exit: its length in trooper.dba and the part its state stays for.
struct NavClip { const char* signal; float seconds; float stay; };
const NavClip NavClips[] = {
    { "jump12mLong", 1.4f, 0.9f }, { "jumpHut1_5m", 1.4f, 0.9f }, { "jump6mLong", 1.0f, 0.9f }, { "jumpBack", 1.0f, 0.9f },
    { "jumpBounceDoubleLeft", 1.5333f, 0.95f }, { "jumpBounceDoubleLeft2", 1.5333f, 0.95f },
    { "jumpBounceSingleLeft", 1.8333f, 0.9f }, { "jumpBounceSingleRight", 3.3333f, 0.9f },
    { "jumpHut3m", 1.3f, 0.9f }, { "jumpHut5m", 1.8333f, 0.9f }, { "jumpOffHut3m", 1.5f, 0.9f },
    { "vaultLTV", 1.9667f, 0.9f }, { "vaultOverFenceHigh", 1.5667f, 0.9f }, { "vaultOverFenceHighShort", 1.3333f, 0.9f },
    { "vaultOverFenceLow", 1.5667f, 1.0f }, { "vaultOverFenceLowShort", 1.3333f, 0.9f },
    { "doorway", 0.6667f, 0.9f }, { "doorway5m", 1.3333f, 0.9f },
};

// How long the link's clip carries the alien from 'from' to 'to'.
float NavSeconds(const char* signal, const Vec3& from, const Vec3& to)
{
    for (const NavClip& clip : NavClips)
        if (!stricmp(signal, clip.signal)) return clip.seconds * clip.stay;
    // A link with no clip in the graph: its run-up, fall and recovery.
    const float drop = max(0.0f, from.z - to.z), climb = max(0.0f, to.z - from.z);
    return 0.6f + sqrt_tpl(2.0f * drop / 9.81f) + climb * 0.35f + Vec2(to - from).GetLength() * 0.15f;
}

// The headless server's graph has no clip: it would finish the link at once and
// the AI would put the Trooper at its exit in one frame, which every client saw
// as a teleport. As CCoopGruntMovementController does for soldiers, the AI's
// queries go to throwaway ids; CCoopAlienT::UpdateNavJump plays the link and
// answers the AI's end query.
class CCoopTrooperMovementController : public CCompatibilityAlienMovementController
{
public:
    explicit CCoopTrooperMovementController(CAlien* alien) : CCompatibilityAlienMovementController(alien) {}
    bool RequestMovement(CMovementRequest& request) override
    {
        if (HeadlessServer() && request.HasActorTarget() && request.GetActorTarget().navSO &&
            request.GetActorTarget().triggerUser == eAGTU_AI)
        {
            SActorTargetParams target = request.GetActorTarget();
            if (!running)
            {
                pending = true;
                animation = target.animation;
                signal = target.signalAnimation;
                queryEnd = target.pQueryEnd;
            }
            target.pQueryStart = &m_ignoredStart;
            target.pQueryEnd = &m_ignoredEnd;
            request.SetActorTarget(target);
        }
        else if (HeadlessServer() && request.RemoveActorTarget() && !running)
            pending = false;
        return CCompatibilityAlienMovementController::RequestMovement(request);
    }
    bool pending = false, running = false, signal = true;
    string animation;
    TAnimationGraphQueryID* queryEnd = nullptr;
private:
    TAnimationGraphQueryID m_ignoredStart = 0, m_ignoredEnd = 0;
};

// The graph answers a query only when its input takes a new value.
void AnswerQuery(IAnimationGraphState* graph, const char* name, const char* fallback, const string& value, TAnimationGraphQueryID* query)
{
    if (!query) return;
    const IAnimationGraphState::InputID input = graph->GetInputId(name);
    char current[256] = {};
    graph->GetInput(input, current);
    if (value == current) graph->SetInput(input, fallback);
    graph->SetInput(input, value.c_str(), query);
}
}

float CoopAlienAnimation(IEntity* entity, const char* value, bool signal)
{
    if (!entity || !gEnv->bServer || stricmp(entity->GetClass()->GetName(), "Trooper")) return 0;
    IActor* actor = g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(entity->GetId());
    return actor ? static_cast<CCoopTrooper*>(actor)->PlayAnimation(value, signal) : 0;
}

template <class Base>
float CCoopAlienT<Base>::PlayAnimation(const char* value, bool signal)
{
    const AlienSignal* entry = signal ? FindAlienSignal(value) : nullptr;
    if (!entry || this->GetHealth() <= 0) return 0;
    const SignalClip& clip = entry->clips[entry->count > 1 ? rand() % entry->count : 0];
    // The clients' graphs play the clip; their own MeleeDamage is ignored.
    CCoopAliens::Params params;
    params.entity = this->GetEntityId();
    params.kind = "signal";
    params.text = entry->signal;
    if (auto* rules = static_cast<CCoopRules*>(g_pGame->GetGameRules())) rules->SendAlienEvent(params);
    if (HeadlessServer())
    {
        const float now = gEnv->pTimer->GetCurrTime() + entry->lead;
        // The leap at the state's start: launched without its lead-in, the server's
        // Trooper landed a second before the clients' left the ground.
        if (entry->leap) m_leapAt = now;
        if (clip.hit >= 0)
        {
            m_meleeAt = now + clip.hit;
            m_meleeParam = clip.param;
        }
        if (entry->animationMoves) m_clipEnd = now + clip.seconds;
        // The state leaves its clip at 0.9 (stay_in_state_until); the root moves until then.
        m_slideUntil = clip.slide ? now + 0.9f * clip.seconds : 0;
        if (clip.slide)
        {
            Vec3 right = this->GetEntity()->GetWorldRotation().GetColumn0();
            right.z = 0;
            m_slide = SafeNormal(right, Vec3(1, 0, 0)) * clip.slide;
        }
    }
    if (!CoopMode::QuietLog()) CryLogAlways("[CrysisCoop] ALIEN signal clip name=%s signal=%s param=%d seconds=%.2f slide=%.2f",
        this->GetEntity()->GetName(), entry->signal, clip.param, clip.seconds, clip.slide);
    return entry->lead + clip.seconds;
}

// A client: a dodge moves its Trooper by the same root speed as the server's
// (PlayAnimation), not by its clip. Clip and server pushed it back and forth.
template <class Base>
void CCoopAlienT<Base>::ReceiveSignal(const char* value)
{
    const AlienSignal* entry = FindAlienSignal(value);
    if (!entry || entry->count != 1 || !entry->clips[0].slide) return;
    const SignalClip& clip = entry->clips[0];
    m_slideUntil = gEnv->pTimer->GetCurrTime() + 0.9f * clip.seconds;
    Vec3 right = this->GetEntity()->GetWorldRotation().GetColumn0();
    right.z = 0;
    m_slide = SafeNormal(right, Vec3(1, 0, 0)) * clip.slide;
}

// A dodge's root motion on the headless server: the clip's sideways speed replaces
// the AI's horizontal request, as the clip's movement does in the source.
template <class Base>
void CCoopAlienT<Base>::ProcessMovement(float frameTime)
{
    // CTrooper's landing (inAir back to 0) needs gEnv->bServer and the AI: only the
    // server's Trooper set its graph's Action back to idle. A client's stayed at
    // fly and started a new jump-start clip each time its graph returned to idle.
    // The server sends its landing; a client also lands its own fall (Land).
    bool landed = false, landedHere = false, idle = false;
    if constexpr (std::is_same_v<Base, CTrooper>)
    {
        const auto& jump = this->m_jumpParams;
        const bool grounded = gEnv->bMultiplayer && !this->m_bExactPositioning && m_stats.inAir == 0;
        landed = grounded && gEnv->bServer && jump.prevInAir > 0.3f && this->GetEntity()->GetAI();
        // A client's Trooper also falls on its own (CTrooper's free fall sets flyNoStart).
        landedHere = grounded && !gEnv->bServer && jump.prevInAir > 0 &&
            (jump.state == Base::JS_Flying || jump.state == Base::JS_ApproachLanding);
        idle = !(jump.bUseSpecialAnim && jump.specialAnimAGInput == AIANIM_ACTION && jump.specialAnimType == JUMP_ANIM_LAND);
    }
    Base::ProcessMovement(frameTime);
    if (landedHere) Land(idle);
    if (landed)
    {
        CCoopAliens::Params params;
        params.kind = "jumpland";
        params.entity = this->GetEntityId();
        params.flags = idle ? 1 : 0;
        if (auto* rules = static_cast<CCoopRules*>(g_pGame->GetGameRules())) rules->SendAlienEvent(params);
    }
    // A smart-object link: the entity follows the link's path, not the clip or the AI.
    if (m_nav.active || (m_nav.hold && gEnv->pTimer->GetCurrTime() < m_nav.hold))
    {
        if (this->m_pAnimatedCharacter) this->m_pAnimatedCharacter->SetMovementControlMethods(eMCM_Entity, eMCM_Entity);
        if (m_nav.active) this->m_moveRequest.velocity = ZERO;
        return;
    }
    if (gEnv->bMultiplayer && !gEnv->bServer && m_sequence && this->GetHealth() > 0) Steer();
    if (!m_slideUntil) return;
    if (gEnv->pTimer->GetCurrTime() >= m_slideUntil || this->GetHealth() <= 0 || m_stats.isRagDoll)
    {
        m_slideUntil = 0;
        return;
    }
    if (this->m_moveRequest.type != eCMT_Normal) return;
    // The graph hands the dodge's horizontal movement to a clip the server does not have.
    if (this->m_pAnimatedCharacter) this->m_pAnimatedCharacter->SetMovementControlMethods(eMCM_Entity, eMCM_Entity);
    this->m_moveRequest.velocity.x = m_slide.x;
    this->m_moveRequest.velocity.y = m_slide.y;
}

template <class Base>
void CCoopAlienT<Base>::SetParams(SmartScriptTable& table, bool resetFirst)
{
    if constexpr (std::is_same_v<Base, CTrooper>)
    {
        const bool relay = gEnv->bMultiplayer && gEnv->bServer;
        const bool jumping = this->m_jumpParams.state != Base::JS_None;
        Base::SetParams(table, resetFirst);
        if (!relay) return;
        const auto& jump = this->m_jumpParams;
        CCoopAliens::Params params;
        params.entity = this->GetEntityId();
        if ((table->HaveValue("jumpTo") || table->HaveValue("addVelocity")) && jump.bTrigger)
        {
            // The jump as SetParams left it, with the special clips set before it.
            // No campaign script passes addVelocity.
            params.kind = "jump";
            params.pos = jump.dest;
            params.dir = jump.velocity;
            params.value = jump.duration;
            params.flags = (jump.bUseStartAnim ? 1 : 0) | (jump.bUseSpecialAnim ? 2 : 0) | (jump.bUseAnimEvent ? 4 : 0) |
                (jump.bUseLandAnim ? 8 : 0) | (jump.bRelative ? 16 : 0);
            params.part = int(jump.specialAnimType) | int(jump.specialAnimAGInput) << 8;
            params.semantic = int(jump.landPreparationTime * 1000.0f + 0.5f);
            params.text = jump.specialAnimAGInputValue;
        }
        else if (jumping && jump.state == Base::JS_None)
        {
            // Any other SetParams ends the jump's state machine (landPreparationTime after a jump).
            params.kind = "jumpend";
            params.semantic = int(jump.landPreparationTime * 1000.0f + 0.5f);
        }
        else return;
        if (auto* rules = static_cast<CCoopRules*>(g_pGame->GetGameRules())) rules->SendAlienEvent(params);
        if (!CoopMode::QuietLog()) CryLogAlways("[CrysisCoop] ALIEN %s name=%s velocity=%.1f,%.1f,%.1f time=%.2f flags=%d",
            params.kind.c_str(), this->GetEntity()->GetName(), params.dir.x, params.dir.y, params.dir.z, params.value, params.flags);
        return;
    }
    Base::SetParams(table, resetFirst);
}

// A client: what the server's CTrooper::SetParams set; ProcessMovement then plays
// the jump-start clip, jumps at its Jump event, flies and lands as in the source.
template <class Base>
void CCoopAlienT<Base>::ReceiveJump(const CCoopAliens::Params& params)
{
    if constexpr (std::is_same_v<Base, CTrooper>)
    {
        auto& jump = this->m_jumpParams;
        jump.landPreparationTime = float(params.semantic) / 1000.0f;
        if (params.kind == "jumpend")
        {
            jump.state = Base::JS_None;
            return;
        }
        if (params.kind == "jumpland")
        {
            Land((params.flags & 1) != 0);
            return;
        }
        jump.addVelocity = ZERO;
        jump.dest = params.pos;
        jump.velocity = params.dir;
        jump.duration = params.value;
        jump.bUseStartAnim = (params.flags & 1) != 0;
        jump.bUseSpecialAnim = (params.flags & 2) != 0;
        jump.bUseAnimEvent = (params.flags & 4) != 0;
        jump.bUseLandAnim = (params.flags & 8) != 0;
        jump.bRelative = (params.flags & 16) != 0;
        jump.specialAnimType = static_cast<decltype(jump.specialAnimType)>(params.part & 0xff);
        jump.specialAnimAGInput = static_cast<decltype(jump.specialAnimAGInput)>(params.part >> 8);
        jump.specialAnimAGInputValue = params.text;
        jump.bTrigger = true;
        jump.bFreeFall = false;
        jump.bPlayingSpecialAnim = false;
    }
}

// CTrooper::ProcessMovement's landing, which runs only on the server (it signals the
// AI): the graph's Action back to idle, the land state, the effect. A client gets it
// from the server's landing and from its own Trooper touching ground, whichever comes first.
template <class Base>
void CCoopAlienT<Base>::Land(bool idle)
{
    if constexpr (std::is_same_v<Base, CTrooper>)
    {
        auto& jump = this->m_jumpParams;
        if (jump.state == Base::JS_None || jump.state == Base::JS_Landing) return;
        jump.bFreeFall = false;
        if (idle)
        {
            IAnimationGraphState* graph = this->GetAnimationGraphState();
            if (graph && !this->m_bOverrideFlyActionAnim) graph->SetInput(this->m_idActionInput, "idle");
            jump.state = Base::JS_Landing;
            jump.startTime = gEnv->pTimer->GetFrameStartTime();
            jump.initLandVelocity = jump.curVelocity;
            jump.landDepth = jump.curVelocity.GetNormalizedSafe().z;
        }
        else jump.state = Base::JS_None;
        jump.bUseSpecialAnim = false;
        if (IPhysicalEntity* phys = this->GetEntity()->GetPhysics())
        {
            pe_player_dynamics dynamics;
            dynamics.bSwimming = false;
            phys->SetParams(&dynamics);
        }
        // CTrooper::JumpEffect (private).
        IMaterialEffects* effects = g_pGame->GetIGameFramework()->GetIMaterialEffects();
        const TMFXEffectId effect = effects->GetEffectId("trooper_jump", m_stats.groundMaterialIdx);
        if (effect != InvalidEffectId)
        {
            SMFXRunTimeEffectParams fx;
            fx.pos = this->GetEntity()->GetWorldPos();
            fx.soundSemantic = eSoundSemantic_Physics_Footstep;
            effects->ExecuteEffect(effect, fx);
        }
    }
}

// The headless server plays no jump-start clip, so CTrooper waited for its 0.9 s
// fallback instead of the clip's Jump event, and Trooper_x:AnimationEvent never
// heard "Jump" (a double jump's second leap is timed from it). The server gives the
// event when the clip the graph picks would.
template <class Base>
void CCoopAlienT<Base>::UpdateJumpEvent(bool started)
{
    if constexpr (std::is_same_v<Base, CTrooper>)
    {
        const auto& jump = this->m_jumpParams;
        if (jump.state != Base::JS_JumpStart)
        {
            m_jumpEventAt = 0;
            return;
        }
        const float now = gEnv->pTimer->GetFrameStartTime().GetSeconds();
        if (started)
        {
            if (m_jumpEventAt) return;
            // CTrooper::ProcessMovement's AngleX and AngleZ for the start clip.
            m_jumpEventAt = -1;
            if (!jump.bUseStartAnim || (jump.bUseSpecialAnim && jump.specialAnimType == JUMP_ANIM_FLY)) return;
            Vec3 vN(jump.velocity), vNx(vN);
            vN.NormalizeSafe();
            vNx.z = 0;
            vNx.NormalizeSafe();
            float angleX = RAD2DEG(cry_acosf(CLAMP(vN.Dot(vNx), -1.f, 1.f)));
            if (m_viewMtx.GetColumn1().Dot(jump.velocity) < -0.001f) angleX = 180 - angleX;
            const Vec3 viewDir(m_viewMtx.GetColumn(1));
            const float angleZ = RAD2DEG(cry_acosf(CLAMP(vNx.Dot(viewDir), -1.f, 1.f)) * sgn(vNx.Cross(viewDir).z));
            m_jumpEventAt = jump.startTime.GetSeconds() + JumpStartEvent(angleX, angleZ);
            return;
        }
        if (m_jumpEventAt <= 0 || now < m_jumpEventAt) return;
        m_jumpEventAt = -1;
        AnimEventInstance event;
        event.m_EventName = "Jump";
        event.m_CustomParameter = "";
        this->AnimationEvent(this->GetEntity()->GetCharacter(0), event);
    }
}

template <class Base>
IActorMovementController* CCoopAlienT<Base>::CreateMovementController()
{
    if constexpr (std::is_same_v<Base, CTrooper>) return new CCoopTrooperMovementController(this);
    return Base::CreateMovementController();
}

// Where the link's path puts the alien now: straight from entry to exit with an
// arc over it. The clip's own root motion only plays on clients.
template <class Base>
void CCoopAlienT<Base>::MoveNavJump()
{
    const float t = min(1.0f, (gEnv->pTimer->GetCurrTime() - m_nav.started) / max(m_nav.seconds, 0.01f));
    Vec3 position = Vec3::CreateLerp(m_nav.from, m_nav.to, t);
    position.z += sin_tpl(t * gf_PI) * m_nav.arc;
    IEntity* entity = this->GetEntity();
    Matrix34 tm = entity->GetWorldTM();
    tm.SetTranslation(position);
    entity->SetWorldTM(tm);
    if (IPhysicalEntity* physics = entity->GetPhysics())
    {
        pe_action_set_velocity velocity;
        velocity.v = ZERO;
        physics->Action(&velocity);
    }
}

template <class Base>
void CCoopAlienT<Base>::UpdateNavJump()
{
    if constexpr (std::is_same_v<Base, CTrooper>)
    {
        auto* controller = static_cast<CCoopTrooperMovementController*>(this->GetMovementController());
        IAnimationGraphState* graph = this->GetAnimationGraphState();
        IEntity* entity = this->GetEntity();
        if (!controller || !graph || this->GetHealth() <= 0 || m_stats.isRagDoll)
        {
            if (controller) controller->pending = controller->running = false;
            m_nav.active = false;
            return;
        }
        const float now = gEnv->pTimer->GetCurrTime();
        if (controller->pending && !controller->running)
        {
            // The trigger activates once the Trooper stands at the link's entry.
            const SAnimationTarget* target = graph->GetAnimationTarget();
            if (!target || !target->activated) return;
            controller->pending = false;
            controller->running = true;
            m_nav.active = true;
            m_nav.started = now;
            m_nav.from = entity->GetWorldPos();
            m_nav.to = m_nav.from;
            if (IPipeUser* pipe = CastToIPipeUserSafe(entity->GetAI())) m_nav.to = pipe->GetLastSOExitHelperPos();
            m_nav.seconds = NavSeconds(controller->animation.c_str(), m_nav.from, m_nav.to);
            const float climb = max(0.0f, m_nav.to.z - m_nav.from.z), drop = max(0.0f, m_nav.from.z - m_nav.to.z);
            m_nav.arc = min(1.5f, 0.3f + climb + 0.1f * (drop + Vec2(m_nav.to - m_nav.from).GetLength()));
            CCoopAliens::Params params;
            params.entity = this->GetEntityId();
            params.kind = "navjump";
            params.text = controller->animation;
            params.pos = m_nav.from;
            params.dir = m_nav.to;
            params.value = m_nav.seconds;
            params.semantic = int(m_nav.arc * 1000.0f + 0.5f);
            params.flags = controller->signal ? 1 : 0;
            if (auto* rules = static_cast<CCoopRules*>(g_pGame->GetGameRules())) rules->SendAlienEvent(params);
            if (!CoopMode::QuietLog()) CryLogAlways("[CrysisCoop] ALIEN navjump start name=%s animation=%s from=%.1f,%.1f,%.1f to=%.1f,%.1f,%.1f seconds=%.2f",
                entity->GetName(), controller->animation.c_str(), m_nav.from.x, m_nav.from.y, m_nav.from.z, m_nav.to.x, m_nav.to.y, m_nav.to.z, m_nav.seconds);
        }
        if (!controller->running) return;
        MoveNavJump();
        if (now - m_nav.started < m_nav.seconds) return;
        controller->running = false;
        m_nav.active = false;
        m_nav.hold = now + 0.5f;
        graph->ClearTrigger(eAGTU_AI);
        AnswerQuery(graph, controller->signal ? "Signal" : "Action", controller->signal ? "none" : "idle", controller->animation,
            controller->queryEnd);
        // The path the AI planned before the link starts at its entry.
        if (IPipeUser* pipe = CastToIPipeUserSafe(entity->GetAI())) pipe->ClearPath("CrysisCoop smart object link done");
        if (!CoopMode::QuietLog()) CryLogAlways("[CrysisCoop] ALIEN navjump end name=%s pos=%.1f,%.1f,%.1f",
            entity->GetName(), entity->GetWorldPos().x, entity->GetWorldPos().y, entity->GetWorldPos().z);
    }
}

// A client: the link's clip plays from where its Trooper is to the server's exit.
template <class Base>
void CCoopAlienT<Base>::ReceiveNavJump(const CCoopAliens::Params& params)
{
    m_nav.active = true;
    m_nav.started = gEnv->pTimer->GetCurrTime();
    m_nav.from = this->GetEntity()->GetWorldPos();
    m_nav.to = params.dir;
    m_nav.seconds = params.value;
    m_nav.arc = float(params.semantic) / 1000.0f;
    m_nav.hold = m_nav.started + m_nav.seconds + 0.5f;
    Base::SetAnimationInput((params.flags & 1) ? "Signal" : "Action", params.text.c_str());
}

// CTrooper::ProcessAnimation sets the Action input from m_overrideFlyAction, which
// only the server's AI sets: a client's carried Trooper hung in the idle pose and
// never played the graph's GrabbedByScoutToFly tumble when the Scout let it go.
template <class Base>
void CCoopAlienT<Base>::UpdateFlyAction()
{
    if constexpr (std::is_same_v<Base, CTrooper>)
    {
        if (gEnv->bServer)
        {
            const char* action = this->m_overrideFlyAction.c_str();
            if (!stricmp(action, FlyActions[m_flyAction])) return;
            int index = 0;
            for (int i = 0; i < FlyActionCount; ++i)
                if (!stricmp(action, FlyActions[i])) index = i;
            if (index == m_flyAction) return;
            m_flyAction = index;
            this->GetGameObject()->ChangedNetworkState(eEA_GameServerDynamic);
            if (!CoopMode::QuietLog()) CryLogAlways("[CrysisCoop] ALIEN fly action name=%s action=%s", this->GetEntity()->GetName(), action);
        }
        else if (m_flyAction != m_flyActionShown && m_flyAction >= 0 && m_flyAction < FlyActionCount)
        {
            m_flyActionShown = m_flyAction;
            this->m_overrideFlyAction = FlyActions[m_flyAction];
            if (!CoopMode::QuietLog()) CryLogAlways("[CrysisCoop] ALIEN fly action shown name=%s action=%s",
                this->GetEntity()->GetName(), FlyActions[m_flyAction]);
        }
    }
}

// -coop_alienpos: an alien that moved farther in one frame than its speed carries it.
template <class Base>
void CCoopAlienT<Base>::TraceSnap(float frameTime)
{
    IEntity* entity = this->GetEntity();
    const Vec3 pos = entity->GetWorldPos();
    const Vec3 last = m_tracePos;
    m_tracePos = pos;
    if (last.IsZero() || frameTime <= 0 || entity->IsHidden() || this->GetHealth() <= 0) return;
    IAnimationGraphState* graph = this->GetAnimationGraphState();
    const char* state = graph && graph->GetCurrentStateName() ? graph->GetCurrentStateName() : "-";
    if (m_traceState != state)
    {
        m_traceState = state;
        CryLogAlways("[CrysisCoop] ALIEN state side=%s name=%s t=%.2f state=%s",
            gEnv->bServer ? "server" : "client", entity->GetName(), gEnv->pTimer->GetCurrTime(), state);
    }
    Vec3 velocity(ZERO);
    pe_status_dynamics dynamics;
    if (IPhysicalEntity* physics = entity->GetPhysics())
        if (physics->GetStatus(&dynamics)) velocity = dynamics.v;
    const float moved = pos.GetDistance(last);
    if (moved < 1.0f + 2.0f * velocity.GetLength() * frameTime) return;
    int jump = -1, exact = 0;
    if constexpr (std::is_same_v<Base, CTrooper>)
    {
        jump = this->m_jumpParams.state;
        exact = this->m_bExactPositioning ? 1 : 0;
    }
    CryLogAlways("[CrysisCoop] ALIEN snap side=%s name=%s class=%s t=%.2f moved=%.2f speed=%.1f from=%.1f,%.1f,%.1f to=%.1f,%.1f,%.1f state=%s air=%.2f jump=%d exact=%d parent=%d",
        gEnv->bServer ? "server" : "client", entity->GetName(), entity->GetClass()->GetName(), gEnv->pTimer->GetCurrTime(),
        moved, velocity.GetLength(), last.x, last.y, last.z, pos.x, pos.y, pos.z, state,
        m_stats.inAir, jump, exact, entity->GetParent() ? 1 : 0);
}

// What the alien's AnimationEvent does on the melee clip's MeleeDamage.
template <class Base>
void CCoopAlienT<Base>::UpdateMeleeEvents()
{
    const float now = gEnv->pTimer->GetCurrTime();
    if (m_leapAt && now >= m_leapAt)
    {
        m_leapAt = 0;
        if (this->GetHealth() > 0 && !m_stats.isRagDoll) this->CreateScriptEvent("animationevent", 1, "JumpMeleeGround");
    }
    if (!m_meleeAt || now < m_meleeAt) return;
    m_meleeAt = 0;
    if (this->GetHealth() <= 0 || m_stats.isRagDoll) return;
    this->CreateScriptEvent("animationevent", float(m_meleeParam), "MeleeDamage");
}

template <class Base>
bool CCoopAlienT<Base>::Request::Differs(const Request& other) const
{
    return !move.IsEquivalent(other.move, 0.05f) || !view.IsEquivalent(other.view, 0.01f) ||
        !look.IsEquivalent(other.look, 0.02f) || !fire.IsEquivalent(other.fire, 0.02f) ||
        !posTarget.IsEquivalent(other.posTarget, 0.05f) || !dirTarget.IsEquivalent(other.dirTarget, 0.02f) ||
        !upTarget.IsEquivalent(other.upTarget, 0.05f) || actions != other.actions ||
        movementMode != other.movementMode || forceOrient != other.forceOrient;
}

template <class Base>
void CCoopAlienT<Base>::Sample()
{
    m_request.move = m_input.movementVector;
    m_request.view = SafeNormal(m_viewMtx.GetColumn1(), FORWARD_DIRECTION);
    m_request.look = m_input.viewDir;
    m_request.fire = m_stats.fireDirGoal;
    m_request.posTarget = m_input.posTarget;
    m_request.dirTarget = m_input.dirTarget;
    m_request.upTarget = m_input.upTarget;
    m_request.actions = m_input.actions;
    m_request.movementMode = m_params.forceView;
    m_request.forceOrient = m_forceOrient;
    const float now = gEnv->pTimer->GetFrameStartTime().GetSeconds();
    const Vec3 pos = this->GetEntity()->GetWorldPos();
    m_request.at = pos;
    if constexpr (std::is_same_v<Base, CTrooper>)
    {
        // How fast it actually moves: a Trooper pressing into a player keeps its
        // physics velocity at the AI's 12 m/s while it stands still.
        const float frameTime = gEnv->pTimer->GetFrameTime();
        Vec3 moved = frameTime > 0 && !m_samplePos.IsZero() ? (pos - m_samplePos) / frameTime : Vec3(ZERO);
        if (moved.GetLengthSquared() > 30.0f * 30.0f) moved = ZERO;
        m_samplePos = pos;
        m_moved = Vec3::CreateLerp(m_moved, moved, 0.5f);
        m_request.velocity = m_moved;
    }
    else m_request.velocity = m_stats.velocity;
    // 20 Hz while the AI changes its mind: the alien flies fast and turns sharply.
    // An alien far from every player changes little on anyone's screen; 4 Hz
    // keeps a level full of Troopers and Scouts from flooding the clients.
    if (now < m_nextSample) return;
    // A Trooper also when it is no longer where clients expect it (blocked, braking).
    const bool drifted = std::is_same_v<Base, CTrooper> &&
        Vec2(pos - (m_sent.at + m_sent.velocity * min(0.5f, now - m_sentAt))).GetLength2() > 0.25f;
    if (!drifted && !m_request.Differs(m_sent)) return;
    m_nextSample = now + (NearPlayer(pos) ? 0.05f : 0.25f);
    m_sentAt = now;
    m_sent = m_request;
    ++m_sequence;
    this->GetGameObject()->ChangedNetworkState(eEA_GameServerDynamic);
}

template <class Base>
void CCoopAlienT<Base>::Apply(float frameTime)
{
    // The server's AI set these through SetActorMovement; the alien moves by them.
    m_input.movementVector = m_request.move;
    m_input.viewDir = m_request.look;
    m_input.posTarget = m_request.posTarget;
    m_input.dirTarget = m_request.dirTarget;
    m_input.upTarget = m_request.upTarget;
    m_input.actions = m_request.actions;
    // SET_MOVEMENT_MODE changes the Scout's acceleration and turn rules through
    // forceView. Clients have no AI to run that signal; the default mode brakes
    // between snapshots and leaves the model behind when the server kills it
    // at the end of a scripted flyby (Fleet's cruiser ambience).
    m_params.forceView = m_request.movementMode;
    m_forceOrient = m_request.forceOrient;
    m_stats.fireDirGoal = m_request.fire;
    // The AI sets its view every frame; the client turns there between updates.
    if (m_view.IsZero()) m_view = m_request.view;
    m_view = SafeNormal(Vec3::CreateSlerp(m_view, m_request.view, min(1.0f, frameTime * 15.0f)), m_request.view);
    this->SetDesiredDirection(m_view);
}

// A client's Trooper walked by the server AI's request, but the server's stops where
// the AI brakes or something blocks it. The client went on for metres until a
// physics snapshot put it back in one frame. While both walk on the ground, the
// client's Trooper moves at the server's speed, pulled toward where it is now.
template <class Base>
void CCoopAlienT<Base>::Steer()
{
    if constexpr (std::is_same_v<Base, CTrooper>)
    {
        if (!m_receivedAt || m_nav.active || (m_nav.hold && gEnv->pTimer->GetCurrTime() < m_nav.hold) || m_slideUntil) return;
        const auto jump = this->m_jumpParams.state;
        if (this->m_bExactPositioning || m_stats.inAir > 0 || (jump != Base::JS_None && jump != Base::JS_Landing)) return;
        if (this->m_moveRequest.type != eCMT_Normal || this->GetEntity()->GetParent()) return;
        const float age = min(0.5f, gEnv->pTimer->GetFrameStartTime().GetSeconds() - m_receivedAt);
        Vec3 error = m_request.at + m_request.velocity * age - this->GetEntity()->GetWorldPos();
        error.z = 0;
        const float distance = error.GetLength();
        // Close enough, or too far for a walk: the snapshot puts it there.
        if (distance > 8.0f) return;
        if (distance < 0.2f) error = ZERO;
        Vec3 pull = error * 3.0f;
        if (distance * 3.0f > 6.0f) pull *= 6.0f / (distance * 3.0f);
        // The server's Trooper's own speed, not its AI's request: blocked by an NPC
        // the client lacks or braking for a melee, the request ran on at 12 m/s.
        this->m_moveRequest.velocity.x = m_request.velocity.x + pull.x;
        this->m_moveRequest.velocity.y = m_request.velocity.y + pull.y;
    }
}

// A Trooper a Scout carries: the server's grab handler puts it at the Scout's grab
// bone every frame. A client has no grab: its Trooper fell between snapshots and
// jumped back up at each. It follows the server's position the same way.
template <class Base>
void CCoopAlienT<Base>::FollowCarry()
{
    if constexpr (std::is_same_v<Base, CTrooper>)
    {
        if (!m_receivedAt || m_flyAction != 1) return;
        // The server's own prediction (Sample): it sends again once its Trooper
        // drifts from it, so the client extrapolates exactly as far.
        const float age = min(0.5f, gEnv->pTimer->GetFrameStartTime().GetSeconds() - m_receivedAt);
        const Vec3 velocity = age < 0.5f ? m_request.velocity : Vec3(ZERO);
        IEntity* entity = this->GetEntity();
        Matrix34 tm = entity->GetWorldTM();
        tm.SetTranslation(m_request.at + m_request.velocity * age);
        entity->SetWorldTM(tm, ENTITY_XFORM_USER);
        if (IPhysicalEntity* physics = entity->GetPhysics())
        {
            pe_action_set_velocity set;
            set.v = velocity;
            physics->Action(&set);
        }
    }
}

template <class Base>
void CCoopAlienT<Base>::PrePhysicsUpdate()
{
    const bool alive = !this->GetEntity()->IsHidden() && !m_stats.isRagDoll && this->GetHealth() > 0;
    if (gEnv->bMultiplayer && !gEnv->bServer && m_sequence && alive)
    {
        Apply(gEnv->pTimer->GetFrameTime());
        FollowCarry();
    }
    if (HeadlessServer() && alive) UpdateJumpEvent(false);
    if (HeadlessServer()) UpdateNavJump();
    else if (gEnv->bMultiplayer && !gEnv->bServer && m_nav.active)
    {
        if (alive) MoveNavJump();
        if (!alive || gEnv->pTimer->GetCurrTime() - m_nav.started >= m_nav.seconds) m_nav.active = false;
    }
    // A Hunter's walk is animation-driven: a client's model went on playing where it
    // stood while the server's Hunter (no clips) walked 20 m away, and only caught up
    // seconds later. Rockets explode on the server's Hunter, so they flew through the
    // model players saw. Its model stays on the entity, except while a scene drives it.
    if (std::is_same<Base, CHunter>::value && gEnv->bMultiplayer && !gEnv->bServer && alive && this->m_pAnimatedCharacter)
    {
        ICharacterInstance* character = this->GetEntity()->GetCharacter(0);
        if (character && !character->GetISkeletonAnim()->GetTrackViewStatus())
            this->m_pAnimatedCharacter->SetLocationClampingOverride(0.5f, DEG2RAD(5.0f));
    }
    Base::PrePhysicsUpdate();
    if (HeadlessServer() && alive) UpdateJumpEvent(true);
    if (gEnv->bMultiplayer && gEnv->bServer && alive) Sample();
}

template <class Base>
bool CCoopAlienT<Base>::NetSerialize(TSerialize ser, EEntityAspects aspect, uint8 profile, int flags)
{
    if (!Base::NetSerialize(ser, aspect, profile, flags)) return false;
    if (aspect != eEA_GameServerDynamic) return true;
    Request& request = ser.IsWriting() ? m_sent : m_request;
    ser.Value("alienSequence", m_sequence, 'ui16');
    ser.Value("alienMove", request.move);
    ser.Value("alienView", request.view);
    ser.Value("alienLook", request.look);
    ser.Value("alienFire", request.fire);
    ser.Value("alienPos", request.posTarget);
    ser.Value("alienDir", request.dirTarget);
    ser.Value("alienUp", request.upTarget);
    ser.Value("alienActions", request.actions);
    ser.Value("alienMovementMode", request.movementMode);
    ser.Value("alienForce", request.forceOrient, 'bool');
    if constexpr (std::is_same_v<Base, CTrooper>)
    {
        ser.Value("alienAt", request.at);
        ser.Value("alienVelocity", request.velocity);
        if (ser.IsReading()) m_receivedAt = gEnv->pTimer->GetFrameStartTime().GetSeconds();
    }
    ser.Value("alienCarry", m_carry);
    if constexpr (std::is_same_v<Base, CTrooper>) ser.Value("alienFly", m_flyAction);
    return true;
}

template <class Base>
bool CCoopAlienT<Base>::CreateCodeEvent(SmartScriptTable& table)
{
    // Marks what the grab handler sets on the graph for this grab or drop.
    const bool outer = !m_inCodeEvent;
    m_inCodeEvent = true;
    const bool result = Base::CreateCodeEvent(table);
    if (outer) m_inCodeEvent = false;
    return result;
}

template <class Base>
bool CCoopAlienT<Base>::SetAnimationInput(const char* input, const char* value)
{
    // A Hunter's scripts set its one-shot signals themselves (Hunter_x's weapon_attack
    // opens the face with "fire", DoScream "scream"): every client's graph plays them.
    const bool scripted = std::is_same<Base, CHunter>::value && input && !stricmp(input, "Signal");
    if (gEnv->bMultiplayer && gEnv->bServer && (m_inCodeEvent || scripted) && input && value)
    {
        const float now = gEnv->pTimer->GetCurrTime();
        if (!stricmp(input, "CarryItem"))
        {
            const int carry = CarryIndex(value);
            if (carry >= 0 && carry != m_carry)
            {
                if (HeadlessServer() && carry == 0 && m_carry == 1) m_dropAt = now + DropTroopersDelay;
                m_carry = carry;
                this->GetGameObject()->ChangedNetworkState(eEA_GameServerDynamic);
                CryLogAlways("[CrysisCoop] ALIEN carry name=%s item=%s", this->GetEntity()->GetName(), value);
            }
        }
        else if (!stricmp(input, "Signal") && value[0] && stricmp(value, "none"))
        {
            if (HeadlessServer())
            {
                if (!stricmp(value, "dropLightObject")) m_dropAt = now + ThrowLightObjectDelay;
                else if (!stricmp(value, "grabLightObject")) m_grabAt = now + GrabLightObjectDelay;
            }
            CCoopAliens::Params params;
            params.entity = this->GetEntityId();
            params.kind = "signal";
            params.text = value;
            if (auto* rules = static_cast<CCoopRules*>(g_pGame->GetGameRules())) rules->SendAlienEvent(params);
        }
    }
    return Base::SetAnimationInput(input, value);
}

template <class Base>
void CCoopAlienT<Base>::AnimationEvent(ICharacterInstance* character, const AnimEventInstance& event)
{
    // The server owns the grab; a client's alien has no grab handler to start.
    if (gEnv->bMultiplayer && !gEnv->bServer && (GrabEvent(event.m_EventName) || MeleeEvent(event.m_EventName))) return;
    Base::AnimationEvent(character, event);
}

// What the alien's AnimationEvent does on the source clip's ObjectGrabbed and ObjectThrown.
template <class Base>
void CCoopAlienT<Base>::UpdateGrabEvents()
{
    if (!m_grabAt && !m_dropAt) return;
    const float now = gEnv->pTimer->GetCurrTime();
    if (m_grabAt && now >= m_grabAt)
    {
        m_grabAt = 0;
        if (m_pGrabHandler) m_pGrabHandler->StartGrab();
    }
    if (m_dropAt && now >= m_dropAt)
    {
        m_dropAt = 0;
        if (m_pGrabHandler) m_pGrabHandler->StartDrop();
        CryLogAlways("[CrysisCoop] ALIEN drop name=%s", this->GetEntity()->GetName());
    }
}

// The alien's Revive binds its trail and health-trail effects; this rebinds them
// on the current character.
template <class Base>
void CCoopAlienT<Base>::BindTrails()
{
    m_pTrailAttachment = nullptr;
    m_pHealthTrailAttachment = nullptr;
    m_character = this->GetEntity()->GetCharacter(0);
    if (!m_character || m_stats.isRagDoll || this->GetHealth() <= 0) return;
    IAttachmentManager* attachments = m_character->GetIAttachmentManager();
    const auto bind = [&](const char* effect, const char* name, const Vec3& dir) -> IAttachment* {
        if (!effect[0] || !gEnv->p3DEngine->FindParticleEffect(effect)) return nullptr;
        IAttachment* attachment = attachments ? attachments->GetInterfaceByName(name) : nullptr;
        if (!attachment) return nullptr;
        attachment->ClearBinding();
        auto* object = new CEffectAttachment(effect, Vec3(ZERO), dir.GetNormalized(), 1);
        object->CreateEffect();
        attachment->AddBinding(object);
        return attachment;
    };
    m_pTrailAttachment = bind(m_params.trailEffect, "trail_attachment", m_params.trailEffectDir);
    m_trailSpeedScale = 0;
    m_pHealthTrailAttachment = bind(m_params.healthTrailEffect, "health_trail_attachment", m_params.healthTrailEffectDir);
    m_healthTrailScale = 0;
}

template <class Base>
void CCoopAlienT<Base>::Revive(bool fromInit)
{
    Base::Revive(fromInit);
    m_character = this->GetEntity()->GetCharacter(0);
    m_grabAt = m_dropAt = m_meleeAt = m_leapAt = m_jumpEventAt = m_slideUntil = m_clipEnd = m_receivedAt = 0;
    // CTrooper::Revive resets m_overrideFlyAction to idle.
    m_flyActionShown = 0;
    m_tracePos = ZERO;
    m_nav = NavJump();
    if constexpr (std::is_same_v<Base, CTrooper>)
        if (auto* controller = static_cast<CCoopTrooperMovementController*>(this->GetMovementController()))
            controller->pending = controller->running = false;
    if (gEnv->bServer && m_carry)
    {
        m_carry = 0;
        this->GetGameObject()->ChangedNetworkState(eEA_GameServerDynamic);
    }
}

template <class Base>
void CCoopAlienT<Base>::Update(SEntityUpdateContext& ctx, int updateSlot)
{
    if (this->GetEntity()->GetCharacter(0) != m_character) BindTrails();
    if (TraceAlienPositions()) TraceSnap(ctx.fFrameTime);
    if (gEnv->bMultiplayer) UpdateFlyAction();
    if (gEnv->bMultiplayer && gEnv->bServer)
    {
        UpdateGrabEvents();
        UpdateMeleeEvents();
        // An animation-driven clip's state hands movement back to physics when it
        // leaves; the headless graph has no clip to leave.
        if (m_clipEnd && gEnv->pTimer->GetCurrTime() >= m_clipEnd)
        {
            m_clipEnd = 0;
            if (this->m_pAnimatedCharacter && this->GetHealth() > 0 && !m_stats.isRagDoll)
                this->m_pAnimatedCharacter->SetMovementControlMethods(eMCM_Entity, eMCM_Entity);
        }
        // The Hunter's AI timers live in its client update (CoopAliens.ClientUpdate).
        if (std::is_same<Base, CHunter>::value && HeadlessServer() && !this->GetEntity()->IsHidden())
        {
            SmartScriptTable aliens;
            HSCRIPTFUNCTION update = nullptr;
            IScriptTable* self = this->GetEntity()->GetScriptTable();
            if (self && gEnv->pScriptSystem->GetGlobalValue("CoopAliens", aliens) && aliens->GetValue("ClientUpdate", update) && update)
            {
                Script::Call(gEnv->pScriptSystem, update, self, ctx.fFrameTime);
                gEnv->pScriptSystem->ReleaseFunc(update);
            }
        }
    }
    else if (gEnv->bMultiplayer && m_carry != m_carryShown && m_carry >= 0 && m_carry < CarryCount &&
        this->GetAnimationGraphState())
    {
        // The carried item the server's grab handler set on its graph.
        m_carryShown = m_carry;
        Base::SetAnimationInput("CarryItem", CarryItems[m_carry]);
        CryLogAlways("[CrysisCoop] ALIEN carry shown name=%s item=%s", this->GetEntity()->GetName(), CarryItems[m_carry]);
    }
    Base::Update(ctx, updateSlot);
}

template class CCoopAlienT<CAlien>;
template class CCoopAlienT<CTrooper>;
template class CCoopAlienT<CScout>;
template class CCoopAlienT<CHunter>;
