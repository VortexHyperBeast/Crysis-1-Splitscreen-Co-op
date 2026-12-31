#include "StdAfx.h"
#include "SplitScreen.h"
#include "CoopRevive.h"
#include "CoopRules.h"
#include "CoopText.h"
#include "CoopGame.h"
#include "CoopMode.h"
#include "Game.h"
#include "GameActions.h"
#include "Player.h"
#include "NanoSuit.h"
#include "HUD/HUD.h"
#include "HUD/HUDCrosshair.h"
#include "Menus/FlashMenuObject.h"
#include <IAgent.h>
#include <IActionMapManager.h>
#include <IInput.h>
#include <IGameRulesSystem.h>
#include <windows.h>

int CCoopRevive::s_forceDeath = 0;
CCoopRevive* CCoopRevive::s_server = nullptr;
CCoopRules* CCoopRevive::s_rules = nullptr;

namespace
{
// Seconds of bleeding left (0: standing), revive progress in percent, and how many are down.
constexpr TSynchedKey DownedKey = 32060;
constexpr TSynchedKey ReviveKey = 32061;
constexpr TSynchedKey DownedCountKey = 32062;

CActor* ActorById(EntityId id)
{
    return static_cast<CActor*>(g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(id));
}

bool Standing(CActor* actor)
{
    return actor && actor->IsPlayer() && actor->GetHealth() > 0 && !actor->GetSpectatorMode() &&
        !CCoopRevive::Downed(actor->GetEntityId());
}

// The keys bound to use: defaultProfile.xml binds it in the "default" action map, not "player".
int UseKeys(const char* (&keys)[4], const char* action = "use")
{
    IActionMapManager* manager = g_pGame->GetIGameFramework()->GetIActionMapManager();
    for (const char* name : {"default", "player"})
    {
        IActionMap* map = manager ? manager->GetActionMap(name) : nullptr;
        SActionMapBindInfo info = {};
        info.keys = keys;
        for (const char*& key : keys) key = nullptr;
        if (map && map->GetBindInfo(ActionId(action), info, 4) && info.nKeys > 0) return info.nKeys;
    }
    return 0;
}

// The body drops limp, as fall-and-play does: the networked sleep profile is a living
// ragdoll on every peer, whose view follows the head; back to alive plays the stand-up.
bool Sleeping(CActor* actor)
{
    return actor->GetGameObject()->GetAspectProfile(eEA_Physics) == eAP_Sleep;
}

void SetRagdoll(CActor* actor, bool sleep)
{
    const uint8 profile = actor->GetGameObject()->GetAspectProfile(eEA_Physics);
    if (sleep && profile == eAP_Alive) actor->GetGameObject()->SetAspectProfile(eEA_Physics, eAP_Sleep);
    else if (!sleep && profile == eAP_Sleep) actor->GetGameObject()->SetAspectProfile(eEA_Physics, eAP_Alive);
}

// Reach is measured to the body itself: a ragdoll's limbs lie metres from where its entity
// sits, and the server's and each client's ragdolls do not settle in quite the same pose.
float BodyDistance(IEntity* body, const Vec3& from)
{
    AABB bounds;
    body->GetWorldBounds(bounds);
    if (bounds.IsEmpty()) return body->GetWorldPos().GetDistance(from);
    const Vec3 nearest(clamp_tpl(from.x, bounds.min.x, bounds.max.x), clamp_tpl(from.y, bounds.min.y, bounds.max.y),
        clamp_tpl(from.z, bounds.min.z, bounds.max.z));
    return nearest.GetDistance(from);
}

// The silhouette the AI sees: a downed player is out of the fight, as BasicActor:OnCloaking hides a cloaked one.
void SetAIHidden(CActor* actor, bool downed)
{
    IAIObject* object = actor->GetEntity()->GetAI();
    IAIActor* ai = object ? object->CastToIAIActor() : nullptr;
    if (!ai) return;
    float scale = downed ? 1.0f : 0.0f;
    if (!downed)
        if (CNanoSuit* suit = static_cast<CPlayer*>(actor)->GetNanoSuit())
        {
            const int cloak = suit->GetCloak()->GetState();
            if (cloak == CLOAKMODE_CHAMELEON || cloak == CLOAKMODE_REFRACTION) scale = 1.0f;
        }
    AgentParameters parameters = ai->GetParameters();
    if (parameters.m_fCloakScale == scale && parameters.m_fCloakScaleTarget == scale) return;
    parameters.m_fCloakScale = scale;
    parameters.m_fCloakScaleTarget = scale;
    ai->SetParameters(parameters);
}
}

CCoopRevive::~CCoopRevive()
{
    if (s_server == this)
    {
        s_server = nullptr;
        s_rules = nullptr;
    }
    if (m_progress.IsLoaded()) m_progress.Invoke("showProgressBar", false);
    if (m_promptShown && m_flashHud && g_pGame && g_pGame->GetHUD() == m_flashHud) ShowPrompt(m_flashHud, string());
    // A level change while down must not leave the next level's player unable to move.
    if (g_pGameActions) ReleaseFilters();
}

