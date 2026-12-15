#include "StdAfx.h"
#include "CoopWarrior.h"
#include "CoopRules.h"
#include "CoopMode.h"
#include "Game.h"
#include <IScriptSystem.h>
#include <IGameTokens.h>
#include <map>

namespace
{
std::map<EntityId, EntityId> s_localOfServer, s_serverOfLocal;

const char* const TokenNames[4] = { "weapon.tacgun.target0", "weapon.tacgun.target1", "weapon.tacgun.target2", "weapon.tacgun.target3" };

// The Warrior's script. A target is 0 for the Warrior, 1 and 2 for its singularity
// cannons (SC_0, SC_1) and 3 for its hatch (Interior). The server patches the
// Warrior class and each Warrior it finds (it has no client side) and sends what
// the script does; a client performs it on its own copies, spawned by the
// Warrior's own functions as the server's were.
const char WarriorScript[] = R"lua(
if not CoopWarrior then
CoopWarrior = { list = {}, st = {}, fol = {}, outputs = { SC1_Destroyed = 1, SC2_Destroyed = 2, Interior_Destroyed = 3 } };
local W = CoopWarrior;

-- Class wrappers persist, while these tables refer to one level's entities.
function W.Reset()
  W.list, W.st, W.fol = {}, {}, {};
end;

local function Log(text) System.LogAlways("[CrysisCoop] WARRIOR "..text); end;
local function Call(fn, ...)
  local ok, err = pcall(fn, ...);
  if not ok then Log("script error "..tostring(err)); end;
  return ok;
end;
local function vec(v) return v and { x = v.x, y = v.y, z = v.z } or { x = 0, y = 0, z = 0 }; end;
local function far(a, b, eps)
  return not a or not b or math.abs(a.x - b.x) > eps or math.abs(a.y - b.y) > eps or math.abs(a.z - b.z) > eps;
end;
local function distance(a, b) local x, y, z = a.x - b.x, a.y - b.y, a.z - b.z; return math.sqrt(x * x + y * y + z * z); end;

function W.Send(e, op, t, channel)
  t = t or {};
  t.entity = e.id;
  t.kind = "w:"..op;
  t.channel = channel;
  -- Presentation must not abort the original script's state/death transition.
  return Call(g_gameRules and g_gameRules.CoopWarriorEvent, g_gameRules, t);
end;

function W.Target(e, k)
  if k == 0 then return e; end;
  if k == 3 then return e.Interior; end;
  return e.SingularityCannons and e.SingularityCannons[k];
end;

------------------------------------------------------------------ server
function W.NearestPlayer(pos)
  local best, bestDistance;
  for _, p in pairs(System.GetEntitiesByClass("Player") or {}) do
    local a = p.actor;
    if a and a:GetHealth() > 0 and a:GetSpectatorMode() == 0 then
      local d = distance(p:GetWorldPos(), pos);
      if not bestDistance or d < bestDistance then best, bestDistance = p, d; end;
    end;
  end;
  return best;
end;

-- The source aims at g_localActor, which a headless server does not have: the
-- player nearest to the Warrior stands in for it.
function W.AquireTarget(self)
  local player = W.NearestPlayer(self:GetWorldPos());
  if not player then return; end;
  if self.Properties.SingularityCannons.bAlwaysAimAtPlayer == 1 then
    self:ActivateOutput("TargetId", player.id);
  end;
  Log("AquireTarget player="..tostring(player:GetName()));
  local anchors = self.DeckDestructionAnchors;
  local origin = player:GetPos();
  local offset = { x = 0, y = 0, z = 0 };
  local nearest, last = nil, 9999;
  for i = 1, table.getn(anchors) do
    SubVectors(offset, anchors[i]:GetPos(), origin);
    if LengthVector(offset) < last then last = LengthVector(offset); nearest = i; end;
  end;
  if anchors[nearest] then self:ActivateOutput("TargetId", anchors[nearest].id); end;
end;

function W.State(e)
  local s = W.st[e];
  if not s then s = { anim = {}, hidden = {}, dead = {}, moveActive = 0 }; W.st[e] = s; end;
  return s;
end;

function W.Dead(e, k)
  local s = W.State(e);
  if s.dead[k] then return; end;
  s.dead[k] = true;
  W.Send(e, "dead", { part = k });
end;

-- The animation calls the Warrior's script makes on itself and its cannons. An
-- animation's progress is where it was at its last speed change plus the time since.
function W.WrapAnimation(owner, e, k)
  local s = W.State(owner);
  local start, reset, speed = e.StartAnimation, e.ResetAnimation, e.SetAnimationSpeed;
  rawset(e, "StartAnimation", function(self, slot, name, layer, blend, rate, flags, ...)
    s.anim[k] = { name = name, pos = 0, t0 = System.GetCurrTime(), speed = rate or 1, layer = layer or 0, flags = flags or 0 };
    W.Send(owner, "anim", { text = name, part = k, value = rate or 1, flags = flags or 0, semantic = layer or 0 });
    return start(self, slot, name, layer, blend, rate, flags, ...);
  end);
  rawset(e, "ResetAnimation", function(self, slot, layer, ...)
    s.anim[k] = nil;
    W.Send(owner, "reset", { part = k, flags = layer or -1 });
    return reset(self, slot, layer, ...);
  end);
  rawset(e, "SetAnimationSpeed", function(self, slot, layer, rate, ...)
    local a = s.anim[k];
    if a then
      local now = System.GetCurrTime();
      a.pos, a.t0, a.speed = a.pos + (now - a.t0) * a.speed, now, rate or 1;
    end;
    W.Send(owner, "speed", { part = k, value = rate or 1, flags = layer or 0 });
    return speed(self, slot, layer, rate, ...);
  end);
end;

function W.WrapChild(owner, child, k)
  local s = W.State(owner);
  W.WrapAnimation(owner, child, k);
  local hide = child.Hide;
  if hide then
    rawset(child, "Hide", function(self, h, ...)
      local on = (h == 1 or h == true);
      s.hidden[k] = on;
      W.Send(owner, "hide", { part = k, flags = on and 1 or 0 });
      return hide(self, h, ...);
    end);
  end;
end;

function W.InitFields(e)
  local kids = W.State(e).kids;
  return { a = kids[1] and kids[1].id, b = kids[2] and kids[2].id, c = kids[3] and kids[3].id };
end;

-- The cannons and the hatch were (re)spawned: the clients spawn theirs.
function W.OnInit(e)
  local s = W.State(e);
  s.anim, s.hidden, s.dead = {}, {}, {};
  s.kids = { e.SingularityCannons[1], e.SingularityCannons[2], e.Interior };
  for k = 1, 3 do
    if s.kids[k] then W.WrapChild(e, s.kids[k], k); end;
  end;
  W.Send(e, "init", W.InitFields(e));
end;

function W.PatchEntity(e)
  rawset(e, "coopWarrior", true);
  W.State(e);
  W.WrapAnimation(e, e, 0);
  local play = e.PlaySoundEvent;
  if play then
    rawset(e, "PlaySoundEvent", function(self, name, offset, dir, flags, semantic, ...)
      if name and name ~= "" and not (flags and SOUND_LOOP and band(flags, SOUND_LOOP) ~= 0) then
        W.Send(self, "sound", { text = name, pos = vec(offset), dir = vec(dir or g_Vectors.v010),
          flags = flags or 0, semantic = semantic or 0 });
      end;
      return play(self, name, offset, dir, flags, semantic, ...);
    end);
  end;
  local output = e.ActivateOutput;
  if output then
    rawset(e, "ActivateOutput", function(self, name, ...)
      local k = W.outputs[name];
      if k then W.Dead(self, k); end;
      return output(self, name, ...);
    end);
  end;
  Log("entity patched name="..tostring(e:GetName()));
  if e.SingularityCannons and e.SingularityCannons[1] then W.OnInit(e); end;
end;

function W.PatchClass()
  local C = _G.Warrior;
  if type(C) ~= "table" or rawget(C, "coopWarrior") then return; end;
  rawset(C, "coopWarrior", true);
  C.AquireTarget = W.AquireTarget;
  local init = C.InitExternalObjects;
  C.InitExternalObjects = function(self, ...)
    local result = init(self, ...);
    if rawget(self, "coopWarrior") then Call(W.OnInit, self); end;
    return result;
  end;
  Log("class patched");
end;

-- The hover target the script chose (CheckForHoverSpot, CheckForSCFireSpot, phase two)
-- and its arrival, whichever function chose it; the cannons' and hatch's deaths.
function W.TickServer(e, s, dt)
  -- The headless server's entity update does not reach the Warrior's OnUpdate (the
  -- states' Move, the hover), so the hover runs from here unless the script's own
  -- update called Move lately.
  if not s.moveWrapped then
    s.moveWrapped = true;
    local move = e.Move;
    s.move = move;
    rawset(e, "Move", function(self, ...)
      if not s.driving then s.lastScriptMove = System.GetCurrTime(); end;
      return move(self, ...);
    end);
  end;
  local state = e:GetState();
  if (state == "PhaseOne" or state == "PhaseTwo") and e.Movement and e.Movement.active == 1
     and System.GetCurrTime() - (s.lastScriptMove or -1) > 0.25 then
    s.driving = true;
    local ok, err = pcall(e.Move, e, dt);
    s.driving = false;
    if not ok then e.Movement.active = 0; Log("server Move failed "..tostring(err)); end;
  end;
  -- Its real transform, a few times a second while it changes (a cutscene drives the
  -- Disabled Warrior on every peer by itself). Whatever moves the server's Warrior -
  -- Move, a graph, physics - the clients' copies follow it.
  local now = System.GetCurrTime();
  if e:GetState() ~= "Disabled" and (not s.nextSync or now >= s.nextSync) then
    local p, d = vec(e:GetWorldPos()), vec(e:GetDirectionVector(1));
    if far(p, s.sp, 0.05) or far(d, s.sd, 0.005) then
      s.nextSync, s.sp, s.sd = now + 0.25, p, d;
      W.Send(e, "sync", { pos = p, dir = d });
    end;
  end;
  local m = e.Movement;
  if m then
    local p, d = m.position, m.dir;
    if m.active == 1 and p and d then
      if s.moveActive ~= 1 or far(p, s.mp, 0.01) or far(d, s.md, 0.01) then
        s.moveActive, s.mp, s.md = 1, vec(p), vec(d);
        W.Send(e, "move", { pos = s.mp, dir = s.md });
      end;
    elseif s.moveActive == 1 then
      s.moveActive = 0;
      W.Send(e, "arrive", { pos = vec(e:GetWorldPos()), dir = vec(e:GetDirectionVector(1)) });
    end;
  end;
  if s.kids then
    for k = 1, 3 do
      local child = s.kids[k];
      if child and not s.dead[k] and child.IsDead and child:IsDead() then W.Dead(e, k); end;
    end;
  end;
end;

-- A client that joined later: the mirror as it stands.
function W.Join(channel)
  local now = System.GetCurrTime();
  for _, e in ipairs(W.list) do
    local s = W.st[e];
    if s and s.kids then
      W.Send(e, "init", W.InitFields(e), channel);
      for k, a in pairs(s.anim) do
        W.Send(e, "anim", { text = a.name, part = k, value = a.speed, flags = a.flags, semantic = a.layer,
          dir = { x = a.pos + (now - a.t0) * a.speed, y = 0, z = 0 } }, channel);
      end;
      for k, on in pairs(s.hidden) do
        if on then W.Send(e, "hide", { part = k, flags = 1 }, channel); end;
      end;
      for k, on in pairs(s.dead) do
        if on then W.Send(e, "dead", { part = k, flags = 1 }, channel); end;
      end;
      W.Send(e, "xform", { pos = vec(e:GetWorldPos()), dir = vec(e:GetDirectionVector(1)) }, channel);
      if e:GetState() ~= "Disabled" then W.Send(e, "sync", { pos = vec(e:GetWorldPos()), dir = vec(e:GetDirectionVector(1)) }, channel); end;
      if s.moveActive == 1 then W.Send(e, "move", { pos = s.mp, dir = s.md }, channel); end;
    end;
  end;
end;

------------------------------------------------------------------ client
W.Ops = {};

function W.Ops.init(e, t)
  e:CreateSingularityCannons();
  e:CreateInterior();
  local server = { t.a, t.b, t.c };
  local mine = { e.SingularityCannons[1], e.SingularityCannons[2], e.Interior };
  for k = 1, 3 do
    if server[k] and mine[k] then g_gameRules:CoopWarriorMap(server[k], mine[k].id); end;
  end;
end;

function W.Ops.anim(e, t)
  local x = W.Target(e, t.part);
  if not x then return; end;
  x:StartAnimation(0, t.text, t.semantic, 0, t.value, t.flags);
  if t.dir and t.dir.x > 0.01 then x:SetAnimationTime(0, t.semantic, t.dir.x); end;
end;

function W.Ops.reset(e, t)
  local x = W.Target(e, t.part);
  if x then x:ResetAnimation(0, t.flags); end;
end;

function W.Ops.speed(e, t)
  local x = W.Target(e, t.part);
  if x then x:SetAnimationSpeed(0, t.flags, t.value); end;
end;

function W.Ops.sound(e, t)
  e:PlaySoundEvent(t.text, t.pos, t.dir, t.flags, t.semantic);
end;

function W.Ops.hide(e, t)
  local x = W.Target(e, t.part);
  if x then x:Hide(t.flags); end;
end;

function W.Ops.dead(e, t)
  local x = W.Target(e, t.part);
  if x and x.CoopApplyDestruction then x:CoopApplyDestruction(true, t.flags == 1); end;
end;

function W.Ops.move(e, t)
  local m = e.Movement;
  if not m then return; end;
  m.position, m.dir, m.active = vec(t.pos), vec(t.dir), 1;
  m.vel, m.rot = { x = 0, y = 0, z = 0 }, { x = 0, y = 0, z = 0 };
end;

-- The server's end of a hover (or a late joiner's position): the client's own run
-- stops here, and snaps if it drifted.
function W.Ops.arrive(e, t)
  local m = e.Movement;
  if m then m.active = 0; end;
  local drift = distance(e:GetWorldPos(), t.pos);
  if t.kind == "w:xform" or drift > 0.5 or far(e:GetDirectionVector(1), t.dir, 0.05) then
    e:SetWorldPos(vec(t.pos));
    e:SetDirectionVector(vec(t.dir));
  end;
  Log("client "..string.sub(t.kind, 3).." drift="..string.format("%.2f", drift));
end;
W.Ops.xform = W.Ops.arrive;

-- The server's actual transform: the client eases its copy to it (W.Follow).
function W.Ops.sync(e, t)
  W.fol[e] = { pos = vec(t.pos), dir = vec(t.dir) };
end;

function W.Follow(e, dt)
  local f = W.fol[e];
  if not f then return; end;
  if e:GetState() == "Disabled" then W.fol[e] = nil; return; end;
  local p = e:GetWorldPos();
  local drift = distance(p, f.pos);
  if drift > 20 then
    e:SetWorldPos(vec(f.pos));
    e:SetDirectionVector(vec(f.dir));
    return;
  end;
  local k = math.min(1, dt * 4);
  if drift > 0.15 then
    e:SetWorldPos({ x = p.x + (f.pos.x - p.x) * k, y = p.y + (f.pos.y - p.y) * k, z = p.z + (f.pos.z - p.z) * k });
  end;
  local d = e:GetDirectionVector(1);
  if far(d, f.dir, 0.02) then
    local v = { x = d.x + (f.dir.x - d.x) * k, y = d.y + (f.dir.y - d.y) * k, z = d.z + (f.dir.z - d.z) * k };
    local len = math.sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
    if len > 0.001 then e:SetDirectionVector({ x = v.x / len, y = v.y / len, z = v.z / len }); end;
  end;
end;

function W.Receive(t)
  local e = t.entity and System.GetEntity(t.entity);
  if not e then Log("event for a missing Warrior kind="..tostring(t.kind)); return; end;
  local op = W.Ops[string.sub(t.kind, 3)];
  if op then Call(op, e, t); end;
end;

function W.Scan(mode)
  W.list = {};
  for _, e in pairs(System.GetEntitiesByClass("Warrior") or {}) do table.insert(W.list, e); end;
  if mode == 1 then
    Call(W.PatchClass);
    for _, e in ipairs(W.list) do
      if not rawget(e, "coopWarrior") then Call(W.PatchEntity, e); end;
    end;
  end;
  return table.getn(W.list);
end;

-- Every frame: the server watches its Warrior; a client moves its own along the
-- hover the server chose (the script's own Move, which only the server's states call)
-- and eases toward the transform the server last reported.
function W.Tick(dt, mode)
  for _, e in ipairs(W.list) do
    if mode == 1 then
      local s = W.st[e];
      if s and rawget(e, "coopWarrior") then Call(W.TickServer, e, s, dt); end;
    else
      if e.Movement and e.Movement.active == 1 then
        if not pcall(e.Move, e, dt) then
          e.Movement.active = 0;
          Log("client Move failed");
        end;
      end;
      Call(W.Follow, e, dt);
    end;
  end;
end;
end;
)lua";

int ScriptWarriorEvent(IFunctionHandler* handler)
{
    SmartScriptTable table;
    if (!handler->GetParam(1, table)) return handler->EndFunction();
    CCoopAliens::Params params;
    ScriptHandle id;
    if (!table->GetValue("entity", id)) return handler->EndFunction();
    IEntity* entity = gEnv->pEntitySystem->GetEntity(EntityId(id.n));
    const char* text = nullptr;
    if (table->GetValue("kind", text) && text) params.kind = text;
    if (!entity || !entity->GetGuid() || params.kind.empty()) return handler->EndFunction();
    params.guid = entity->GetGuid();
    params.entity = entity->GetId();
    if (table->GetValue("text", text) && text) params.text = text;
    table->GetValue("pos", params.pos);
    table->GetValue("dir", params.dir);
    table->GetValue("value", params.value);
    table->GetValue("part", params.part);
    table->GetValue("flags", params.flags);
    table->GetValue("semantic", params.semantic);
    static const char* const refs[4] = { "a", "b", "c", "d" };
    for (int i = 0; i < 4; ++i)
        if (table->GetValue(refs[i], id)) params.ref[i] = EntityId(id.n);
    int channel = 0;
    table->GetValue("channel", channel);
    if (auto* rules = static_cast<CCoopRules*>(g_pGame->GetGameRules())) rules->SendAlienEvent(params, channel);
    if (!CoopMode::QuietLog()) CryLogAlways("[CrysisCoop] WARRIOR sent op=%s name=%s text=%s part=%d value=%.2f flags=%d channel=%d",
        params.kind.c_str() + 2, entity->GetName(), params.text.c_str(), params.part, params.value, params.flags, channel);
    return handler->EndFunction();
}