void CCoopRevive::ReleaseFilters()
{
    if (m_noMoveSet) g_pGameActions->FilterNoMove()->Enable(false);
    if (m_noGrenadesSet) g_pGameActions->FilterNoGrenades()->Enable(false);
    m_noMoveSet = m_noGrenadesSet = false;
}

bool CCoopRevive::Downed(EntityId player)
{
    if (gEnv->bServer) return s_server && (s_server->m_down.count(player) != 0 || s_server->m_leaving.count(player) != 0);
    int seconds = 0;
    auto* storage = g_pGame->GetSynchedStorage();
    return storage && storage->GetEntityValue(player, DownedKey, seconds) && seconds > 0;
}

void CCoopRevive::GetUp(EntityId player)
{
    if (!s_server || !s_rules || !s_server->m_down.count(player)) return;
    CryLogAlways("[CrysisCoop] REVIVE taken along player=%u", unsigned(player));
    s_server->Finish(player, *s_rules, true, "");
}

const char* CCoopRevive::Protection(EntityId player)
{
    if (!s_server) return "none";
    if (s_server->m_down.count(player)) return "down";
    const auto grace = s_server->m_grace.find(player);
    return grace != s_server->m_grace.end() && grace->second > gEnv->pTimer->GetCurrTime() ? "revived" : "none";
}

int CCoopRevive::ScriptDownPlayer(IFunctionHandler* handler)
{
    ScriptHandle target, shooter, weapon;
    int type = 0;
    if (!s_server || !s_rules || !handler->GetParam(1, target)) return handler->EndFunction(false);
    handler->GetParam(2, shooter);
    handler->GetParam(3, weapon);
    handler->GetParam(4, type);
    CActor* actor = ActorById(EntityId(target.n));
    const bool leaving = s_server->LeaveSeat(actor, *s_rules);
    if (!leaving && !s_server->DownPlayer(actor, *s_rules)) return handler->EndFunction(false);
    Down& down = leaving ? s_server->m_leaving[EntityId(target.n)].hit : s_server->m_down[EntityId(target.n)];
    down.shooter = EntityId(shooter.n);
    down.weapon = EntityId(weapon.n);
    down.hitType = type;
    return handler->EndFunction(true);
}

int CCoopRevive::ScriptAbsorbs(IFunctionHandler* handler)
{
    ScriptHandle target;
    if (!s_server || s_forceDeath || !handler->GetParam(1, target)) return handler->EndFunction(false);
    const EntityId id = EntityId(target.n);
    const auto grace = s_server->m_grace.find(id);
    if (grace != s_server->m_grace.end())
    {
        const float left = grace->second - gEnv->pTimer->GetCurrTime();
        if (left > 0 && left <= ReviveGrace) return handler->EndFunction(true);
        s_server->m_grace.erase(grace);
    }
    return handler->EndFunction(s_server->m_down.count(id) != 0 || s_server->m_leaving.count(id) != 0);
}

bool CCoopRevive::LeaveSeat(CActor* actor, CCoopRules& rules)
{
    if (s_forceDeath || !actor || !actor->IsPlayer() || actor->GetSpectatorMode()) return false;
    if (m_leaving.count(actor->GetEntityId())) return true;
    IVehicle* vehicle = actor->GetLinkedVehicle();
    IVehicleSeat* seat = vehicle ? vehicle->GetSeatForPassenger(actor->GetEntityId()) : nullptr;
    if (!seat || !rules.LetsOutHurt(*vehicle) || rules.StartHolding() || !TeamStanding(rules, actor->GetEntityId())) return false;
    if (!seat->Exit(false, true)) return false;
    m_leaving[actor->GetEntityId()].since = gEnv->pTimer->GetCurrTime();
    actor->SetHealth(DownedHealth);
    SetAIHidden(actor, true);
    CryLogAlways("[CrysisCoop] REVIVE out of the seat channel=%u vehicle=%s", actor->GetChannelId(), vehicle->GetEntity()->GetName());
    return true;
}

void CCoopRevive::UpdateLeaving(CCoopRules& rules)
{
    const float now = gEnv->pTimer->GetCurrTime();
    for (auto it = m_leaving.begin(); it != m_leaving.end(); )
    {
        const EntityId id = it->first;
        const float since = now - it->second.since;
        CActor* actor = ActorById(id);
        const bool gone = !actor || actor->GetHealth() <= 0 || actor->GetSpectatorMode();
        // A ragdoll cannot start in a seat, so every window has to have the player out before.
        if (!gone && since >= 0 && (since < 0.6f || (actor->GetLinkedVehicle() && since < 2))) { ++it; continue; }
        const Down hit = it->second.hit;
        it = m_leaving.erase(it);
        if (!actor) continue;
        if (gone) { SetAIHidden(actor, false); continue; }
        const bool lies = DownPlayer(actor, rules);
        Down& down = m_down[id];
        down.shooter = hit.shooter;
        down.weapon = hit.weapon;
        down.hitType = hit.hitType;
        if (!lies) Finish(id, rules, false, "seat");
    }
}

bool CCoopRevive::DownPlayer(CActor* actor, CCoopRules& rules)
{
    if (s_forceDeath || !actor || !actor->IsPlayer() || actor->GetSpectatorMode() || m_down.count(actor->GetEntityId()))
        return false;
    const char* reason = nullptr;
    const SActorStats* stats = actor->GetActorStats();
    // A seat or a scene's link holds the player; there is nowhere to lie down.
    if (actor->GetLinkedVehicle() || actor->GetLinkedEntity()) reason = "linked";
    // Lying under water would only drown them more slowly.
    else if (static_cast<CPlayer*>(actor)->IsSwimming() || (stats && stats->headUnderWaterTimer > 0)) reason = "water";
    else if (static_cast<CCoopGame*>(g_pGame)->Intro().BlocksGameplay() || rules.StartHolding()) reason = "intro";
    else if (!TeamStanding(rules, actor->GetEntityId())) reason = "no-team";
    if (reason)
    {
        CryLogAlways("[CrysisCoop] REVIVE skipped channel=%u reason=%s", actor->GetChannelId(), reason);
        return false;
    }
    Down& down = m_down[actor->GetEntityId()];
    down.anchor = actor->GetEntity()->GetWorldPos();
    actor->SetHealth(DownedHealth);
    SetAIHidden(actor, true);
    SetRagdoll(actor, true);
    Publish(actor->GetEntityId(), int(BleedTime), 0);
    if (auto* storage = g_pGame->GetServerSynchedStorage()) storage->SetGlobalValue(DownedCountKey, int(m_down.size()));
    CryLogAlways("[CrysisCoop] REVIVE down channel=%u x=%.3f y=%.3f z=%.3f", actor->GetChannelId(),
        down.anchor.x, down.anchor.y, down.anchor.z);
    return true;
}

bool CCoopRevive::CanRevive(CActor* actor) const
{
    return Standing(actor) && !actor->GetLinkedVehicle();
}

bool CCoopRevive::TeamStanding(CCoopRules& rules, EntityId except) const
{
    for (int channel : rules.JoinedChannels())
    {
        CActor* actor = rules.GetActorByChannelId(channel);
        if (actor && actor->GetEntityId() != except && Standing(actor)) return true;
    }
    return false;
}

void CCoopRevive::Publish(EntityId player, int seconds, int percent)
{
    auto it = m_down.find(player);
    if (it != m_down.end())
    {
        if (it->second.sentSeconds == seconds && it->second.sentPercent == percent) return;
        it->second.sentSeconds = seconds;
        it->second.sentPercent = percent;
    }
    auto* storage = g_pGame->GetServerSynchedStorage();
    if (!storage || !gEnv->pEntitySystem->GetEntity(player)) return;
    storage->SetEntityValue(player, DownedKey, seconds);
    storage->SetEntityValue(player, ReviveKey, percent);
}

void CCoopRevive::Clear(EntityId player)
{
    if (!m_down.erase(player)) return;
    for (auto it = m_holds.begin(); it != m_holds.end(); )
        if (it->second == player) it = m_holds.erase(it); else ++it;
    Publish(player, 0, 0);
    if (auto* storage = g_pGame->GetServerSynchedStorage()) storage->SetGlobalValue(DownedCountKey, int(m_down.size()));
}

void CCoopRevive::Finish(EntityId player, CCoopRules& rules, bool revived, const char* reason)
{
    CActor* actor = ActorById(player);
    const auto found = m_down.find(player);
    const Down down = found != m_down.end() ? found->second : Down();
    Clear(player);
    if (!actor) return;
    if (revived)
    {
        actor->SetHealth(max(1, int(actor->GetMaxHealth() * ReviveHealth)));
        SetRagdoll(actor, false);
        SetAIHidden(actor, false);
        m_grace[player] = gEnv->pTimer->GetCurrTime() + ReviveGrace;
        CryLogAlways("[CrysisCoop] REVIVE up channel=%u health=%d", actor->GetChannelId(), actor->GetHealth());
        return;
    }
    SetAIHidden(actor, false);
    CryLogAlways("[CrysisCoop] REVIVE bleedout channel=%u reason=%s", actor->GetChannelId(), reason);
    // The normal death to whoever put them down: its respawn delay and the checkpoint respawn.
    IScriptTable* script = rules.GetEntity()->GetScriptTable();
    IScriptTable* playerScript = actor->GetEntity()->GetScriptTable();
    if (script && script->GetValueType("CoopKillDowned") == svtFunction)
        Script::CallMethod(script, "CoopKillDowned", ScriptHandle(player), ScriptHandle(down.shooter), ScriptHandle(down.weapon), down.hitType);
    else if (script && playerScript) Script::CallMethod(script, "KillPlayer", playerScript);
}

void CCoopRevive::OnKilled(EntityId player)
{
    if (m_down.count(player))
    {
        if (CActor* actor = ActorById(player)) SetAIHidden(actor, false);
        Clear(player);
    }
}

void CCoopRevive::ReceiveHold(int channel, const HoldParams& params, CCoopRules& rules)
{
    CActor* reviver = rules.GetActorByChannelId(channel);
    const bool valid = params.hold && m_down.count(params.target) && CanRevive(reviver) &&
        reviver->GetEntityId() != params.target;
    const auto held = m_holds.find(channel);
    const EntityId before = held != m_holds.end() ? held->second : 0;
    if (valid) m_holds[channel] = params.target;
    else m_holds.erase(channel);
    if ((valid ? params.target : 0) != before)
    {
        CActor* body = ActorById(params.target);
        const float distance = body && reviver ? BodyDistance(body->GetEntity(), reviver->GetEntity()->GetWorldPos()) : -1.0f;
        CryLogAlways("[CrysisCoop] REVIVE hold channel=%d target=%u active=%d distance=%.2f", channel, params.target, valid ? 1 : 0, distance);
    }
}