// A client's cannon or hatch, spawned by the Warrior's script, stands for the server's.
int ScriptWarriorMap(IFunctionHandler* handler)
{
    ScriptHandle server, local;
    if (!handler->GetParam(1, server) || !handler->GetParam(2, local)) return handler->EndFunction();
    s_localOfServer[EntityId(server.n)] = EntityId(local.n);
    s_serverOfLocal[EntityId(local.n)] = EntityId(server.n);
    CryLogAlways("[CrysisCoop] WARRIOR map server=%u local=%u", unsigned(server.n), unsigned(local.n));
    return handler->EndFunction();
}

bool Installed()
{
    SmartScriptTable warrior;
    return gEnv->pScriptSystem->GetGlobalValue("CoopWarrior", warrior);
}

void Bind(IScriptTable* rules)
{
    IScriptTable::SUserFunctionDesc function;
    function.nParamIdOffset = 1;
    if (gEnv->bServer)
    {
        function.sFunctionName = "CoopWarriorEvent";
        function.pFunctor = functor_ret(&ScriptWarriorEvent);
        rules->AddFunction(function);
    }
    function.sFunctionName = "CoopWarriorMap";
    function.pFunctor = functor_ret(&ScriptWarriorMap);
    rules->AddFunction(function);
}

// 1: the headless server patches and watches the Warrior; 2: a client mirrors it.
// A listen server runs the Warrior's script as it is.
int Mode()
{
    if (gEnv->bServer) return gEnv->bClient ? 0 : 1;
    return gEnv->bClient ? 2 : 0;
}

bool CallGlobal(const char* name, int channel)
{
    SmartScriptTable warrior;
    HSCRIPTFUNCTION function = nullptr;
    if (!gEnv->pScriptSystem->GetGlobalValue("CoopWarrior", warrior) || !warrior->GetValue(name, function) || !function) return false;
    const bool result = Script::Call(gEnv->pScriptSystem, function, channel);
    gEnv->pScriptSystem->ReleaseFunc(function);
    return result;
}

bool CallTick(float frameTime, int mode)
{
    SmartScriptTable warrior;
    HSCRIPTFUNCTION function = nullptr;
    if (!gEnv->pScriptSystem->GetGlobalValue("CoopWarrior", warrior) || !warrior->GetValue("Tick", function) || !function) return false;
    const bool result = Script::Call(gEnv->pScriptSystem, function, frameTime, mode);
    gEnv->pScriptSystem->ReleaseFunc(function);
    return result;
}

bool CallReceive(const SmartScriptTable& table)
{
    SmartScriptTable warrior;
    HSCRIPTFUNCTION function = nullptr;
    if (!gEnv->pScriptSystem->GetGlobalValue("CoopWarrior", warrior) || !warrior->GetValue("Receive", function) || !function) return false;
    const bool result = Script::Call(gEnv->pScriptSystem, function, table);
    gEnv->pScriptSystem->ReleaseFunc(function);
    return result;
}
}