void CCoopRevive::UpdateServer(float frameTime, CCoopRules& rules)
{
    s_server = this;
    s_rules = &rules;
    IScriptTable* script = rules.GetEntity()->GetScriptTable();
    if (!m_scriptInstalled && script)
    {
        IScriptTable::SUserFunctionDesc function;
        function.nParamIdOffset = 1;
        function.sFunctionName = "CoopDownPlayer";
        function.pFunctor = functor_ret(&CCoopRevive::ScriptDownPlayer);
        script->AddFunction(function);
        function.sFunctionName = "CoopReviveAbsorbs";
        function.pFunctor = functor_ret(&CCoopRevive::ScriptAbsorbs);
        script->AddFunction(function);
        m_scriptInstalled = true;
    }
    UpdateLeaving(rules);
    if (m_down.empty())
    {
        m_holds.clear();
        return;
    }
    const bool teamStanding = TeamStanding(rules, 0);
    std::vector<std::pair<EntityId, bool>> finished;
    for (auto& entry : m_down)
    {
        const EntityId id = entry.first;
        Down& down = entry.second;
        CActor* actor = ActorById(id);
        if (!actor || actor->GetHealth() <= 0 || actor->GetSpectatorMode())
        {
            finished.push_back({id, false});
            continue;
        }
        // Nothing of the suit's regeneration while down.
        if (actor->GetHealth() > DownedHealth) actor->SetHealth(DownedHealth);
        SetAIHidden(actor, true);
        // The client stops its own input; a stale move or a push is put back.
        const Vec3 pos = actor->GetEntity()->GetWorldPos();
        const SActorStats* stats = actor->GetActorStats();
        // The ragdoll lies where it fell; only a living body that slid away is put back.
        if (Sleeping(actor) || (stats && stats->inAir > 0)) down.anchor = pos;
        else if (Vec2(pos.x - down.anchor.x, pos.y - down.anchor.y).GetLength() > 0.75f)
            rules.MovePlayer(actor, Vec3(down.anchor.x, down.anchor.y, pos.z), Ang3(actor->GetEntity()->GetWorldRotation()));
        // Every channel holding the key over this player keeps the revive going; none restarts it.
        bool reviving = false;
        for (const auto& hold : m_holds)
        {
            CActor* reviver = hold.second == id ? rules.GetActorByChannelId(hold.first) : nullptr;
            // The reviver's client found the body within reach of its own ragdoll; the server's
            // one can lie a metre or two from it after a roll down a slope.
            if (CanRevive(reviver) && BodyDistance(actor->GetEntity(), reviver->GetEntity()->GetWorldPos()) <= ReviveReach + 2.5f)
                reviving = true;
        }
        if (reviving) down.progress += frameTime / ReviveTime;
        else
        {
            down.progress = 0;
            down.bleed += frameTime;
        }
        // A scene takes the whole team along: nobody lies on the ground through it.
        if (down.progress >= 1 || rules.SceneHolding()) finished.push_back({id, true});
        else if (down.bleed >= BleedTime || !teamStanding) finished.push_back({id, false});
        else Publish(id, max(1, int(ceilf(BleedTime - down.bleed))), int(down.progress * 10) * 10);
    }
    for (auto it = m_holds.begin(); it != m_holds.end(); )
    {
        CActor* reviver = rules.GetActorByChannelId(it->first);
        if (!m_down.count(it->second) || !CanRevive(reviver)) it = m_holds.erase(it); else ++it;
    }
    for (const auto& done : finished)
    {
        CActor* actor = ActorById(done.first);
        const bool alive = actor && actor->GetHealth() > 0 && !actor->GetSpectatorMode();
        if (!alive) { OnKilled(done.first); continue; }
        Finish(done.first, rules, done.second, done.second ? "" : !teamStanding ? "no-team" : "time");
    }
}

void CCoopRevive::UpdateTestKey(EntityId target)
{
    static const bool test = gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_revivetest") != nullptr;
    // Only the first teammate who goes down is revived; the next one bleeds out.
    const bool press = test && target && m_testSeen == 1;
    if (!test || press == m_testPressed) return;
    const char* keys[4] = {};
    if (!UseKeys(keys) || !keys[0]) return;
    m_testPressed = press;
    SInputEvent event;
    event.deviceId = eDI_Keyboard;
    event.keyName = keys[0];
    event.state = press ? eIS_Pressed : eIS_Released;
    event.value = press ? 1.0f : 0.0f;
    CryLogAlways("[CrysisCoop] REVIVE test key=%s pressed=%d target=%u", keys[0], press ? 1 : 0, target);
    // Hidden test windows have event posting off (no focus); this is the listener a real key reaches.
    OnInputEvent(event);
}