namespace CoopWarrior
{
EntityId LocalEntity(EntityId serverId)
{
    const auto it = s_localOfServer.find(serverId);
    return it == s_localOfServer.end() ? serverId : it->second;
}

EntityId ServerEntity(EntityId localId)
{
    const auto it = s_serverOfLocal.find(localId);
    return it == s_serverOfLocal.end() ? localId : it->second;
}

void EncodeToServer(EntityId& entity, int& part)
{
    // A local copy can get the server's id by chance; it is still not net-bound.
    const auto it = s_serverOfLocal.find(entity);
    if (it == s_serverOfLocal.end()) return;
    entity = 0;
    part = int(it->second);
}

void EncodeFromServer(EntityId& entity, int& part)
{
    IEntity* target = entity ? gEnv->pEntitySystem->GetEntity(entity) : nullptr;
    if (!target || target->GetProxy(ENTITY_PROXY_USER)) return;
    part = int(entity);
    entity = 0;
}

void Decode(EntityId& entity, int& part, bool client)
{
    if (!entity && part > 0)
    {
        entity = EntityId(part);
        part = 0;
    }
    if (client) entity = LocalEntity(entity);
}
}

void CCoopWarrior::Init(CCoopRules& rules)
{
    Bind(rules.GetEntity()->GetScriptTable());
    s_localOfServer.clear();
    s_serverOfLocal.clear();
    if (Installed()) CallGlobal("Reset", 0);
}

void CCoopWarrior::Update(CCoopRules& rules, float frameTime)
{
    const int mode = Mode();
    IScriptTable* script = rules.GetEntity()->GetScriptTable();
    if (!mode || !script || !gEnv->pScriptSystem) return;
    if (!Installed()) gEnv->pScriptSystem->ExecuteBuffer(WarriorScript, sizeof(WarriorScript) - 1, "CoopWarrior");
    const float now = gEnv->pTimer->GetCurrTime();
    if (now >= m_nextScan)
    {
        m_nextScan = now + 1.0f;
        SmartScriptTable warrior;
        HSCRIPTFUNCTION scan = nullptr;
        if (gEnv->pScriptSystem->GetGlobalValue("CoopWarrior", warrior) && warrior->GetValue("Scan", scan) && scan)
        {
            int count = 0;
            Script::CallReturn(gEnv->pScriptSystem, scan, mode, count);
            gEnv->pScriptSystem->ReleaseFunc(scan);
            if (count != m_warriors) CryLogAlways("[CrysisCoop] WARRIOR entities=%d mode=%s", count, mode == 1 ? "server" : "client");
            m_warriors = count;
        }
    }
    if (m_warriors) CallTick(frameTime, mode);
    if (mode == 1) UpdateTokens(rules);
}