bool CCoopRevive::UseKey(const SInputEvent& event) const
{
    const char* keys[4] = {};
    int count = UseKeys(keys);
    for (int i = 0; i < count; ++i)
        if (keys[i] && !stricmp(keys[i], event.keyName.c_str())) return true;
    // A pad's use button is bound to its own action (xi_use, X by default).
    if (event.deviceId != eDI_XI) return false;
    count = UseKeys(keys, "xi_use");
    if (count == 0) return !stricmp(event.keyName.c_str(), "xi_x");
    for (int i = 0; i < count; ++i)
        if (keys[i] && !stricmp(keys[i], event.keyName.c_str())) return true;
    return false;
}

void CCoopRevive::OnInputEvent(const SInputEvent& event)
{
    if (event.state == eIS_Released)
    {
        if (m_useHeld && UseKey(event)) m_useHeld = false;
        return;
    }
    if (event.state != eIS_Pressed || gEnv->pConsole->GetStatus() || (g_pGame->GetMenu() && g_pGame->GetMenu()->IsActive()))
        return;
    if (UseKey(event)) m_useHeld = true;
}

void CCoopRevive::ShowPrompt(CHUD* hud, const string& text)
{
    CHUDCrosshair* crosshair = hud ? hud->GetCrosshair() : nullptr;
    if (text.empty() || !crosshair)
    {
        // Only our own prompt is taken down.
        if (m_promptShown && crosshair && crosshair->GetUsability()) crosshair->SetUsability(0);
        m_promptShown = false;
        m_promptText.clear();
        return;
    }
    // An item within reach keeps the prompt the offhand gave it (the use key takes it first).
    if (!m_promptShown && crosshair->GetUsability()) return;
    if (m_promptShown && text == m_promptText && crosshair->GetUsability()) return;
    // The single-player use prompt beside the crosshair, as "TAKE SCAR". A parameter routes the
    // plain text through CHUD::LocalizeWithParams, which decodes UTF-8; the text has no '@' to fill.
    crosshair->SetUsability(1, text.c_str(), "");
    m_promptShown = true;
    m_promptText = text;
}