// The TAC gun's lock targets, which the server's graph sets.
void CCoopWarrior::UpdateTokens(CCoopRules& rules)
{
    const float now = gEnv->pTimer->GetCurrTime();
    if (now < m_nextTokens) return;
    m_nextTokens = now + 0.2f;
    IGameTokenSystem* tokens = g_pGame->GetIGameFramework()->GetIGameTokenSystem();
    if (!tokens) return;
    bool changed = false;
    for (int i = 0; i < 4; ++i)
    {
        EntityId id = 0;
        if (tokens->FindToken(TokenNames[i])) tokens->GetTokenValueAs(TokenNames[i], id);
        if (id != m_tokens[i]) { m_tokens[i] = id; changed = true; }
    }
    if (changed) SendTokens(rules, 0);
}

void CCoopWarrior::SendTokens(CCoopRules& rules, int channel)
{
    CCoopAliens::Params params;
    params.kind = "w:tokens";
    for (int i = 0; i < 4; ++i) params.ref[i] = m_tokens[i];
    rules.SendAlienEvent(params, channel);
    CryLogAlways("[CrysisCoop] WARRIOR sent op=tokens %u %u %u %u channel=%d",
        unsigned(m_tokens[0]), unsigned(m_tokens[1]), unsigned(m_tokens[2]), unsigned(m_tokens[3]), channel);
}

void CCoopWarrior::SendJoinState(CCoopRules& rules, int channel)
{
    if (Mode() != 1 || !Installed()) return;
    CallGlobal("Join", channel);
    if (m_tokens[0] || m_tokens[1] || m_tokens[2] || m_tokens[3]) SendTokens(rules, channel);
}

void CCoopWarrior::Receive(const CCoopAliens::Params& params)
{
    if (params.kind == "w:tokens")
    {
        IGameTokenSystem* tokens = g_pGame->GetIGameFramework()->GetIGameTokenSystem();
        for (int i = 0; tokens && i < 4; ++i)
        {
            const TFlowInputData value(CoopWarrior::LocalEntity(params.ref[i]));
            IGameToken* token = tokens->FindToken(TokenNames[i]);
            if (token) token->SetValue(value);
            else tokens->SetOrCreateToken(TokenNames[i], value);
        }
        CryLogAlways("[CrysisCoop] WARRIOR received op=tokens %u %u %u %u",
            unsigned(params.ref[0]), unsigned(params.ref[1]), unsigned(params.ref[2]), unsigned(params.ref[3]));
        return;
    }
    if (!gEnv->pScriptSystem || Mode() != 2) return;
    if (!Installed()) gEnv->pScriptSystem->ExecuteBuffer(WarriorScript, sizeof(WarriorScript) - 1, "CoopWarrior");
    // A level entity has the same GUID on every peer; its entity id is the peer's own.
    IEntity* entity = gEnv->pEntitySystem->GetEntity(gEnv->pEntitySystem->FindEntityByGuid(params.guid));
    SmartScriptTable table(gEnv->pScriptSystem);
    table->SetValue("entity", ScriptHandle(entity ? entity->GetId() : 0));
    table->SetValue("kind", params.kind.c_str());
    table->SetValue("text", params.text.c_str());
    table->SetValue("pos", params.pos);
    table->SetValue("dir", params.dir);
    table->SetValue("value", params.value);
    table->SetValue("part", params.part);
    table->SetValue("flags", params.flags);
    table->SetValue("semantic", params.semantic);
    static const char* const refs[4] = { "a", "b", "c", "d" };
    for (int i = 0; i < 4; ++i)
        if (params.ref[i]) table->SetValue(refs[i], ScriptHandle(params.ref[i]));
    if (!CoopMode::QuietLog()) CryLogAlways("[CrysisCoop] WARRIOR received op=%s name=%s text=%s part=%d value=%.2f flags=%d",
        params.kind.c_str() + 2, entity ? entity->GetName() : "?", params.text.c_str(), params.part, params.value, params.flags);
    CallReceive(table);
}