void CCoopRevive::UpdateClient(float frameTime, CCoopRules& rules, CHUD* hud)
{
    CPlayer* local = static_cast<CPlayer*>(g_pGame->GetIGameFramework()->GetClientActor());
    auto* storage = g_pGame->GetSynchedStorage();
    if (!local || !storage)
    {
        m_useHeld = false;
        return;
    }
    const EntityId localId = local->GetEntityId();
    const bool downed = local->GetHealth() > 0 && Downed(localId);
    if (downed != m_localDowned)
    {
        m_localDowned = downed;
        if (downed)
        {
            // Down again while still standing up: the filters are already ours.
            m_noMoveSet = m_noMoveSet || !g_pGameActions->FilterNoMove()->Enabled();
            m_noGrenadesSet = m_noGrenadesSet || !g_pGameActions->FilterNoGrenades()->Enabled();
            if (m_noMoveSet) g_pGameActions->FilterNoMove()->Enable(true);
            if (m_noGrenadesSet) g_pGameActions->FilterNoGrenades()->Enable(true);
        }
        else
        {
            // Revived: the hands get back what was holstered as they went down, and the legs move
            // again, once the stand-up is over (CPlayer::Update unholsters as a fall-and-play
            // ends). Walking during it slides the standing-up body along the ground.
            m_unholsterPending = local->GetHealth() > 0;
            m_unholsterWait = 0;
            if (!m_unholsterPending) ReleaseFilters();
        }
        CryLogAlways("[CrysisCoop] REVIVE local downed=%d", downed ? 1 : 0);
    }
    // The stand-up's camera follows the head without steering the entity (CCoopPlayer::UpdateView).
    static const bool test = gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_revivetest") != nullptr;
    if (m_unholsterPending && test)
    {
        // The stand-up's camera, frame by frame, to see it shake.
        const CCamera& camera = GetISystem()->GetViewCamera();
        const Ang3 view(camera.GetMatrix());
        const SPlayerStats* stats = static_cast<SPlayerStats*>(local->GetActorStats());
        const Vec3 entity = local->GetEntity()->GetWorldPos(), eye = camera.GetPosition();
        CryLogAlways("[CrysisCoop] REVIVE standup t=%.3f standing=%d head=%d profile=%d stance=%d entity=%.3f,%.3f,%.3f eye=%.3f,%.3f,%.3f view=%.2f,%.2f,%.2f",
            gEnv->pTimer->GetCurrTime(), stats->isStandingUp ? 1 : 0, int(stats->followCharacterHead.Value()),
            local->GetGameObject()->GetAspectProfile(eEA_Physics), int(local->GetStance()),
            entity.x, entity.y, entity.z, eye.x, eye.y, eye.z, RAD2DEG(view.x), RAD2DEG(view.y), RAD2DEG(view.z));
    }
    // The downed flag clears before the wake-up reaches this client: wait for the ragdoll to
    // end and the stand-up to finish (bounded, in case it never plays).
    if (m_unholsterPending && (downed || Sleeping(local) || static_cast<SPlayerStats*>(local->GetActorStats())->isStandingUp))
        m_unholsterWait += frameTime;
    else if (m_unholsterPending) m_unholsterWait = 10;
    if (m_unholsterPending && m_unholsterWait >= 6)
    {
        m_unholsterWait = 0;
        m_unholsterPending = false;
        ReleaseFilters();
        if (local->GetHealth() > 0 && local->GetHolsteredItem()) local->HolsterItem(false);
    }
    UpdateFlash(hud);
    string text;
    int seconds = 0, percent = 0;
    if (downed)
    {
        // Empty hands while down, as a NO_PLAYER scene keeps them (CCoopRules::UpdateSceneFreeze).
        IInventory* inventory = local->GetInventory();
        if (inventory && inventory->GetCurrentItem())
        {
            local->HolsterItem(true);
            if (inventory->GetCurrentItem())
            {
                g_pGame->GetIGameFramework()->GetIItemSystem()->SetActorItem(local, EntityId(0), false);
                local->GetGameObject()->ChangedNetworkState(CPlayer::ASPECT_CURRENT_ITEM);
            }
        }
        storage->GetEntityValue(localId, DownedKey, seconds);
        storage->GetEntityValue(localId, ReviveKey, percent);
    }
    UpdatePanel(hud && downed, seconds, percent);
    int count = 0;
    storage->GetGlobalValue(DownedCountKey, count);
    EntityId target = 0;
    IEntity* marked = nullptr;
    string markLabel;
    if (count > 0)
    {
        // Who is down now: announce a teammate once as they fall, find the nearest within reach,
        // and mark the nearest downed one (while down, the nearest who can come).
        std::set<EntityId> downedNow;
        float nearest = ReviveReach, nearestMarked = FLT_MAX, nearestServer = FLT_MAX;
        const Vec3 pos = local->GetEntity()->GetWorldPos();
        const bool canRevive = !downed && CanRevive(local);
        IActorIteratorPtr actors = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
        while (IActor* next = actors->Next())
        {
            if (!next->IsPlayer() || next->GetEntityId() == localId || next->GetHealth() <= 0) continue;
            IEntity* entity = next->GetEntity();
            float distance = Downed(next->GetEntityId()) ? BodyDistance(entity, pos) : entity->GetWorldPos().GetDistance(pos);
            // The body can lie elsewhere in this window: where the server has it counts as well.
            Vec3 there;
            if (Downed(next->GetEntityId()) && rules.DownedPlace(next->GetEntityId(), there))
            {
                const float server = there.GetDistance(pos);
                if (server < nearestServer) nearestServer = server;
                distance = min(distance, server);
            }
            if (!Downed(next->GetEntityId()))
            {
                if (downed && Standing(static_cast<CActor*>(next)) && distance < nearestMarked)
                {
                    nearestMarked = distance;
                    marked = entity;
                    markLabel = SplitScreen::EntityName(entity->GetName());
                }
                continue;
            }
            downedNow.insert(next->GetEntityId());
            if (!m_seenDowned.count(next->GetEntityId())) ++m_testSeen;
            // The battle log line multiplayer gives a death, in its warning colour.
            if (!m_seenDowned.count(next->GetEntityId()) && hud)
                hud->BattleLogEvent(eBLE_Warning, CoopText::Format("revive_teammate_down", SplitScreen::EntityName(entity->GetName())).c_str());
            if (canRevive && distance <= nearest)
            {
                nearest = distance;
                target = next->GetEntityId();
            }
            if (!downed && distance < nearestMarked)
            {
                nearestMarked = distance;
                marked = entity;
                int left = 0;
                storage->GetEntityValue(next->GetEntityId(), DownedKey, left);
                string value;
                value.Format("%d", left);
                markLabel = CoopText::Format("revive_marker", SplitScreen::EntityName(entity->GetName()), value.c_str());
            }
        }
        m_seenDowned.swap(downedNow);
        // USE while somebody is down and nothing comes of it: the log says why.
        static bool s_told = false;
        if (!m_useHeld) s_told = false;
        else if (!s_told && !target && !downed)
        {
            s_told = true;
            CryLogAlways("[CrysisCoop] REVIVE use without a target: nearest %.1f m, by the server's place %.1f m, can revive=%d", nearestMarked == FLT_MAX ? -1.0f : nearestMarked, nearestServer == FLT_MAX ? -1.0f : nearestServer, canRevive ? 1 : 0);
        }
    }
    else m_seenDowned.clear();
    // A revive under way: the download bar on both sides, in place of the use prompt and the marker.
    string bar;
    if (target)
    {
        IEntity* entity = gEnv->pEntitySystem->GetEntity(target);
        if (m_useHeld)
        {
            storage->GetEntityValue(target, ReviveKey, percent);
            bar = CoopText::Format("revive_bar_reviving", SplitScreen::EntityName(entity->GetName()));
        }
        else text = CoopText::Format("revive_prompt", SplitScreen::EntityName(entity->GetName()));
    }
    if (!bar.empty())
    {
        text.clear();
        marked = nullptr;
    }
    UpdateMarker(local, hud && !SplitScreen::Enabled() ? marked : nullptr, markLabel);   // split windows show the tag and edge plate instead
    UpdateProgress(hud ? bar : string(), percent, frameTime);
    UpdateTestKey(target);
    LogTestAnimation();
    const EntityId wanted = m_useHeld ? target : 0;
    if (wanted != m_sentTarget)
    {
        HoldParams params;
        params.target = wanted ? wanted : m_sentTarget;
        params.hold = wanted != 0;
        rules.SendReviveHold(params);
        m_sentTarget = wanted;
    }
    // A teammate's vehicle with a free seat keeps its ENTER prompt when the nearest door's seat is taken.
    const bool vehicle = text.empty() && bar.empty() && !target && SplitScreen::Enabled() && rules.BoardableVehicle(*local);
    if (vehicle) text = "@use_vehicle";
    else if (m_vehiclePrompt && text.empty() && CCoopRules::GameUseTarget(*local))
    {
        // The game has put its own prompt in its place: leave that one up.
        m_promptShown = false;
        m_promptText.clear();
    }
    m_vehiclePrompt = vehicle;
    ShowPrompt(hud, text);
}

namespace
{
std::wstring Wide(const string& text)
{
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, nullptr, 0);
    std::wstring result(size > 1 ? size - 1 : 0, L'\0');
    if (size > 1) MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, &result[0], size);
    return result;
}
}

void CCoopRevive::UpdateFlash(CHUD* hud)
{
    // Animations register with the HUD they were loaded under; a new HUD needs them loaded again.
    if (hud == m_flashHud) return;
    m_marker.Unload();
    m_progress.Unload();
    m_panel.Unload();
    m_panelStatus.clear();
    m_panelSeconds = -1;
    m_markerShown = false;
    m_markerLabel.clear();
    m_progressText.clear();
    m_progressSent = -1;
    // A new HUD has its own crosshair, without our prompt.
    m_promptShown = false;
    m_promptText.clear();
    m_flashHud = hud;
}

void CCoopRevive::UpdateMarker(CPlayer* local, IEntity* target, const string& label)
{
    if (!target)
    {
        if (m_markerShown) m_marker.Invoke("hideGrenadeDetector");
        m_markerShown = false;
        return;
    }
    if (!m_marker.IsLoaded())
    {
        // The single-player HUD's grenade detector, in its friendly colours where the patch has them.
        if (!m_marker.Load("Libs/UI/HUD_GrenadeDetect_Friendly.gfx", eFD_Center, eFAF_Visible) &&
            !m_marker.Load("Libs/UI/HUD_GrenadeDetect.gfx", eFD_Center, eFAF_Visible))
            return;
        m_marker.SetVariable("Root.Icons._visible", SFlashVarValue(false));
        m_markerShown = false;
        m_markerLabel.clear();
    }
    if (!m_markerShown)
    {
        m_marker.Invoke("showGrenadeDetector");
        m_markerShown = true;
    }
    // Lying, the body is about knee high; off screen or behind, the box keeps to the side it is on.
    const Vec3 world = target->GetWorldPos() + Vec3(0, 0, 0.4f);
    const CCamera& camera = GetISystem()->GetViewCamera();
    const Vec3 offset = world - camera.GetPosition();
    const Matrix34& view = camera.GetMatrix();
    const float ahead = offset.Dot(view.GetColumn1()), side = offset.Dot(view.GetColumn0());
    Vec3 screen(side < 0 ? 0.0f : 100.0f, 50.0f, 0.0f);
    if (ahead > 0.1f) gEnv->pRenderer->ProjectToScreen(world.x, world.y, world.z, &screen.x, &screen.y, &screen.z);
    screen.x = clamp_tpl(screen.x, 3.0f, 97.0f);
    screen.y = clamp_tpl(screen.y, 5.0f, 95.0f);
    // CHUD::UpdateProjectileTracker's placement: percent of the screen into the movie's own frame.
    IFlashPlayer* player = m_marker.GetFlashPlayer();
    const float movieWidth = float(player->GetWidth()), movieHeight = float(player->GetHeight());
    const float width = float(gEnv->pRenderer->GetWidth()), height = float(gEnv->pRenderer->GetHeight());
    const float scaleX = movieHeight / 100.0f * width / height, scaleY = movieHeight / 100.0f;
    const float margin = (movieWidth - width * movieHeight / height) * 0.5f;
    const float box = 18.0f * movieHeight / height;
    char value[32];
    snprintf(value, sizeof(value), "%f", screen.x * scaleX - box + margin);
    m_marker.SetVariable("Root.GrenadeDetect._x", SFlashVarValue(value));
    snprintf(value, sizeof(value), "%f", screen.y * scaleY - box);
    m_marker.SetVariable("Root.GrenadeDetect._y", SFlashVarValue(value));
    snprintf(value, sizeof(value), "%.1fM", world.GetDistance(local->GetEntity()->GetWorldPos()));
    m_marker.Invoke("setDistance", SFlashVarValue(value));
    if (label != m_markerLabel)
    {
        m_markerLabel = label;
        const std::wstring text = Wide(label);
        m_marker.Invoke("setGrenadeType", SFlashVarValue(text.c_str()));
    }
}

void CCoopRevive::UpdateProgress(const string& text, int percent, float frameTime)
{
    if (text.empty())
    {
        if (m_progress.IsLoaded())
        {
            // As CHUD::ShowProgress(-1); closing also stops the download loop sound.
            m_progress.Invoke("showProgressBar", false);
            m_progress.Unload();
        }
        m_progressText.clear();
        m_progressSent = -1;
        return;
    }
    if (!m_progress.IsLoaded())
    {
        // The intel download bar (HUD:ProgressBar) at that node's default place, below the crosshair.
        if (!m_progress.Load("Libs/UI/HUD_ProgressBar.gfx", eFD_Center, eFAF_Default)) return;
        m_progress.Invoke("showProgressBar", true);
        SFlashVarValue position[2] = { 400 * 1024 / 800, 300 * 768 / 512 };
        m_progress.Invoke("setPosition", position, 2);
        m_progressText.clear();
        m_progressSent = -1;
        m_progressValue = 0;
    }
    if (text != m_progressText)
    {
        m_progressText = text;
        const std::wstring wide = Wide(text);
        SFlashVarValue args[2] = { wide.c_str(), 1 };
        m_progress.Invoke("setText", args, 2);
    }
    // The server sends tenths; between them the bar runs at the revive's own pace.
    m_progressValue = clamp_tpl(m_progressValue + frameTime * 100.0f / ReviveTime, float(percent), float(min(percent + 10, 100)));
    const int shown = max(1, int(m_progressValue));
    if (shown != m_progressSent)
    {
        m_progressSent = shown;
        m_progress.Invoke("setProgressBar", shown);
    }
}

void CCoopRevive::UpdatePanel(bool shown, int seconds, int percent)
{
    if (SplitScreen::Enabled())
    {
        SplitScreen::DownedPanel& panel = SplitScreen::Downed();
        panel.shown = shown;
        panel.seconds = max(seconds, 0);
        panel.percent = percent;
        return;
    }
    if (!shown)
    {
        // As CHUD::ShowKillAreaWarning(false): the panel goes with its movie.
        if (m_panel.IsLoaded()) m_panel.Unload();
        m_panelStatus.clear();
        m_panelSeconds = -1;
        return;
    }
    if (!m_panel.IsLoaded())
    {
        // The single-player combat area warning, its lines bound to these variables (build-hud.ps1).
        if (!m_panel.Load("Libs/UI/HUD_CoopDowned.gfx", eFD_Center, eFAF_Visible)) return;
        m_panel.SetVariable("_root.CoopTitle", SFlashVarValue(Wide(CoopText::Get("revive_title")).c_str()));
        m_panel.SetVariable("_root.CoopBody", SFlashVarValue(Wide(CoopText::Get("revive_wait")).c_str()));
        m_panel.Invoke("showWarning");
        m_panelStatus.clear();
        m_panelSeconds = -1;
    }
    string status;
    if (percent > 0)
    {
        string value;
        value.Format("%d", percent);
        status = CoopText::Format("revive_status_reviving", value.c_str());
    }
    else status = CoopText::Get("revive_status_bleeding");
    if (status != m_panelStatus)
    {
        m_panelStatus = status;
        m_panel.SetVariable("_root.CoopStatus", SFlashVarValue(Wide(status).c_str()));
    }
    if (seconds != m_panelSeconds)
    {
        m_panelSeconds = seconds;
        char value[16];
        snprintf(value, sizeof(value), "%d", max(seconds, 0));
        m_panel.Invoke("setCountdown", SFlashVarValue(value));
    }
}

void CCoopRevive::LogTestAnimation()
{
    // Every player's animation graph inputs as this client sees them, once a second.
    static const bool test = gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_revivetest") != nullptr;
    const float now = gEnv->pTimer->GetCurrTime();
    if (!test || now < m_testAnimNext) return;
    m_testAnimNext = now + 1.0f;
    IActorIteratorPtr actors = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
    while (IActor* next = actors->Next())
    {
        if (!next->IsPlayer()) continue;
        CPlayer* player = static_cast<CPlayer*>(next);
        char stance[64] = "", item[64] = "", signal[64] = "";
        if (IAnimationGraphState* graph = player->GetAnimationGraphState())
        {
            graph->GetInput(graph->GetInputId("Stance"), stance);
            graph->GetInput(graph->GetInputId("Item"), item);
            graph->GetInput(graph->GetInputId("Signal"), signal);
        }
        IItem* current = player->GetCurrentItem();
        const SPlayerStats* stats = static_cast<const SPlayerStats*>(player->GetActorStats());
        IPhysicalEntity* physics = player->GetEntity()->GetPhysics();
        CryLogAlways("[CrysisCoop] REVIVE anim t=%.1f player=%s local=%d health=%d downed=%d profile=%d physics=%d stance=%d graphStance=%s graphItem=%s signal=%s item=%s standing=%d",
            now, player->GetEntity()->GetName(), player->IsClient() ? 1 : 0, player->GetHealth(), Downed(player->GetEntityId()) ? 1 : 0,
            player->GetGameObject()->GetAspectProfile(eEA_Physics), physics ? int(physics->GetType()) : -1, int(player->GetStance()),
            stance, item, signal, current ? current->GetEntity()->GetClass()->GetName() : "none", stats && stats->isStandingUp ? 1 : 0);
    }
}
