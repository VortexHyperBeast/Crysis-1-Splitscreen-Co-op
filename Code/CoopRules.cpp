#include "StdAfx.h"
#include "SplitScreen.h"
#include "SplitLook.h"
#include "SplitTurret.h"
#include "SplitButtons.h"
#include "SplitPlayers.h"
#include "SplitChatGame.h"
#include "SplitTest.h"
#include "SplitCost.h"
#include "CoopPlayer.h"
#include "CoopRules.h"
#include "CoopEntityUpdate.h"
#include "CoopGrunt.h"
#include "CoopText.h"
#include "CoopGame.h"
#include "Game.h"
#include "Player.h"
#include "GameCVars.h"
#include "HUD/HUD.h"
#include "HUD/HUDRadar.h"
#include "Menus/FlashMenuObject.h"
#include "CoopMode.h"
#include "CoopCombat.h"
#include "WeaponSystem.h"
#include "Projectile.h"
#include <IItemSystem.h>
#include <ScriptHelpers.h>
#include <IGameTokens.h>
#include <IMusicSystem.h>
#include <IVehicleSystem.h>
#include <IWorldQuery.h>
#include <IViewSystem.h>
#include <ILevelSystem.h>
#include "IslandMoon.h"
#include "NanoSuit.h"
#include "Item.h"
#include "GameActions.h"
#include "IPlayerInput.h"

namespace
{
// One reliable value keeps completion and the displayed kill count coherent.
// The levels place one spawn and one checkpoint point per player.
constexpr int CoopSpawnCount = 4;
void BridgeCharacterGaps(IAnimSequence* sequence);
constexpr TSynchedKey MissionProgressKey = 32010;
constexpr TSynchedKey CheckpointKey = 32011;
constexpr TSynchedKey RetryKey = 32012;
constexpr TSynchedKey IslandStageKey = 32013;
constexpr TSynchedKey RallyPlayersKey = 32014;
constexpr TSynchedKey TimeOfDayPhaseKey = 32015;
constexpr TSynchedKey TimeOfDayValueKey = 32016;
constexpr TSynchedKey TimeOfDaySpeedKey = 32017;
constexpr TSynchedKey TimeOfDaySequenceKey = 32040;
constexpr TSynchedKey TimeOfDayStartKey = 32041;
constexpr TSynchedKey TimeOfDayEndKey = 32042;
constexpr TSynchedKey MoonSequenceKey = 32043;
constexpr TSynchedKey MoonLatitudeKey = 32044;
constexpr TSynchedKey MoonLongitudeKey = 32045;
// Players loaded and expected while the level's start holds them (loaded*16+expected).
constexpr TSynchedKey StartHoldKey = 32046;
// A use arrives a little after the client's interactor saw the entity in reach.
constexpr float UseReach = 4;
// How long F5 or Back is held to cast a skip vote while the players can still move; in a scene a press is enough.
constexpr float SkipHoldTime = 0.5f;
// What a scene's client graphs set through the Image:* nodes. A skipped scene
// leaves them where it was cut, with interpolations still running toward values
// its later moments would have reset.
const char* const SceneScreenParams[] = { "Dof_User_Active", "Dof_User_BlurAmount", "Dof_User_FocusDistance",
    "Dof_User_FocusRange", "FilterBlurring_Amount", "FilterRadialBlurring_Amount", "FilterRadialBlurring_Radius",
    "FilterRadialBlurring_ScreenPosX", "FilterRadialBlurring_ScreenPosY", "AlienInterference_Amount", "FilterGrain_Amount",
    "FilterSharpening_Amount", "Global_User_Brightness", "Global_User_Contrast", "Global_User_Saturation",
    "Global_User_ColorC", "Global_User_ColorM", "Global_User_ColorY", "Global_User_ColorK", "Global_User_ColorHue",
    "ScreenFrost_Amount", "ScreenCondensation_Amount", "RainDrops_Amount", "WaterDroplets_Amount", "WaterFlow_Amount" };
constexpr float SceneScreenRestoreTime = 3;

IEntity* EntityByGuid(const string& guid)
{
    return gEnv->pEntitySystem->GetEntity(gEnv->pEntitySystem->FindEntityByGuid(_strtoui64(guid.c_str(), nullptr, 16)));
}

// CrySystem runs physics synchronously at the start of CSystem::Update on a
// dedicated server or when sys_physics_CPU <= 0, instead of asynchronously on
// the physics thread as a client does.
bool SyncServerPhysics()
{
    if (!gEnv->bServer) return false;
    if (gEnv->pSystem->IsDedicated()) return true;
    ICVar* physicsCpu = gEnv->pConsole ? gEnv->pConsole->GetCVar("sys_physics_CPU") : nullptr;
    return physicsCpu && physicsCpu->GetIVal() <= 0;
}

void LinkPlayer(CActor& actor, IEntity* target, int index, int drawPlayer, bool keepTransform)
{
    if (target)
    {
        // Unlike LinkToVehicle, the single-player LinkToEntity does not change
        // the network physics profile. Its living snapshots would overwrite
        // the attachment with the old free-floating position on both peers.
        if (gEnv->bServer) actor.GetGameObject()->SetAspectProfile(eEA_Physics, eAP_Linked);
        actor.LinkToEntity(target->GetId());
        const int step = (index + 1) / 2;
        // An invisible cinematic player shares the source's exact view anchor.
        // Offsetting hidden teammates moves their cameras outside the posed body.
        const Vec3 offset = drawPlayer == -1 ? Vec3(ZERO) :
            Vec3((index % 2 ? 0.9f : -0.9f) * float(step), 0, 0.1f);
        actor.GetEntity()->SetLocalTM(Matrix34::Create(Vec3(1, 1, 1), Quat(IDENTITY), offset));
    }
    else
    {
        // Network detachment can reach the client before this ordered scene event.
        // Clear the link's animation/collider state even if its entity is already gone.
        actor.LinkToEntity(0, keepTransform);
        if (gEnv->bServer && actor.GetHealth() > 0) actor.GetGameObject()->SetAspectProfile(eEA_Physics, eAP_Alive);
    }
    if (actor.GetActorStats() && drawPlayer) actor.GetActorStats()->isHidden = drawPlayer == -1;
    const Vec3 pos = actor.GetEntity()->GetWorldPos();
    CryLogAlways("[CrysisCoop] FLOW player link channel=%u target=%s server=%d x=%.3f y=%.3f z=%.3f",
        actor.GetChannelId(), target ? target->GetName() : "none", gEnv->bServer ? 1 : 0, pos.x, pos.y, pos.z);
}
// The campaign's capacities from Player.lua; InstantAction replaces them with
// lower multiplayer ones that would cut the source's equipment pack.
const struct { const char* name; int capacity; } PlayerAmmo[] =
{
    {"bullet", 280}, {"fybullet", 300}, {"lightbullet", 200}, {"smgbullet", 350}, {"explosivegrenade", 10},
    {"flashbang", 10}, {"smokegrenade", 10}, {"empgrenade", 10}, {"scargrenade", 10}, {"rocket", 3},
    {"sniperbullet", 30}, {"tacbullet", 20}, {"tagbullet", 10}, {"gaussbullet", 20}, {"hurricanebullet", 500},
    {"incendiarybullet", 300}, {"shotgunshell", 40}, {"avexplosive", 3}, {"c4explosive", 4},
    {"claymoreexplosive", 3}, {"rubberbullet", 600}, {"tacgunprojectile", 5},
};
}

std::map<int, CCoopRules::SavedPlayer> CCoopRules::s_carried;

void CCoopRules::SendIntroAck(int stage, int status)
{
    IntroAckParams params;
    params.stage = stage;
    params.status = status;
    GetGameObject()->InvokeRMI(SvIntroAck(), params, eRMI_ToServer);
}

void CCoopRules::SendIntroState(int stage, CTimeValue startsAt, int channel, bool catchUp, bool skipped)
{
    IntroStateParams params;
    params.stage = stage;
    params.startsAt = startsAt;
    params.catchUp = catchUp;
    params.skipped = skipped;
    GetGameObject()->InvokeRMI(ClIntroState(), params,
        channel ? eRMI_ToClientChannel : eRMI_ToAllClients, channel);
}

int CCoopRules::BeginCutscene(const string& name)
{
    if (!gEnv->bServer || m_voteActive) return 0;
    ++m_voteId;
    m_voteActive = true;
    m_voteSkipped = false;
    m_voteChannels.clear();
    m_votePlayers.clear();
    m_voteAudience.clear();
    CryLogAlways("[CrysisCoop] SKIP begin id=%d name=%s", m_voteId, name.c_str());
    UpdateSkipVote();
    return m_voteId;
}

void CCoopRules::EndCutscene(int id)
{
    if (!gEnv->bServer || id != m_voteId || !m_voteActive) return;
    m_voteActive = false;
    PublishSkipVote();
}

void CCoopRules::PublishSkipVote()
{
    SkipVoteStateParams params;
    params.id = m_voteId;
    params.votes = int(m_voteChannels.size());
    params.eligible = int(m_votePlayers.size());
    params.active = m_voteActive;
    for (int channel : m_votePlayers)
        if (!m_voteChannels.count(channel))
            if (IActor* actor = GetActorByChannelId(channel))
            {
                const char* name = actor->GetEntity()->GetName();
                if (strnicmp(name, "Player", 6) || !isdigit(static_cast<unsigned char>(name[6]))) continue;
                if (!params.missing.empty()) params.missing += ", ";
                params.missing += name + 6;
            }
    for (int channel : m_voteAudience)
    {
        params.voted = m_voteChannels.count(channel) != 0;
        GetGameObject()->InvokeRMI(ClSkipVoteState(), params, eRMI_ToClientChannel, channel);
    }
}

void CCoopRules::UpdateSkipVote()
{
    if (gEnv->bServer)
    {
        if (!m_voteActive) return;
        std::set<int> players, audience;
        auto* framework = g_pGame->GetIGameFramework();
        IActorIteratorPtr actors = framework->GetIActorSystem()->CreateActorIterator();
        while (IActor* actor = actors->Next())
            if (actor->IsPlayer() && framework->GetNetChannel(actor->GetChannelId())) audience.insert(actor->GetChannelId());
        // Nobody waits for a player whose pad is off or unplugged; with the pad back they count again.
        for (int channel : audience) if (!m_voteAway.count(channel)) players.insert(channel);
        if (players != m_votePlayers || audience != m_voteAudience)
        {
            m_votePlayers = players;
            m_voteAudience = audience;
            for (auto it = m_voteChannels.begin(); it != m_voteChannels.end(); )
                if (!players.count(*it)) it = m_voteChannels.erase(it); else ++it;
            PublishSkipVote();
        }
        if (!m_voteSkipped && !players.empty() && m_voteChannels.size() == players.size())
        {
            m_voteSkipped = true;
            CryLogAlways("[CrysisCoop] SKIP accepted id=%d votes=%u eligible=%u serverTime=%.3f",
                m_voteId, unsigned(m_voteChannels.size()), unsigned(players.size()), framework->GetServerTime().GetSeconds());
        }
    }
    if (!gEnv->bServer && gEnv->bClient && g_pGame->GetIGameFramework()->GetClientActor())
    {
        const int input = SplitScreen::NoInput() ? 0 : 1;
        if (input != m_inputSent)
        {
            m_inputSent = input;
            SkipVoteParams params;
            params.input = input;
            GetGameObject()->InvokeRMI(SvSkipVote(), params, eRMI_ToServer);
        }
    }
    if (gEnv->bServer) {}
    else if (gEnv->bClient && SplitScreen::TakeSkipPress(m_voteActive))
    {
        CryLogAlways("[SplitScreen] SKIP pressed id=%d voted=%d", m_voteId, m_voted ? 1 : 0);
        m_skipHeldSince = -1;
        if (!m_voted) RequestSkipVote(m_voteId);
    }
    else if (gEnv->bClient && m_skipHeldSince >= 0)
    {
        // A held key, not a stray press, casts the vote. It stays: pressing again took it back on test147,
        // so players who pressed several times cancelled each other's votes.
        if (!m_voteActive || m_skipHeldId != m_voteId) m_skipHeldSince = -1;
        else if (gEnv->pTimer->GetCurrTime() - m_skipHeldSince >= SkipHoldTime)
        {
            m_skipHeldSince = -1;
            if (!m_voted) RequestSkipVote(m_voteId);
        }
    }
    if (!gEnv->bServer && m_skipTestRole && (m_voteId == 1 || gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_skipalltest")))
    {
        float elapsed = gEnv->pTimer->GetCurrTime() - m_voteStartedAt;
        if (gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_skipfalltest"))
        {
            const int stage = static_cast<CCoopGame*>(g_pGame)->Intro().Stage();
            if (stage != 4 && m_skipTestStep == 0) return;
            if (m_skipFallTestAt < 0) m_skipFallTestAt = gEnv->pTimer->GetCurrTime();
            elapsed = gEnv->pTimer->GetCurrTime() - m_skipFallTestAt;
        }
        const float delay = m_skipTestRole == 1 ? 2.0f : 8.0f;
        if (m_voteActive && m_skipTestStep == 0 && elapsed >= delay)
        {
            // Exercise the same input handler as the physical F5 key, held down.
            SInputEvent event;
            event.keyId = eKI_F5;
            event.state = eIS_Pressed;
            OnInputEvent(event);
            m_skipTestStep = 1;
        }
        else if (m_voteActive && m_skipTestRole == 1 && m_skipTestStep == 1 && elapsed >= delay + SkipHoldTime + 2)
        {
            RequestSkipVote(m_voteId);
            RequestSkipVote(m_voteId - 1);
            m_skipTestStep = 2;
        }
        else if (!m_voteActive && m_skipTestStep > 0 && m_skipTestStep < 3)
        {
            RequestSkipVote(m_voteId);
            m_skipTestStep = 3;
        }
    }
}

void CCoopRules::RequestSkipVote(int id, bool vote)
{
    SkipVoteParams params;
    params.id = id;
    params.vote = vote;
    GetGameObject()->InvokeRMI(SvSkipVote(), params, eRMI_ToServer);
}

bool CCoopRules::OnInputEvent(const SInputEvent& event)
{
    // Only watched: the use key keeps its own action (pickups, doors).
    if (gEnv->bClient && m_coop) m_revive.OnInputEvent(event);
    // F5, or Back on a pad (split-screen players may have no keyboard).
    if (!gEnv->bClient || (event.keyId != eKI_F5 && event.keyId != eKI_XI_Back)) return false;
    if (event.state == eIS_Released)
    {
        const bool held = m_skipHeldSince >= 0;
        m_skipHeldSince = -1;
        return held;
    }
    if (!m_voteActive || event.state != eIS_Pressed ||
        gEnv->pConsole->GetStatus() || (g_pGame->GetMenu() && g_pGame->GetMenu()->IsActive())) return false;
    if (SplitScreen::InSkipScene())
    {
        if (!m_voted) RequestSkipVote(m_voteId);
        return true;
    }
    // UpdateSkipVote acts once the key has been held; a press already held
    // when the scene began never started this.
    m_skipHeldSince = gEnv->pTimer->GetCurrTime();
    m_skipHeldId = m_voteId;
    return true;
}

void CCoopRules::ReceiveSkipVote(int channel, int id, bool vote)
{
    UpdateSkipVote();
    if (!m_voteActive || id != m_voteId || !m_votePlayers.count(channel) || (!vote && m_voteSkipped))
    {
        CryLogAlways("[CrysisCoop] SKIP rejected id=%d channel=%d reason=%s", id, channel,
            !m_voteActive ? "inactive" : id != m_voteId ? "stale" : !m_votePlayers.count(channel) ? "ineligible" : "decided");
        return;
    }
    if (!vote)
    {
        const bool removed = m_voteChannels.erase(channel) != 0;
        CryLogAlways("[CrysisCoop] SKIP withdrawn id=%d channel=%d removed=%d votes=%u eligible=%u", id, channel, removed ? 1 : 0,
            unsigned(m_voteChannels.size()), unsigned(m_votePlayers.size()));
        if (removed) PublishSkipVote();
        return;
    }
    const bool added = m_voteChannels.insert(channel).second;
    CryLogAlways("[CrysisCoop] SKIP %s id=%d channel=%d votes=%u eligible=%u serverTime=%.3f",
        added ? "vote" : "duplicate", id, channel, unsigned(m_voteChannels.size()), unsigned(m_votePlayers.size()),
        g_pGame->GetIGameFramework()->GetServerTime().GetSeconds());
    if (added) PublishSkipVote();
    UpdateSkipVote();
}

void CCoopRules::SendAnimationDone(EntityId actor, int count)
{
    UseEntityParams params;
    params.entity = actor;
    params.index = count;
    GetGameObject()->InvokeRMI(SvAnimationDone(), params, eRMI_ToServer);
}

void CCoopRules::SendMoveHoldDone(EntityId actor, int seq)
{
    UseEntityParams params;
    params.entity = actor;
    params.index = kMoveHoldDoneOffset + seq;
    GetGameObject()->InvokeRMI(SvAnimationDone(), params, eRMI_ToServer);
}

void CCoopRules::SendVehicleTransDone(EntityId actor, int seq)
{
    UseEntityParams params;
    params.entity = actor;
    params.index = kVehicleTransDoneOffset + seq;
    GetGameObject()->InvokeRMI(SvAnimationDone(), params, eRMI_ToServer);
}

void CCoopRules::SendVehicleTransition(EntityId actor, EntityId vehicle, uint8 seat, uint8 mode, uint8 seq)
{
    IEntity* actorEnt = gEnv->pEntitySystem->GetEntity(actor);
    IEntity* vehEnt = gEnv->pEntitySystem->GetEntity(vehicle);
    if (!actorEnt) return;
    FlowEventParams params;
    params.kind = eFlow_VehicleTransition;
    params.text.Format("%llx|%s", actorEnt->GetGuid(), actorEnt->GetName());
    params.arg.Format("%llx|%s|%u|%u|%u", vehEnt ? vehEnt->GetGuid() : 0ULL,
        vehEnt ? vehEnt->GetName() : "", unsigned(seat), unsigned(mode), unsigned(seq));
    GetGameObject()->InvokeRMI(ClFlowEvent(), params, eRMI_ToAllClients);
}

bool CCoopRules::AnimationDone(EntityId actor, int count) const
{
    const auto done = m_animationsDone.find(actor);
    return done != m_animationsDone.end() && done->second == count;
}

bool CCoopRules::MoveHoldDone(EntityId actor, int seq) const
{
    const auto done = m_moveHoldsDone.find(actor);
    return done != m_moveHoldsDone.end() && done->second == seq;
}

bool CCoopRules::VehicleTransDone(EntityId actor, int seq) const
{
    const auto done = m_vehicleTransDone.find(actor);
    return done != m_vehicleTransDone.end() && done->second == seq;
}

// The first client to finish the clip ends it for everyone.
IMPLEMENT_RMI(CCoopRules, SvAnimationDone)
{
    if (gEnv->pEntitySystem->GetEntity(params.entity))
    {
        if (params.index >= kVehicleTransDoneOffset)
            m_vehicleTransDone[params.entity] = params.index - kVehicleTransDoneOffset;
        else if (params.index >= kMoveHoldDoneOffset)
            m_moveHoldsDone[params.entity] = params.index - kMoveHoldDoneOffset;
        else
            m_animationsDone[params.entity] = params.index;
    }
    return true;
}

void CCoopRules::SendRocketImpact(EntityId rocket, EntityId target, const Vec3& pos, const Vec3& normal)
{
    RocketImpactParams params;
    params.rocket = rocket;
    params.target = target;
    params.pos = pos;
    params.normal = normal;
    GetGameObject()->InvokeRMI(SvRocketImpact(), params, eRMI_ToServer);
}

// The rocket must still fly, be the sender's, and be near the point; the point must be
// on the target as drawn (within its reach of the entity).
IMPLEMENT_RMI(CCoopRules, SvRocketImpact)
{
    const int channel = g_pGame->GetIGameFramework()->GetGameChannelId(pNetChannel);
    CActor* actor = GetActorByChannelId(channel);
    CWeaponSystem* weapons = g_pGame->GetWeaponSystem();
    CProjectile* rocket = weapons->GetProjectile(params.rocket);
    // A predicted rocket's client id may not name the server's copy: take the sender's
    // nearest one that is still flying.
    if (!rocket && actor)
    {
        SProjectileQuery query;
        query.box = AABB(params.pos - Vec3(60.0f), params.pos + Vec3(60.0f));
        float best = FLT_MAX;
        for (int i = 0, count = weapons->QueryProjectiles(query); i < count; ++i)
        {
            CProjectile* candidate = weapons->GetProjectile(query.pResults[i]->GetId());
            const float distance = query.pResults[i]->GetWorldPos().GetSquaredDistance(params.pos);
            if (candidate && candidate->GetOwnerId() == actor->GetEntityId() && distance < best) { best = distance; rocket = candidate; }
        }
    }
    IEntity* target = gEnv->pEntitySystem->GetEntity(params.target);
    float lag = -1, reach = -1;
    if (rocket) lag = rocket->GetEntity()->GetWorldPos().GetDistance(params.pos);
    if (target)
    {
        AABB bounds;
        target->GetLocalBounds(bounds);
        reach = target->GetWorldPos().GetDistance(params.pos) - bounds.GetRadius();
    }
    const bool valid = actor && rocket && target && rocket->GetOwnerId() == actor->GetEntityId() && !target->IsHidden() &&
        CoopCombat::HasUnanimatedCollider(target) && params.pos.IsValid() && lag >= 0 && lag < 60 && reach < 10;
    if (valid)
    {
        const Vec3 normal = params.normal.IsValid() && !params.normal.IsZero() ? params.normal.GetNormalized() : Vec3(0, 0, 1);
        rocket->Explode(true, true, params.pos, normal, Vec3(ZERO), params.target);
    }
    return true;
}

void CCoopRules::SendLobbyReady(bool ready)
{
    LobbyReadyParams params;
    params.ready = ready;
    GetGameObject()->InvokeRMI(SvLobbyReady(), params, eRMI_ToServer);
}

void CCoopRules::SendLobbyState(int channel, const string& start, const string& players, int self, bool done)
{
    LobbyStateParams params;
    params.start = start;
    params.players = players;
    params.self = self;
    params.done = done;
    GetGameObject()->InvokeRMI(ClLobbyState(), params, eRMI_ToClientChannel, channel);
}

IMPLEMENT_RMI(CCoopRules, SvLobbyReady)
{
    m_lobby.OnReady(g_pGame->GetIGameFramework()->GetGameChannelId(pNetChannel), params.ready);
    return true;
}

void CCoopRules::CinematicViewParams::SerializeWith(TSerialize ser)
{
    uint8 count = uint8(visible.size());
    ser.Value("count", count, 'ui8');
    if (ser.IsReading()) visible.resize(count);
    for (uint8 i = 0; i < count; ++i)
    {
        uint32 low = uint32(visible[i]), high = uint32(visible[i] >> 32);
        ser.Value("low", low);
        ser.Value("high", high);
        if (ser.IsReading()) visible[i] = EntityGUID(low) | (EntityGUID(high) << 32);
    }
}

IMPLEMENT_RMI(CCoopRules, SvCinematicView)
{
    if (!m_coop || !Campaign() || params.visible.size() > 64) return true;
    const int channel = g_pGame->GetIGameFramework()->GetGameChannelId(pNetChannel);
    CActor* actor = GetActorByChannelId(channel);
    if (!actor || actor->GetHealth() <= 0 || actor->GetSpectatorMode()) return true;
    const float now = gEnv->pTimer->GetCurrTime();
    auto found = m_cinematicViews.find(channel);
    if (found != m_cinematicViews.end() && now - found->second.time < 0.10f) return true;
    CinematicViewReport& report = m_cinematicViews[channel];
    report.time = now;
    report.actor = actor->GetEntityId();
    report.visible.clear();
    for (EntityGUID guid : params.visible)
    {
        IEntity* target = gEnv->pEntitySystem->GetEntity(gEnv->pEntitySystem->FindEntityByGuid(guid));
        IScriptTable* script = target ? target->GetScriptTable() : nullptr;
        bool enabled = false;
        SmartScriptTable properties;
        float minDist = 0, maxDist = 0;
        if (!target || strcmp(target->GetClass()->GetName(), "CinematicTrigger") != 0 || !script ||
            !script->GetValue("coopEnabled", enabled) || !enabled || !script->GetValue("Properties", properties) ||
            !properties->GetValue("fMinDistance", minDist) || !properties->GetValue("fMaxDistance", maxDist)) continue;
        const float distance = (target->GetWorldPos() - actor->GetEntity()->GetWorldPos()).GetLength();
        if (distance + 4.0f < minDist || distance > maxDist + 4.0f) continue;
        report.visible.insert(guid);
    }
    return true;
}

void CCoopRules::UpdateCinematicViews()
{
    if (!Campaign()) return;
    const float now = gEnv->pTimer->GetCurrTime();
    ILevel* level = g_pGame->GetIGameFramework()->GetILevelSystem()->GetCurrentLevel();
    if (!level) return;
    const string levelName = level->GetLevelInfo()->GetName();
    if (levelName != m_cinematicLevel || now < m_lastCinematicView)
    {
        m_cinematicLevel = levelName;
        m_cinematicViews.clear();
        m_nextCinematicView = m_cinematicSearch = 0;
    }
    m_lastCinematicView = now;
    if (now < m_nextCinematicView) return;
    m_nextCinematicView = now + 0.25f;
    const SplitCost::Scope cost(SplitCost::P_Views);
    // Few levels have any, and they stand in the level from its start: looked for among all the thousands of entities every 2 seconds
    // only (test179: a third of what our rules cost a window), asked four times a second.
    if (m_cinematicSearch <= now)
    {
        m_cinematicSearch = now + 2;
        m_cinematics.clear();
        IEntityClass* const cinematic = gEnv->pEntitySystem->GetClassRegistry()->FindClass("CinematicTrigger");
        for (IEntityItPtr all = gEnv->pEntitySystem->GetEntityIterator(); cinematic && !all->IsEnd();)
            if (IEntity* entity = all->Next())
                if (entity->GetClass() == cinematic && entity->GetGuid()) m_cinematics.push_back(entity->GetId());
    }
    if (gEnv->bClient)
    {
        auto* actor = static_cast<CActor*>(g_pGame->GetIGameFramework()->GetClientActor());
        CinematicViewParams params;
        if (actor && actor->GetHealth() > 0 && !actor->GetSpectatorMode())
        {
            for (size_t i = 0; i < m_cinematics.size() && params.visible.size() < 64; ++i)
            {
                IEntity* entity = gEnv->pEntitySystem->GetEntity(m_cinematics[i]);
                if (!entity) continue;
                IScriptTable* script = entity->GetScriptTable();
                if (!script) continue;
                bool passed = true;
                for (const char* test : { "IsInRange", "IsVisible", "CheckZoom" })
                {
                    bool result = false;
                    if (!gEnv->pScriptSystem->BeginCall(script, test)) { passed = false; break; }
                    gEnv->pScriptSystem->PushFuncParam(script);
                    if (!gEnv->pScriptSystem->EndCall(result) || !result) { passed = false; break; }
                }
                if (passed) params.visible.push_back(entity->GetGuid());
            }
        }
        GetGameObject()->InvokeRMI(SvCinematicView(), params, eRMI_ToServer);
    }
    if (gEnv->bServer)
    {
        for (auto entry = m_cinematicViews.begin(); entry != m_cinematicViews.end(); )
        {
            CActor* actor = GetActorByChannelId(entry->first);
            if (!actor || actor->GetEntityId() != entry->second.actor || now < entry->second.time ||
                now - entry->second.time >= 0.8f)
                entry = m_cinematicViews.erase(entry);
            else
                ++entry;
        }
        for (EntityId id : m_cinematics)
        {
            IEntity* entity = gEnv->pEntitySystem->GetEntity(id);
            if (!entity) continue;
            IScriptTable* script = entity->GetScriptTable();
            if (!script) continue;
            bool visible = false;
            bool enabled = false;
            script->GetValue("coopEnabled", enabled);
            if (!enabled)
                for (auto& entry : m_cinematicViews) entry.second.visible.erase(entity->GetGuid());
            for (const auto& entry : m_cinematicViews)
            {
                CActor* actor = GetActorByChannelId(entry.first);
                if (actor && actor->GetHealth() > 0 && !actor->GetSpectatorMode() && now - entry.second.time < 0.8f &&
                    entry.second.visible.count(entity->GetGuid())) { visible = true; break; }
            }
            bool previous = false;
            script->GetValue("coopVisible", previous);
            if (visible != previous)
                CryLogAlways("[CrysisCoop] CINEMATIC view entity=%s visible=%d", entity->GetName(), visible ? 1 : 0);
            script->SetValue("coopVisible", visible);
        }
    }
}

IMPLEMENT_RMI(CCoopRules, ClLobbyState)
{
    m_lobby.OnState(params.start, params.players, params.self, params.done);
    return true;
}

IMPLEMENT_RMI(CCoopRules, SvSkipVote)
{
    const int channel = g_pGame->GetIGameFramework()->GetGameChannelId(pNetChannel);
    if (params.input == 0) m_voteAway.insert(channel);
    else m_voteAway.erase(channel);   // a vote needs a pad too
    if (params.input >= 0)
    {
        CryLogAlways("[SplitScreen] SKIP channel=%d %s", channel, params.input ? "can vote" : "has no pad: does not count");
        UpdateSkipVote();
        return true;
    }
    ReceiveSkipVote(channel, params.id, params.vote);
    return true;
}

IMPLEMENT_RMI(CCoopRules, ClSkipVoteState)
{
    if (params.id < m_voteId) return true;
    if (params.id != m_voteId) { m_voteStartedAt = gEnv->pTimer->GetCurrTime(); m_skipTestStep = 0; }
    m_voteId = params.id;
    m_voteActive = params.active;
    m_voteCount = params.votes;
    m_voteEligible = params.eligible;
    m_voted = params.voted;
    m_voteMissing = params.missing;
    CryLogAlways("[CrysisCoop] SKIP state id=%d active=%d votes=%d eligible=%d voted=%d",
        params.id, params.active ? 1 : 0, params.votes, params.eligible, params.voted ? 1 : 0);
    return true;
}

void CCoopRules::DrawCutsceneVote()
{
    if (m_voteActive) SplitScreen::NoteSkipVote();
    if (!m_voteActive || !gEnv->pRenderer) return;
    // Draw2dLabel has letters of a fixed number of pixels: tiny at 4K.
    CSplitMenu& menu = static_cast<CCoopGame*>(g_pGame)->SplitMenu();
    // The bottom left corner, below the subtitles (they stand at 80% of the height);
    // above the radar in the scenes that keep the HUD.
    CHUD* hud = g_pGame->GetHUD();
    const bool scene = SplitScreen::CinemaOn() || static_cast<CCoopGame*>(g_pGame)->Intro().BlocksGameplay() ||
        g_pGame->GetIGameFramework()->GetIViewSystem()->IsPlayingCutScene();
    const float y = !scene && hud && g_pGameCVars->cl_hud > 0 && !hud->IsInCinematic() ? 425.0f : 560.0f;
    string text;
    if (m_skipHeldSince >= 0)
    {
        const float held = min(1.0f, (gEnv->pTimer->GetCurrTime() - m_skipHeldSince) / SkipHoldTime);
        text.Format("Voting to skip... %d%%", int(held * 100));
        menu.DrawLeft(y, text.c_str(), 15);
        return;
    }
    const bool press = SplitScreen::InSkipScene();
    // One view for all players, so it names those who still have to press.
    if (m_voteCount > 0 && !m_voteMissing.empty())
    {
        string missing;
        for (const char* c = m_voteMissing.c_str(); *c; ++c)
            if (*c >= '1' && *c <= '4') { if (!missing.empty()) missing += ", "; missing += SplitScreen::PlayerName(*c - '0'); }
        text.Format("Skip: %d/%d - waiting for %s (%s)", m_voteCount, m_voteEligible, missing.c_str(), SplitButtons::Hint(press ? "{B} / {START} / {BACK}" : "hold {BACK} / F5").text);
    }
    else text.Format(SplitButtons::Hint(press ? "Press {B} / {START} / {BACK} (F5) to skip (%d/%d)" : "Hold {BACK} / F5 to vote skip (%d/%d)"), m_voteCount, m_voteEligible);
    menu.DrawLeft(y, text.c_str(), 15);
}

namespace
{
bool HudDrawn(CHUD* hud)
{
    return hud->IsVisible() && !g_pGame->GetIGameFramework()->GetIViewSystem()->IsPlayingCutScene();
}
}

void CCoopRules::BreakHud()
{
    CHUD* hud = g_pGame->GetHUD();
    if (!hud) return;
    hud->BreakHUD(1);
    m_hudIsBroken = true;
    const bool shown = HudDrawn(hud);
    m_hudBreakFrames = shown ? -1 : 0;
    CryLogAlways("[CrysisCoop] HUD break visible=%d", shown ? 1 : 0);
}

void CCoopRules::RebootHud()
{
    m_hudBreakFrames = -1;
    m_hudIsBroken = false;
    m_hudRebreakAt = -1;
    if (CHUD* hud = g_pGame->GetHUD()) hud->ShowBootSequence();
}

// Onslaught tanks: where each is, how it moves and who drives it (server and client logs side by side).
void CCoopRules::LogTankState(const char* side)
{
    for (const char* name : { "AB1_player_start_tank", "CoopTeamVehicle2", "US_tank_close_5", "US_tank_close_6" })
    {
        IEntity* tank = gEnv->pEntitySystem->FindEntityByName(name);
        IVehicle* vehicle = tank ? g_pGame->GetIGameFramework()->GetIVehicleSystem()->GetVehicle(tank->GetId()) : nullptr;
        if (!vehicle) continue;
        IPhysicalEntity* body = tank->GetPhysics();
        pe_status_dynamics dynamics;
        pe_status_pos position;
        pe_status_awake awake;
        pe_params_flags flags;
        const bool haveDynamics = body && body->GetStatus(&dynamics);
        const bool havePos = body && body->GetStatus(&position);
        const int isAwake = body ? body->GetStatus(&awake) : -1;
        const bool haveFlags = body && body->GetParams(&flags);
        IVehicleMovement* movement = vehicle->GetMovement();
        IVehicleSeat* seat = vehicle->GetSeatById(1);
        const Vec3 pos = tank->GetWorldPos();
        const Vec3 front = tank->GetWorldRotation().GetColumn1();
        CryLogAlways("[CrysisCoop] TANKCHECK %s %s physics=%d hidden=%d driver=%u powered=%d contacts=%d pos=%.1f,%.1f,%.1f heading=%.2f,%.2f speed=%.2f "
            "angular=%.2f phys=%.1f,%.1f,%.1f awake=%d flags=0x%x mass=%.0f damage=%.2f",
            side, name, body ? 1 : 0, tank->IsHidden() ? 1 : 0, seat ? unsigned(seat->GetPassenger()) : 0u, movement && movement->IsPowered() ? 1 : 0,
            movement ? movement->GetWheelContacts() : -1, pos.x, pos.y, pos.z, front.x, front.y,
            haveDynamics ? dynamics.v.GetLength() : -1.0f, haveDynamics ? dynamics.w.GetLength() : -1.0f,
            havePos ? position.pos.x : 0.0f, havePos ? position.pos.y : 0.0f, havePos ? position.pos.z : 0.0f,
            isAwake, haveFlags ? unsigned(flags.flags) : 0u, haveDynamics ? dynamics.mass : -1.0f, vehicle->GetDamageRatio());
    }
}

// Remote players' health is not replicated to every window: the server publishes it for the teammate tags.
void CCoopRules::UpdateHealthSync()
{
    static float s_next = 0;
    const float t = SplitScreen::Seconds();
    if (t < s_next) return;
    s_next = t + 0.25f;
    auto* storage = g_pGame->GetServerSynchedStorage();
    IActorSystem* actors = g_pGame->GetIGameFramework()->GetIActorSystem();
    if (!storage || !actors) return;
    static float s_logged = 0;
    const bool logNow = t - s_logged > 10;
    if (logNow) s_logged = t;
    // Onslaught's two player tanks: is the reserve one able to drive, and does it differ from the front one?
    if (logNow && CoopMode::Tank()) LogTankState("server");
    // Rescue's graveyard (Objective_11 counts 4 of the NK_Suit_* grunts dying): their state, every 10 s.
    if (logNow && CoopMode::Rescue())
    {
        int total = 0, hidden = 0, dead = 0, alive = 0;
        IEntityIt* entities = gEnv->pEntitySystem->GetEntityIterator();
        while (IEntity* entity = entities->Next())
        {
            if (strncmp(entity->GetName(), "NK_Suit_", 8) != 0) continue;
            ++total;
            IActor* grunt = actors->GetActor(entity->GetId());
            if (grunt && grunt->GetHealth() <= 0) ++dead;
            else if (entity->IsHidden()) ++hidden;
            else ++alive;
        }
        CryLogAlways("[CrysisCoop] RESCUE graveyard NK_Suit total=%d alive=%d hidden=%d dead=%d", total, alive, hidden, dead);
    }
    IActorIteratorPtr it = actors->CreateActorIterator();
    while (IActor* actor = it->Next())
    {
        if (!actor->IsPlayer()) continue;
        int old = -1;
        const int now = int(actor->GetHealth());
        if (!storage->GetEntityValue(actor->GetEntityId(), 32090, old) || old != now)
            storage->SetEntityValue(actor->GetEntityId(), 32090, now);
        if (logNow) CryLogAlways("[CrysisCoop] HEALTHSYNC server publishes %s=%d (stored %d)", actor->GetEntity()->GetName(), now, old);
    }
}

void CCoopRules::UpdateVehicleSweep()
{
    const float now = gEnv->pTimer->GetCurrTime();
    if (now < m_nextVehicleSweep && m_nextVehicleSweep - now < 2) return;
    m_nextVehicleSweep = now + 1;
    const SplitCost::Scope cost(SplitCost::P_Vehicles);
    IVehicleSystem* vehicles = g_pGame->GetIGameFramework()->GetIVehicleSystem();
    IEntityItPtr entities = gEnv->pEntitySystem->GetEntityIterator();
    while (vehicles && !entities->IsEnd())
    {
        IEntity* entity = entities->Next();
        IVehicle* vehicle = entity ? vehicles->GetVehicle(entity->GetId()) : nullptr;
        if (!vehicle) continue;
        if (gEnv->bServer)
        {
            bool locked = vehicle->GetSeatCount() > 0;
            for (int id = 1; locked && id <= int(vehicle->GetSeatCount()); ++id)
                if (IVehicleSeat* seat = vehicle->GetSeatById(TVehicleSeatId(id))) locked = seat->IsLocked();
            const string name = entity->GetName();
            auto sent = m_lockedVehicles.find(name);
            if (locked && (sent == m_lockedVehicles.end() || now >= sent->second || sent->second - now > 10))
            {
                m_lockedVehicles[name] = now + 10;
                SendFlowEvent(eFlow_VehiclePrompt, name, "1");
            }
            else if (!locked && sent != m_lockedVehicles.end())
            {
                m_lockedVehicles.erase(sent);
                SendFlowEvent(eFlow_VehiclePrompt, name, "0");
            }
        }
        if (!gEnv->bClient) continue;
        // Hiding a vehicle leaves its mounted gun floating on clients.
        const bool hidden = entity->IsHidden();
        for (int i = 0; i < entity->GetChildCount(); ++i)
        {
            IEntity* child = entity->GetChild(i);
            if (!child || g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(child->GetId())) continue;
            auto* proxy = static_cast<IEntityRenderProxy*>(child->GetProxy(ENTITY_PROXY_RENDER));
            IRenderNode* node = proxy ? proxy->GetRenderNode() : nullptr;
            if (!node) continue;
            if (hidden && (!(node->GetRndFlags() & ERF_HIDDEN)))
            {
                node->SetRndFlags(ERF_HIDDEN, true);
                m_hiddenMounts.insert(child->GetId());
                CryLogAlways("[CrysisCoop] mount hidden with its vehicle: %s", child->GetName());
            }
            else if (!hidden && m_hiddenMounts.erase(child->GetId())) node->SetRndFlags(ERF_HIDDEN, false);
        }
    }
}

void CCoopRules::UpdateHudBreak()
{
    // The respawn rebuilds the HUD whole; break it again while the level still has it broken.
    if (IActor* local = g_pGame->GetIGameFramework()->GetClientActor())
    {
        const float now = gEnv->pTimer->GetCurrTime();
        if (local->GetHealth() <= 0)
        {
            m_localWasDead = true;
            // The objectives map takes the fire button; fire on a dead player's pad closes it,
            // so the next pull respawns as the screen says.
            if (SplitScreen::Enabled() && m_hud && m_hud->IsPDAActive() && (SplitScreen::PadFire() || SplitScreen::KbmFire()))
            {
                m_hud->ShowPDA(false);
                CryLogAlways("[SplitScreen] map closed by fire while dead");
            }
        }
        else if (m_localWasDead)
        {
            m_localWasDead = false;
            if (m_hudIsBroken) m_hudRebreakAt = now + 1.5f;
            // A fade-out left on screen (a death trigger's fade, which single player ended by
            // loading a save) would leave the respawned player in front of a blank screen.
            if (m_fade.active && m_fade.to.a > 0)
            {
                m_fade.active = false;
                CryLogAlways("[CrysisCoop] FLOW fade cleared after respawn");
            }
        }
        if (m_hudRebreakAt >= 0 && now >= m_hudRebreakAt)
        {
            m_hudRebreakAt = -1;
            if (m_hudIsBroken)
            {
                CryLogAlways("[CrysisCoop] HUD break again after respawn");
                BreakHud();
            }
        }
    }
    CHUD* hud = g_pGame->GetHUD();
    if (m_hudBreakFrames < 0 || !hud) return;
    if (!HudDrawn(hud)) { m_hudBreakFrames = 0; return; }
    // Its animations take a couple of frames to come up after it shows.
    if (++m_hudBreakFrames < 3) return;
    m_hudBreakFrames = -1;
    hud->BreakHUD(1);
    CryLogAlways("[CrysisCoop] HUD break applied once shown");
}

void CCoopRules::SaveSceneScreen(const string& scene)
{
    if (!gEnv->bClient || !gEnv->p3DEngine) return;
    // A new scene's graph sets its own effects from here on.
    m_sceneScreenUntil = -1;
    m_sceneScreenWatchUntil = -1;
    std::vector<float>& values = m_sceneScreens[scene];
    values.resize(sizeof(SceneScreenParams) / sizeof(SceneScreenParams[0]));
    for (size_t i = 0; i < values.size(); ++i)
        gEnv->p3DEngine->GetPostEffectParam(SceneScreenParams[i], values[i]);
}

void CCoopRules::RestoreSceneScreen(const string& scene)
{
    if (!gEnv->bClient) return;
    auto saved = m_sceneScreens.find(scene);
    if (saved != m_sceneScreens.end())
    {
        m_sceneScreenRestore = saved->second;
        m_sceneScreens.erase(saved);
        m_sceneScreenUntil = gEnv->pTimer->GetCurrTime() + SceneScreenRestoreTime;
        m_sceneScreenWatch = m_sceneScreenRestore;
        m_sceneScreenWatchUntil = gEnv->pTimer->GetCurrTime() + 120.0f;
        UpdateSceneScreen();
    }
    if (IView* view = g_pGame->GetIGameFramework()->GetIViewSystem()->GetActiveView()) view->ResetShaking();
    float blur = 0, radial = 0, dof = 0;
    if (gEnv->p3DEngine)
    {
        gEnv->p3DEngine->GetPostEffectParam("FilterBlurring_Amount", blur);
        gEnv->p3DEngine->GetPostEffectParam("FilterRadialBlurring_Amount", radial);
        gEnv->p3DEngine->GetPostEffectParam("Dof_User_Active", dof);
    }
    CryLogAlways("[CrysisCoop] SCENE screen restored scene=%s saved=%d blur=%.3f radial=%.3f dof=%.3f",
        scene.c_str(), m_sceneScreenUntil >= 0 ? 1 : 0, blur, radial, dof);
}

void CCoopRules::UpdateSceneScreen()
{
    // For two minutes after a skip, a blur much stronger than the scene started with is the
    // scene's, left on by its flushed events: put it back. A new scene ends the watch.
    if (m_sceneScreenWatchUntil >= 0 && gEnv->p3DEngine)
    {
        const float now = gEnv->pTimer->GetCurrTime();
        if (now > m_sceneScreenWatchUntil) { m_sceneScreenWatchUntil = -1; m_sceneScreenWatch.clear(); }
        else if (m_sceneScreenUntil < 0)
        {
            // "FilterBlurring_Amount" and "FilterRadialBlurring_Amount": entries 4 and 5.
            for (size_t i : { size_t(4), size_t(5) })
            {
                if (i >= m_sceneScreenWatch.size()) break;
                float live = 0;
                gEnv->p3DEngine->GetPostEffectParam(SceneScreenParams[i], live);
                if (live > m_sceneScreenWatch[i] + 0.3f)
                {
                    gEnv->p3DEngine->SetPostEffectParam(SceneScreenParams[i], m_sceneScreenWatch[i]);
                    if (now >= m_sceneScreenWatchLog)
                    {
                        m_sceneScreenWatchLog = now + 5.0f;
                        CryLogAlways("[CrysisCoop] SCENE stuck %s=%.3f cleared (saved %.3f)", SceneScreenParams[i], live, m_sceneScreenWatch[i]);
                    }
                }
            }
        }
    }
    if (m_sceneScreenUntil < 0 || !gEnv->p3DEngine) return;
    if (gEnv->pTimer->GetCurrTime() > m_sceneScreenUntil)
    {
        m_sceneScreenUntil = -1;
        m_sceneScreenRestore.clear();
        return;
    }
    for (size_t i = 0; i < m_sceneScreenRestore.size(); ++i)
        gEnv->p3DEngine->SetPostEffectParam(SceneScreenParams[i], m_sceneScreenRestore[i]);
}

void CCoopRules::SendFlowEvent(EFlowEvent kind, const string& text, const string& arg, int channel)
{
    if (kind == eFlow_SuitMode)
    {
        if (text == "Add" || text == "Remove") m_suitState["a" + arg] = { text, arg };
        else if (text == "SetDefect" || text == "Repair") m_suitState["d" + arg] = { text, arg };
        else if (text == "CloakLevel") m_suitState["c"] = { text, arg };
    }
    if (!channel && kind == eFlow_Material) m_materials[text] = arg;
    if (!channel && kind == eFlow_MusicLogic)
    {
        // Set values and on/off replace what they said before; Add values count up and only make sense at their moment.
        const bool run = text == "Start" || text == "Stop";
        if (run || !strncmp(text.c_str(), "Set", 3))
        {
            for (auto it = m_musicLogic.begin(); it != m_musicLogic.end(); )
                if (it->first == text || (run && (it->first == "Start" || it->first == "Stop"))) it = m_musicLogic.erase(it); else ++it;
            m_musicLogic.push_back({ text, arg });
        }
    }
    if (kind == eFlow_SequenceStart) m_sequenceStarts[text] = arg;
    else if (kind == eFlow_SequenceStop) m_sequenceStarts.erase(text);
    else if (kind == eFlow_Progress)
    {
        if (text == "Show") m_flowProgressShow = arg;
        else
        {
            m_flowProgressValue = text;
            if (atoi(text.c_str()) < 0) m_flowProgressShow.clear();
        }
    }
    FlowEventParams params;
    params.kind = kind;
    params.text = text;
    params.arg = arg;
    if (channel) GetGameObject()->InvokeRMI(ClFlowEvent(), params, eRMI_ToClientChannel, channel);
    else GetGameObject()->InvokeRMI(ClFlowEvent(), params, eRMI_ToAllClients);
}

string CCoopRules::EntityEventArg(const string& event, const TFlowInputData& value)
{
    // Entity ids differ between peers: an entity travels as its GUID.
    string text;
    const int type = value.GetType();
    if (type == eFDT_EntityId)
    {
        EntityId id = 0;
        value.GetValueWithConversion(id);
        IEntity* entity = id ? gEnv->pEntitySystem->GetEntity(id) : nullptr;
        if (entity) text.Format("%llx", entity->GetGuid());
    }
    else if (type != eFDT_Void)
        value.GetValueWithConversion(text);
    string arg;
    arg.Format("%s\x1f%d\x1f%s", event.c_str(), type, text.c_str());
    return arg;
}

namespace
{
// The value as the server's port held it, in its own flow type.
TFlowInputData EntityEventValue(int type, const string& text)
{
    switch (type)
    {
    case eFDT_Int: return TFlowInputData(atoi(text.c_str()));
    case eFDT_Float: return TFlowInputData(float(atof(text.c_str())));
    case eFDT_Bool: { bool value = false; SFlowSystemConversion<string, bool>::ConvertValue(text, value); return TFlowInputData(value); }
    case eFDT_Vec3: { Vec3 value(ZERO); SFlowSystemConversion<string, Vec3>::ConvertValue(text, value); return TFlowInputData(value); }
    case eFDT_String: return TFlowInputData(text);
    case eFDT_EntityId:
    {
        IEntity* entity = text.empty() ? nullptr : EntityByGuid(text);
        return TFlowInputData(EntityId(entity ? entity->GetId() : 0));
    }
    default: return TFlowInputData(SFlowSystemVoid());
    }
}

void CallEntityEvent(IEntityScriptProxy& script, const string& event, int eventType, int valueType, const string& text)
{
    // An entity node converts what reaches its port to the port's type (a void trigger
    // becomes false, 0 or an empty string), then calls the event with it.
    const TFlowInputData value = EntityEventValue(valueType, text);
    switch (eventType)
    {
    case IEntityClass::EVT_INT:
    case IEntityClass::EVT_FLOAT:
    {
        float number = 0;
        value.GetValueWithConversion(number);
        script.CallEvent(event.c_str(), number);
        break;
    }
    case IEntityClass::EVT_BOOL:
    {
        bool flag = false;
        value.GetValueWithConversion(flag);
        script.CallEvent(event.c_str(), flag);
        break;
    }
    case IEntityClass::EVT_VECTOR:
    {
        Vec3 vector(ZERO);
        value.GetValueWithConversion(vector);
        script.CallEvent(event.c_str(), vector);
        break;
    }
    case IEntityClass::EVT_ENTITY:
    {
        EntityId id = 0;
        value.GetValueWithConversion(id);
        script.CallEvent(event.c_str(), id);
        break;
    }
    case IEntityClass::EVT_STRING:
    {
        string str;
        value.GetValueWithConversion(str);
        script.CallEvent(event.c_str(), str.c_str());
        break;
    }
    default:
        script.CallEvent(event.c_str());
        break;
    }
}
}

IMaterial* CCoopRules::MaterialParamTarget(IEntity* entity, int slot, int subMaterial)
{
    // As Entity:MaterialParam finds it: the slot's render material, then its sub-material.
    IEntityRenderProxy* render = entity ? static_cast<IEntityRenderProxy*>(entity->GetProxy(ENTITY_PROXY_RENDER)) : nullptr;
    IMaterial* material = render ? render->GetRenderMaterial(slot) : nullptr;
    return material ? material->GetSafeSubMtl(subMaterial) : nullptr;
}

namespace
{
string MaterialParamKey(IEntity* entity, int slot, int subMaterial, const string& param, bool color)
{
    string key;
    key.Format("%llx|%d|%d|%c|%s", entity->GetGuid(), slot, subMaterial, color ? 'C' : 'F', param.c_str());
    return key;
}

// "slot,sub,F,value,param" or "slot,sub,C,r,g,b,param".
bool ApplyMaterialParam(IEntity* entity, const string& arg)
{
    int slot = 0, subMaterial = 0, name = 0;
    char kind = 0;
    Vec3 value(ZERO);
    bool parsed = false;
    if (sscanf(arg.c_str(), "%d,%d,%c,", &slot, &subMaterial, &kind) == 3 && kind == 'C')
        parsed = sscanf(arg.c_str(), "%d,%d,%c,%f,%f,%f,%n", &slot, &subMaterial, &kind, &value.x, &value.y, &value.z, &name) == 6 && name;
    else if (kind == 'F')
        parsed = sscanf(arg.c_str(), "%d,%d,%c,%f,%n", &slot, &subMaterial, &kind, &value.x, &name) == 4 && name;
    IMaterial* material = parsed ? CCoopRules::MaterialParamTarget(entity, slot, subMaterial) : nullptr;
    if (!material) return false;
    const char* param = arg.c_str() + name;
    return kind == 'C' ? material->SetGetMaterialParamVec3(param, value, false)
        : material->SetGetMaterialParamFloat(param, value.x, false);
}
}

void CCoopRules::SetMaterialParam(IEntity* entity, int slot, int subMaterial, const string& param, bool color, const Vec3& value)
{
    if (!entity || param.empty()) return;
    string arg;
    if (color) arg.Format("%d,%d,C,%.6g,%.6g,%.6g,%s", slot, subMaterial, value.x, value.y, value.z, param.c_str());
    else arg.Format("%d,%d,F,%.6g,%s", slot, subMaterial, value.x, param.c_str());
    const bool applied = ApplyMaterialParam(entity, arg);
    const EntityGUID guid = entity->GetGuid();
    CryLogAlways("[CrysisCoop] FLOW material param entity=%s arg=%s server=%d", entity->GetName(), arg.c_str(), applied ? 1 : 0);
    // Only an entity the level placed has the same GUID on every client.
    if (!guid) return;
    const string key = MaterialParamKey(entity, slot, subMaterial, param, color);
    for (auto it = m_materialParams.begin(); it != m_materialParams.end(); ++it)
        if (it->first == key) { m_materialParams.erase(it); break; }
    m_materialParams.push_back({ key, arg });
    string text;
    text.Format("%llx", guid);
    SendFlowEvent(eFlow_MaterialParam, text, arg);
}

bool CCoopRules::KnownMaterialParam(IEntity* entity, int slot, int subMaterial, const string& param, bool color, Vec3& value) const
{
    if (!entity || !entity->GetGuid()) return false;
    const string key = MaterialParamKey(entity, slot, subMaterial, param, color);
    for (const auto& entry : m_materialParams)
        if (entry.first == key)
        {
            const char* values = entry.second.c_str();
            for (int commas = 0; *values && commas < 3; ++values) commas += *values == ',';
            return color ? sscanf(values, "%f,%f,%f", &value.x, &value.y, &value.z) == 3 : sscanf(values, "%f", &value.x) == 1;
        }
    return false;
}

void CCoopRules::UpdateClientTokens(int channel)
{
    ILevel* level = g_pGame->GetIGameFramework()->GetILevelSystem()->GetCurrentLevel();
    if (!level) return;
    const string path = string(level->GetLevelInfo()->GetPath()) + "/clienttokens.xml";
    if (path != m_clientTokenLevel)
    {
        m_clientTokens.clear();
        if (XmlNodeRef root = gEnv->pSystem->LoadXmlFile(path.c_str()))
            for (int i = 0; i < root->getChildCount(); ++i) m_clientTokens[root->getChild(i)->getAttr("Name")] = "";
        m_clientTokenLevel = path;
    }
    auto* tokens = g_pGame->GetIGameFramework()->GetIGameTokenSystem();
    for (auto& entry : m_clientTokens)
        if (IGameToken* token = tokens->FindToken(entry.first.c_str()))
        {
            const string value = token->GetValueAsString();
            if (!channel && value == entry.second) continue;
            FlowEventParams params;
            params.kind = eFlow_GameToken; params.text = entry.first; params.arg = value;
            GetGameObject()->InvokeRMI(ClFlowEvent(), params, channel ? eRMI_ToClientChannel : eRMI_ToAllClients, channel);
            if (!channel) entry.second = value;
        }
}

void CCoopRules::SendVisibility(const CCoopVisibility::Params& params, int channel)
{
    GetGameObject()->InvokeRMI(ClVisibility(), params, channel ? eRMI_ToClientChannel : eRMI_ToAllClients, channel);
}

void CCoopRules::SendReadability(const CCoopReadability::Params& params)
{
    GetGameObject()->InvokeRMI(ClReadability(), params, eRMI_ToAllClients);
}

IMPLEMENT_RMI(CCoopRules, ClReadability)
{
    m_readability.Receive(params);
    return true;
}

void CCoopRules::SendAlienEvent(const CCoopAliens::Params& params, int channel)
{
    GetGameObject()->InvokeRMI(ClAlienEvent(), params, channel ? eRMI_ToClientChannel : eRMI_ToAllClients, channel);
}

IMPLEMENT_RMI(CCoopRules, ClAlienEvent)
{
    if (strncmp(params.kind.c_str(), "w:", 2) == 0) m_warrior.Receive(params);
    else m_aliens.Receive(params);
    return true;
}

IMPLEMENT_RMI(CCoopRules, ClVisibility)
{
    m_visibility.Receive(params);
    return true;
}

IMPLEMENT_RMI(CCoopRules, ClReinforcementFlare)
{
    IParticleEffect* effect = gEnv->p3DEngine ? gEnv->p3DEngine->FindParticleEffect("explosions.flare.a") : nullptr;
    IParticleEmitter* emitter = effect ? effect->Spawn(true, IParticleEffect::ParticleLoc(params.pos, params.dir, 1.0f)) : nullptr;
    CryLogAlways("[CrysisCoop] AI reinforcement flare client spawned=%d x=%.3f y=%.3f z=%.3f",
        emitter ? 1 : 0, params.pos.x, params.pos.y, params.pos.z);
    return true;
}

void CCoopRules::UpdateReinforcementFlares()
{
    if (!gEnv->bServer) return;
    IScriptTable* script = GetEntity()->GetScriptTable();
    SmartScriptTable flares;
    if (!script || !script->GetValue("coopFlares", flares)) return;
    for (int i = 1; i <= flares->Count(); ++i)
    {
        SmartScriptTable flare;
        ReinforcementFlareParams params;
        if (!flares->GetAt(i, flare) || !flare->GetValue("pos", params.pos) || !flare->GetValue("dir", params.dir)) continue;
        GetGameObject()->InvokeRMI(ClReinforcementFlare(), params, eRMI_ToAllClients);
        CryLogAlways("[CrysisCoop] AI reinforcement flare server sent=1 x=%.3f y=%.3f z=%.3f",
            params.pos.x, params.pos.y, params.pos.z);
    }
    script->SetToNull("coopFlares");
}

bool CCoopRules::OnClientEnteredGame(int channelId, bool isReset)
{
    const bool entered = CGameRules::OnClientEnteredGame(channelId, isReset);
    // A joining client loaded the level as it was built; the server's graphs have changed it since.
    if (m_coop && gEnv->bServer)
    {
        if (!isReset) m_enteredChannels[channelId] = gEnv->pTimer->GetCurrTime();
        if (StartHolding())
        {
            m_startHoldEntered.insert(channelId);
            HoldSpectator(GetActorByChannelId(channelId), true);
        }
        if (!m_suitState.empty()) m_suitReplay[channelId] = gEnv->pTimer->GetCurrTime() + 1.5f;
        m_visibility.SendSnapshot(*this, channelId);
        m_objectives.SendSnapshot(*this, channelId);
        m_radar.SendSnapshot(*this, channelId);
        m_warrior.SendJoinState(*this, channelId);
        UpdateClientTokens(channelId);
        if (!m_flowProgressShow.empty())
        {
            FlowEventParams params;
            params.kind = eFlow_Progress; params.text = "Show"; params.arg = m_flowProgressShow;
            GetGameObject()->InvokeRMI(ClFlowEvent(), params, eRMI_ToClientChannel, channelId);
            params.text = m_flowProgressValue; params.arg.clear();
            GetGameObject()->InvokeRMI(ClFlowEvent(), params, eRMI_ToClientChannel, channelId);
        }
        // The whole material first: a parameter belongs to the one that is on the entity.
        for (const auto& entry : m_materials) SendFlowEvent(eFlow_Material, entry.first, entry.second, channelId);
        for (const auto& entry : m_musicLogic) SendFlowEvent(eFlow_MusicLogic, entry.first, entry.second, channelId);
        for (const auto& entry : m_materialParams)
        {
            FlowEventParams params;
            params.kind = eFlow_MaterialParam;
            params.text = entry.first.substr(0, entry.first.find('|'));
            params.arg = entry.second;
            GetGameObject()->InvokeRMI(ClFlowEvent(), params, eRMI_ToClientChannel, channelId);
        }
        for (const auto& entry : m_nanoMaterials)
            SetNanoMaterial(EntityByGuid(entry.first), entry.second.first, entry.second.second, channelId);
        if (!m_staging.empty()) SendStaging(m_staging, channelId);
        if (m_vehicleLockFilter) SetVehicleLockFilter(true, channelId);
        if (m_playerCollider) SetPlayerColliders(m_playerCollider, channelId);
        for (const auto& collider : m_actorColliders)
            SetActorCollider(EntityByGuid(collider.first), collider.second, channelId);
        if (!m_airstrike.empty()) SendAirstrike("Enable", m_airstrike, channelId);
        // A new client must animate the moving link target at the current scene
        // time before attaching its player (Core's gravity-stream ride).
        std::vector<std::pair<float, string>> scenes;
        for (const auto& scene : m_sequenceStarts) scenes.push_back({ float(atof(scene.second.c_str())), scene.first });
        std::sort(scenes.begin(), scenes.end());
        for (const auto& scene : scenes)
        {
            FlowEventParams params;
            params.kind = eFlow_SequenceStart;
            params.text = scene.second;
            params.arg = m_sequenceStarts[scene.second] + ",1";
            GetGameObject()->InvokeRMI(ClFlowEvent(), params, eRMI_ToClientChannel, channelId);
        }
        if (!m_teamLink.empty()) SendPlayerLink(channelId);
        // A dialog under way goes on from its next line.
        for (const auto& dialog : m_serverDialogs) SendDialog(dialog.first, channelId);
        for (const auto& area : m_areaStates)
        {
            FlowEventParams params;
            params.kind = eFlow_EntityEvent;
            params.text = area.first;
            params.arg = area.second;
            GetGameObject()->InvokeRMI(ClFlowEvent(), params, eRMI_ToClientChannel, channelId);
        }
        UpdateTracked(channelId);
        // This window has every vehicle where the level put it.
        for (auto& entry : m_parked) { entry.second.sent = 0; entry.second.next = 0; }
        for (const auto& entry : m_corpses)
            if (entry.second.cleaned)
                GetGameObject()->InvokeRMI(ClRetireCorpse(), EntityParams(entry.first), eRMI_ToClientChannel, channelId);
        SplitTest::JoinSync(*this, channelId);
    }
    return entered;
}

void CCoopRules::SendObjective(const CCoopObjectives::Params& params, int channel)
{
    GetGameObject()->InvokeRMI(ClObjective(), params, channel ? eRMI_ToClientChannel : eRMI_ToAllClients, channel);
    if (gEnv->bClient) m_objectives.Receive(params);
}

IMPLEMENT_RMI(CCoopRules, ClObjective)
{
    if (!gEnv->bServer) m_objectives.Receive(params);
    return true;
}

void CCoopRules::SendRadarAI(const CCoopRadar::AIParams& params, int channel)
{
    GetGameObject()->InvokeRMI(ClRadarAI(), params, channel ? eRMI_ToClientChannel : eRMI_ToAllClients, channel);
}

void CCoopRules::SendRadarThreat(const CCoopRadar::ThreatParams& params, int channel)
{
    GetGameObject()->InvokeRMI(ClRadarThreat(), params, eRMI_ToClientChannel, channel);
}

void CCoopRules::SendRadarJammer(const CCoopRadar::JammerParams& params, int channel)
{
    GetGameObject()->InvokeRMI(ClRadarJammer(), params, channel ? eRMI_ToClientChannel : eRMI_ToAllClients, channel);
}

void CCoopRules::SendTag(EntityId target, int channel)
{
    GetGameObject()->InvokeRMI(ClTaggedEntity(), EntityParams(target), eRMI_ToClientChannel, channel);
}

IMPLEMENT_RMI(CCoopRules, ClRadarAI)
{
    if (!gEnv->bServer) m_radar.Receive(params);
    return true;
}

IMPLEMENT_RMI(CCoopRules, ClRetireCorpse)
{
    if (!gEnv->bServer && params.entityId) m_pendingCorpses.insert(params.entityId);
    return true;
}

IMPLEMENT_RMI(CCoopRules, ClRadarThreat)
{
    if (!gEnv->bServer) m_radar.Receive(params);
    return true;
}

IMPLEMENT_RMI(CCoopRules, ClRadarJammer)
{
    if (!gEnv->bServer) m_radar.Receive(params);
    return true;
}

void CCoopRules::SendStaging(const string& staging, int channel, bool active)
{
    // A joining client gets only a staging still in force.
    if (!channel)
    {
        m_staging = active ? staging : string();
        Vec3 dir;
        float yaw, pitch;
        int lock = 0, stance;
        m_serverSeated = active && sscanf(staging.c_str(), "%f,%f,%f,%f,%f,%d,%d", &dir.x, &dir.y, &dir.z, &yaw, &pitch, &lock, &stance) == 7 && lock;
        UpdateSeatFreeze();
    UpdateVehicleLockFilter();
    }
    FlowEventParams params;
    params.kind = eFlow_Staging;
    params.text = staging;
    GetGameObject()->InvokeRMI(ClFlowEvent(), params, channel ? eRMI_ToClientChannel : eRMI_ToAllClients, channel);
}

// A locked Game:PlayerStaging seats the whole team where the source seats its one player
// (CCoopPlayerStagingNode). AnimatedCharacter:ColliderMode leaves the living physics as
// it is, so the cylinders standing in one another pushed the team apart and off the seat
// and every view started somewhere else. As for a vehicle's passengers, each peer stops
// stepping every player's living physics while the seat is locked: nobody pushes anybody,
// nobody falls, and the beam keeps placing them.
// A NO_PLAYER scene is the same: the source's one player stands where the scene put it
// (the server's UpdateSceneHold, the client's UpdateSceneFreeze), while the team, beamed
// side by side next to the scene's characters (Recovery's opening), shoved one another
// and the scene's blend-out returned each view somewhere else.
void CCoopRules::UpdateSeatFreeze()
{
    const bool scene = gEnv->bServer ? m_sceneHoldCount > 0 && m_staging.empty() && m_teamLink.empty() &&
        !static_cast<CCoopGame*>(g_pGame)->Intro().BlocksGameplay() : m_sceneFrozen;
    const bool seated = m_coop && (m_serverSeated || m_localStaged || scene);
    if (!seated && m_seatFrozen.empty()) return;
    if (seated)
    {
        IActorIteratorPtr actors = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
        while (IActor* actor = actors->Next())
        {
            if (!actor->IsPlayer() || actor->GetHealth() <= 0 || actor->GetLinkedVehicle()) continue;
            IPhysicalEntity* physics = actor->GetEntity()->GetPhysics();
            if (!physics || physics->GetType() != PE_LIVING) continue;
            pe_player_dynamics current;
            if (!physics->GetParams(&current) || !current.bActive) continue;
            pe_player_dynamics frozen;
            frozen.bActive = 0;
            physics->SetParams(&frozen);
            pe_action_set_velocity still;
            still.v.zero();
            physics->Action(&still);
            if (m_seatFrozen.insert(actor->GetEntityId()).second)
                CryLogAlways("[CrysisCoop] STAGE seat frozen entity=%s", actor->GetEntity()->GetName());
        }
        return;
    }
    // Only the players frozen here; a respawn brings its own physics.
    for (EntityId id : m_seatFrozen)
        if (IEntity* entity = gEnv->pEntitySystem->GetEntity(id))
            if (IPhysicalEntity* physics = entity->GetPhysics())
            {
                pe_player_dynamics active;
                active.bActive = 1;
                physics->SetParams(&active);
            }
    CryLogAlways("[CrysisCoop] STAGE seat released players=%u", unsigned(m_seatFrozen.size()));
    m_seatFrozen.clear();
}

void CCoopRules::ApplyPlayerColliders(int mode)
{
    if (mode < eColliderMode_Undefined || mode >= eColliderMode_COUNT) return;
    IActorIteratorPtr actors = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
    while (IActor* actor = actors->Next())
        if (actor->IsPlayer())
            if (IAnimatedCharacter* character = static_cast<CActor*>(actor)->GetAnimatedCharacter())
            {
                character->RequestPhysicalColliderMode(EColliderMode(mode), eColliderModeLayer_FlowGraph, "CoopColliderMode");
                // The linked -> alive network profile rebuilds physics independently
                // of these requests. Reapply the resolved mode to that new body.
                character->ForceRefreshPhysicalColliderMode();
            }
}

void CCoopRules::SetPlayerColliders(int mode, int channel)
{
    if (!channel)
    {
        m_playerCollider = mode;
        ApplyPlayerColliders(mode);
    }
    FlowEventParams params;
    params.kind = eFlow_Collider;
    params.text.Format("%d", mode);
    GetGameObject()->InvokeRMI(ClFlowEvent(), params, channel ? eRMI_ToClientChannel : eRMI_ToAllClients, channel);
}

void CCoopRules::SetActorCollider(IEntity* entity, int mode, int channel)
{
    if (!entity || !entity->GetGuid() || mode < eColliderMode_Undefined || mode >= eColliderMode_COUNT) return;
    IActor* actor = g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(entity->GetId());
    IAnimatedCharacter* character = actor ? static_cast<CActor*>(actor)->GetAnimatedCharacter() : nullptr;
    if (!character) return;
    character->RequestPhysicalColliderMode(EColliderMode(mode), eColliderModeLayer_FlowGraph, "CoopActorCollider");
    FlowEventParams params;
    params.kind = eFlow_Collider;
    params.text.Format("%d", mode);
    params.arg.Format("%llx", entity->GetGuid());
    if (!channel) m_actorColliders[params.arg] = mode;
    if (gEnv->bServer)
        GetGameObject()->InvokeRMI(ClFlowEvent(), params, channel ? eRMI_ToClientChannel : eRMI_ToAllClients, channel);
}

void CCoopRules::SetNanoMaterial(IEntity* entity, int mode, bool asian, int channel)
{
    if (!entity || !entity->GetGuid() || mode < 0 || mode >= NANOMODE_LAST) return;
    if (!gEnv->bServer)
    {
        CNanoSuit::AssignNanoMaterialToEntity(entity, CNanoSuit::GetNanoMaterial(ENanoMode(mode), asian));
        return;
    }
    string guid, options;
    guid.Format("%llx", entity->GetGuid());
    const auto value = std::make_pair(mode, asian);
    if (!channel)
    {
        const auto old = m_nanoMaterials.find(guid);
        if (old != m_nanoMaterials.end() && old->second == value) return;
        m_nanoMaterials[guid] = value;
    }
    options.Format("%d,%d", mode, asian ? 1 : 0);
    FlowEventParams params;
    params.kind = eFlow_NanoMaterial; params.text = guid; params.arg = options;
    GetGameObject()->InvokeRMI(ClFlowEvent(), params, channel ? eRMI_ToClientChannel : eRMI_ToAllClients, channel);
}

void CCoopRules::SendAirstrike(const string& op, const string& targets, int channel)
{
    // As CHUD keeps it: Enable and a failed strike leave the targets armed, Disable and success clear them.
    if (!channel)
    {
        if (op == "Enable") m_airstrike = targets;
        else if (op == "Disable" || op == "Succeeded") m_airstrike.clear();
    }
    FlowEventParams params;
    params.kind = eFlow_Airstrike;
    params.text = op;
    params.arg = targets;
    GetGameObject()->InvokeRMI(ClFlowEvent(), params, channel ? eRMI_ToClientChannel : eRMI_ToAllClients, channel);
    CryLogAlways("[CrysisCoop] AIRSTRIKE server send op=%s targets=%s channel=%d", op.c_str(), targets.c_str(), channel);
}

void CCoopRules::RequestAirstrike(EntityId target)
{
    IEntity* entity = gEnv->pEntitySystem->GetEntity(target);
    if (!entity) return;
    FlowEventParams params;
    params.kind = eFlow_Airstrike;
    params.text.Format("%llx", entity->GetGuid());
    GetGameObject()->InvokeRMI(SvAirstrike(), params, eRMI_ToServer);
    CryLogAlways("[CrysisCoop] AIRSTRIKE client request target=%s", entity->GetName());
}

void CCoopRules::UpdateTracked(int channel)
{
    for (auto& entry : m_tracked)
    {
        IEntity* entity = gEnv->pEntitySystem->GetEntity(entry.first);
        if (!entity) continue;
        Tracked& tracked = entry.second;
        const QuatT now(entity->GetWorldRotation(), entity->GetWorldPos());
        if (!tracked.seen)
        {
            tracked.seen = true;
            tracked.sent = now;
        }
        // A turn the clients run themselves (RelayRotation): skip pure-rotation samples until
        // it ends, but keep sending position updates if the entity translates at the same time
        // (Reckoning's reactor control rods). A joining client gets the full state and rest of turn.
        const float remaining = tracked.relayEnd - gEnv->pTimer->GetCurrTime();
        const bool posMoved = !now.t.IsEquivalent(tracked.sent.t, 0.005f);
        const bool rotMoved = remaining <= 0 && !now.q.IsEquivalent(tracked.sent.q, 0.0005f);
        if (!channel && !posMoved && !rotMoved) continue;
        if (!channel)
        {
            tracked.sent.t = now.t;
            tracked.sent.q = remaining > 0 ? tracked.target : now.q;
        }
        FlowEventParams params;
        params.kind = eFlow_Transform;
        params.text.Format("%llx", entity->GetGuid());
        params.arg.Format("%.4f,%.4f,%.4f,%.6f,%.6f,%.6f,%.6f", now.t.x, now.t.y, now.t.z, now.q.w, now.q.v.x, now.q.v.y, now.q.v.z);
        GetGameObject()->InvokeRMI(ClFlowEvent(), params, channel ? eRMI_ToClientChannel : eRMI_ToAllClients, channel);
        if (remaining > 0) SendRotation(entry.first, now.q, tracked.target, remaining, channel);
    }
}

// Streaming a turning entity's samples cost every client a reliable message and a log line
// per entity ten times a second (Reckoning's 31 rocking destroyer hulls), and moved it in
// 0.1 s steps. The original node turns the entity locally; so does each client.
void CCoopRules::RelayRotation(EntityId entity, const Quat& target, float time)
{
    IEntity* turned = gEnv->pEntitySystem->GetEntity(entity);
    if (!turned) return;
    Tracked& tracked = m_tracked[entity];
    const QuatT now(turned->GetWorldRotation(), turned->GetWorldPos());
    if (!tracked.seen)
    {
        tracked.seen = true;
        tracked.sent = now;
    }
    const float curr = gEnv->pTimer->GetCurrTime();
    // MoveEntityTo.Current -> RotateEntityTo.Start (Reckoning's control rods) re-triggers Start
    // every frame with the same target: ignore once already turning there or already at it.
    if (tracked.relayEnd > curr && tracked.target.IsEquivalent(target, 0.0005f)) return;
    if (tracked.relayEnd <= curr && now.q.IsEquivalent(target, 0.0005f)) return;
    tracked.sent.q = target;
    tracked.target = target;
    tracked.relayEnd = curr + std::max(time, 0.0f);
    SendRotation(entity, now.q, target, time, 0);
}

void CCoopRules::StopRotation(EntityId entity)
{
    // The next sample sends where the server's entity stopped.
    auto found = m_tracked.find(entity);
    if (found != m_tracked.end()) found->second.relayEnd = 0;
}

void CCoopRules::SendRotation(EntityId entity, const Quat& from, const Quat& target, float time, int channel)
{
    IEntity* turned = gEnv->pEntitySystem->GetEntity(entity);
    if (!turned) return;
    FlowEventParams params;
    params.kind = eFlow_Rotate;
    params.text.Format("%llx", turned->GetGuid());
    params.arg.Format("%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.4f", from.w, from.v.x, from.v.y, from.v.z,
        target.w, target.v.x, target.v.y, target.v.z, time);
    GetGameObject()->InvokeRMI(ClFlowEvent(), params, channel ? eRMI_ToClientChannel : eRMI_ToAllClients, channel);
}

void CCoopRules::UpdateRotations(float frameTime)
{
    for (auto it = m_rotations.begin(); it != m_rotations.end(); )
    {
        IEntity* entity = gEnv->pEntitySystem->GetEntity(it->first);
        Rotation& rotation = it->second;
        rotation.elapsed += frameTime;
        if (!entity)
        {
            it = m_rotations.erase(it);
            continue;
        }
        const float t = rotation.time > 0 ? std::min(rotation.elapsed / rotation.time, 1.0f) : 1.0f;
        // Eased like the server's samples: each turn starts and ends at rest.
        const float eased = t * t * (3 - 2 * t);
        Quat q;
        q.SetSlerp(rotation.from, rotation.target, eased);
        entity->SetWorldTM(Matrix34::Create(entity->GetScale(), q.GetNormalized(), entity->GetWorldPos()));
        if (t >= 1) it = m_rotations.erase(it);
        else ++it;
    }
}

// The source's escort rules (smart object class Escorter_NPC: Psycho leading the way in
// Reckoning) have "the player" as their user, and the AI system knows one: with the first
// player out of reach the escort stood still beside everyone else. The generator takes
// that class off the escort; the same rules run here against the nearest living player:
// within 8 m he follows his path (ai_escort_followpath), from 8 to 24 m he waits.
void CCoopRules::UpdateEscorts()
{
    if (m_escorts.empty() || !gEnv->pAISystem) return;
    for (EntityId id : m_escorts)
    {
        IEntity* entity = gEnv->pEntitySystem->GetEntity(id);
        if (!entity || !entity->GetAI() || entity->IsHidden()) continue;
        const Vec3 pos = entity->GetWorldPos();
        float nearest = -1;
        IEntity* user = nullptr;
        IActorIteratorPtr actors = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
        while (IActor* actor = actors->Next())
        {
            if (!actor->IsPlayer() || actor->GetHealth() <= 0 || static_cast<CPlayer*>(actor)->GetSpectatorMode()) continue;
            const float distance = (actor->GetEntity()->GetWorldPos() - pos).GetLength();
            if (nearest < 0 || distance < nearest) { nearest = distance; user = actor->GetEntity(); }
        }
        if (!user) continue;
        auto state = [&](const char* pattern) { return gEnv->pAISystem->CheckSmartObjectStates(entity, pattern); };
        const bool walking = state("Walking"), waiting = state("Waiting"), busy = state("Busy");
        // As in the rules, the player is the action's user and the escort its object: an
        // escort using himself is cancelled by the DO_NOTHING the action sends him.
        if (!walking && nearest <= 8)
        {
            // Neither state yet (EscorterFollowpathStart) or waiting (EscorterFollowpath).
            gEnv->pAISystem->ModifySmartObjectStates(entity, "Walking-Waiting");
            gEnv->pAISystem->ExecuteAIAction("ai_escort_followpath", user, entity, 2, 0);
            CryLogAlways("[CrysisCoop] ESCORT follow name=%s user=%s nearest=%.1f", entity->GetName(), user->GetName(), nearest);
        }
        else if (walking && !waiting && !busy && nearest > 8 && nearest <= 24)
        {
            // EscorterStopFollowingPathWait.
            gEnv->pAISystem->ModifySmartObjectStates(entity, "Waiting-Walking");
            gEnv->pAISystem->ExecuteAIAction("ai_escort_wait", user, entity, 2, 0);
            CryLogAlways("[CrysisCoop] ESCORT wait name=%s nearest=%.1f", entity->GetName(), nearest);
        }
    }
}

bool CCoopRules::IsPlayerTransferringToVehicle(EntityId playerId, EntityId vehicleId) const
{
    const auto it = m_seatTransfers.find(playerId);
    return it != m_seatTransfers.end() && it->second.vehicle == vehicleId;
}

bool CCoopRules::IsSeatReservedByTransfer(EntityId vehicleId, TVehicleSeatId seatId) const
{
    if (!seatId) return false;
    for (const auto& entry : m_seatTransfers)
        if (entry.second.vehicle == vehicleId && entry.second.targetSeat == seatId) return true;
    return false;
}

bool CCoopRules::TransferPlayerSeat(EntityId playerId, IVehicle* vehicle, TVehicleSeatId targetSeat)
{
    if (!gEnv->bServer || !playerId || !vehicle || vehicle->IsDestroyed()) return false;
    IActor* actor = g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(playerId);
    if (!actor || !actor->IsPlayer() || actor->GetHealth() <= 0 || static_cast<CActor*>(actor)->GetSpectatorMode()) return false;
    const EntityId vehId = vehicle->GetEntityId();
    auto pending = m_seatTransfers.find(playerId);
    if (pending != m_seatTransfers.end() && pending->second.vehicle == vehId)
    {
        if (targetSeat) pending->second.targetSeat = targetSeat;
        return true;
    }
    IVehicleSeat* current = vehicle->GetSeatForPassenger(playerId);
    if (current && targetSeat && current->GetSeatId() == targetSeat) return true;
    if (current)
    {
        const TVehicleSeatId fromId = current->GetSeatId();
        if (!current->Exit(false, true)) return false;
        m_seatTransfers[playerId] = { vehId, targetSeat, gEnv->pTimer->GetCurrTime() + 0.25f };
        CryLogAlways("[CrysisCoop] VEHICLE seat transfer start player=%u vehicle=%s from=%d to=%d",
            unsigned(playerId), vehicle->GetEntity()->GetName(), int(fromId), int(targetSeat));
        return true;
    }
    IVehicleSeat* wanted = targetSeat ? vehicle->GetSeatById(targetSeat) : nullptr;
    if (wanted && !wanted->GetPassenger() && !wanted->IsLocked())
        return wanted->Enter(playerId, false);
    for (TVehicleSeatId id = 1; id <= TVehicleSeatId(vehicle->GetSeatCount()); ++id)
        if (IVehicleSeat* seat = vehicle->GetSeatById(id))
            if (!seat->IsDriver() && !seat->GetPassenger() && !seat->IsLocked() && !IsSeatReservedByTransfer(vehId, id))
                return seat->Enter(playerId, false);
    return false;
}

bool CCoopRules::VacateSeatForFriendlyAI(IActor* npc, IVehicle* vehicle, IVehicleSeat* seat)
{
    if (!gEnv->bServer || !npc || !vehicle || !seat) return false;
    const EntityId occupantId = seat->GetPassenger();
    if (!occupantId || occupantId == npc->GetEntityId()) return false;
    IActor* occupant = g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(occupantId);
    if (!occupant || !occupant->IsPlayer()) return false;
    bool friendly = false;
    if (IAIObject* npcAI = npc->GetEntity()->GetAI())
        if (IAIObject* playerAI = occupant->GetEntity()->GetAI())
            friendly = !npcAI->IsHostile(playerAI, false);
    if (!friendly)
    {
        SmartScriptTable props;
        int species = -1;
        if (IScriptTable* tbl = npc->GetEntity()->GetScriptTable())
            if (tbl->GetValue("Properties", props) && props->GetValue("species", species))
                friendly = (species == 0);
    }
    if (!friendly) return false;
    const EntityId vehId = vehicle->GetEntityId();
    TVehicleSeatId freeId = InvalidVehicleSeatId;
    for (TVehicleSeatId id = 1; id <= TVehicleSeatId(vehicle->GetSeatCount()); ++id)
    {
        IVehicleSeat* candidate = vehicle->GetSeatById(id);
        if (!candidate || candidate == seat || candidate->IsDriver() || candidate->GetPassenger() || candidate->IsLocked())
            continue;
        if (IsSeatReservedByTransfer(vehId, id)) continue;
        freeId = id;
        break;
    }
    const TVehicleSeatId seatId = seat->GetSeatId();
    if (!seat->Exit(false, true)) return false;
    if (freeId != InvalidVehicleSeatId)
        m_seatTransfers[occupantId] = { vehId, freeId, gEnv->pTimer->GetCurrTime() + 0.25f };
    CryLogAlways("[CrysisCoop] VEHICLE vacated seat=%d vehicle=%s for=%s player=%u to=%d",
        int(seatId), vehicle->GetEntity()->GetName(), npc->GetEntity()->GetName(), unsigned(occupantId), int(freeId));
    return true;
}

void CCoopRules::UpdateSeatTransfers()
{
    if (!gEnv->bServer || m_seatTransfers.empty()) return;
    const float now = gEnv->pTimer->GetCurrTime();
    IActorSystem* actors = g_pGame->GetIGameFramework()->GetIActorSystem();
    IVehicleSystem* vehicles = g_pGame->GetIGameFramework()->GetIVehicleSystem();
    for (auto it = m_seatTransfers.begin(); it != m_seatTransfers.end(); )
    {
        if (now < it->second.enterAt) { ++it; continue; }
        const EntityId playerId = it->first;
        const SeatTransfer transfer = it->second;
        it = m_seatTransfers.erase(it);
        IActor* actor = actors->GetActor(playerId);
        IVehicle* vehicle = vehicles->GetVehicle(transfer.vehicle);
        if (!actor || !actor->IsPlayer() || actor->GetHealth() <= 0 || static_cast<CActor*>(actor)->GetSpectatorMode() ||
            actor->GetLinkedVehicle() || !vehicle || vehicle->IsDestroyed())
            continue;
        IVehicleSeat* seat = transfer.targetSeat ? vehicle->GetSeatById(transfer.targetSeat) : nullptr;
        if (!seat || seat->GetPassenger() || seat->IsLocked())
        {
            seat = nullptr;
            for (TVehicleSeatId id = 1; id <= TVehicleSeatId(vehicle->GetSeatCount()); ++id)
                if (IVehicleSeat* candidate = vehicle->GetSeatById(id))
                    if (!candidate->IsDriver() && !candidate->GetPassenger() && !candidate->IsLocked() &&
                        !IsSeatReservedByTransfer(transfer.vehicle, id))
                    {
                        seat = candidate;
                        break;
                    }
        }
        const bool ok = seat && seat->Enter(playerId, false);
        CryLogAlways("[CrysisCoop] VEHICLE seat transfer done player=%u vehicle=%s seat=%d ok=%d",
            unsigned(playerId), vehicle->GetEntity()->GetName(), seat ? int(seat->GetSeatId()) : 0, ok ? 1 : 0);
    }
}

// Who sits in a vehicle: anyone hostile, and any teammate or friendly soldier.
static void Occupants(IVehicle& vehicle, bool& friends, bool& enemies)
{
    friends = enemies = false;
    for (TVehicleSeatId id = 1; id <= TVehicleSeatId(vehicle.GetSeatCount()); ++id)
    {
        IVehicleSeat* seat = vehicle.GetSeatById(id);
        IActor* passenger = seat && seat->GetPassenger() ? g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(seat->GetPassenger()) : nullptr;
        if (!passenger || passenger->GetHealth() <= 0) continue;
        int species = passenger->IsPlayer() ? 0 : -1;
        SmartScriptTable properties;
        IScriptTable* script = passenger->GetEntity()->GetScriptTable();
        if (!passenger->IsPlayer() && script && script->GetValue("Properties", properties)) properties->GetValue("species", species);
        (species != 0 ? enemies : friends) = true;
    }
}

// A vehicle standing or rolling slowly, with a teammate or a friendly soldier in it and nobody hostile.
static bool TakesTeammates(IVehicle& vehicle)
{
    pe_status_dynamics motion;
    IPhysicalEntity* physics = vehicle.GetEntity()->GetPhysics();
    if (physics && physics->GetStatus(&motion) && motion.v.GetLengthSquared() > 3.0f * 3.0f) return false;
    bool friends = false, enemies = false;
    Occupants(vehicle, friends, enemies);
    return friends && !enemies;
}

// Every 2 s, each seated player's own client hears where the server has them.
void CCoopRules::SendSeatChecks()
{
    static float s_next = 0;
    const float now = SplitScreen::Seconds();
    if (now < s_next || !m_coop || SceneHolding()) return;
    s_next = now + 2;
    for (int channel : m_joinedChannels)
    {
        CActor* actor = GetActorByChannelId(channel);
        IVehicle* vehicle = actor && actor->GetHealth() > 0 && !actor->GetSpectatorMode() ? actor->GetLinkedVehicle() : nullptr;
        IVehicleSeat* seat = vehicle && !vehicle->IsDestroyed() ? vehicle->GetSeatForPassenger(actor->GetEntityId()) : nullptr;
        if (!seat || IsPlayerTransferringToVehicle(actor->GetEntityId(), vehicle->GetEntityId())) continue;
        const Vec3 pos = vehicle->GetEntity()->GetWorldPos();
        string state;
        state.Format("%d %.1f %.1f %.1f", int(seat->GetSeatId()), pos.x, pos.y, pos.z);
        SendFlowEvent(eFlow_SeatCheck, vehicle->GetEntity()->GetName(), state, channel);
    }
}

static bool PlayerDrives(IVehicle& vehicle, bool* here = nullptr)
{
    for (TVehicleSeatId id = 1; id <= TVehicleSeatId(vehicle.GetSeatCount()); ++id)
        if (IVehicleSeat* seat = vehicle.GetSeatById(id))
            if (seat->IsDriver() && seat->GetPassenger())
            {
                IActor* actor = g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(seat->GetPassenger());
                if (here) *here = actor && actor->IsClient();
                if (actor && actor->IsPlayer()) return true;
            }
    return false;
}

namespace
{
// On the water a vehicle never rests: the waves move it, a little differently on every PC.
bool Afloat(IVehicle& vehicle)
{
    IVehicleMovement* movement = vehicle.GetMovement();
    if (!movement) return false;
    if (movement->GetMovementType() == IVehicleMovement::eVMT_Sea) return true;
    const Vec3 pos = vehicle.GetEntity()->GetWorldPos();
    return movement->GetMovementType() == IVehicleMovement::eVMT_Amphibious && gEnv->p3DEngine->GetWaterLevel(&pos) > pos.z;
}
}

bool CCoopRules::LetsOutHurt(IVehicle& vehicle) const
{
    IVehicleMovement* movement = vehicle.GetMovement();
    return SplitScreen::AutoStartPlayers() > 0 && !m_vehicleLockFilter && !SceneHolding() && !vehicle.IsDestroyed() && vehicle.GetDamageRatio() < 1 &&
        !(movement && movement->GetMovementType() == IVehicleMovement::eVMT_Air) && !Afloat(vehicle);
}

// Once a second: a vehicle that was moved and has stood still for 3 s is told to all windows, three times and then
// every 15 s. A window that lost its last move, or joined after it, showed it at its old place for good.
void CCoopRules::SendParkChecks()
{
    static float s_next = 0;
    const float now = SplitScreen::Seconds();
    if (now < s_next || !m_coop || SceneHolding()) return;
    s_next = now + 1;
    IVehicleIteratorPtr vehicles = g_pGame->GetIGameFramework()->GetIVehicleSystem()->CreateVehicleIterator();
    while (IVehicle* vehicle = vehicles->Next())
    {
        IEntity* entity = vehicle->GetEntity();
        if (!entity || !entity->GetGuid()) continue;
        const Vec3 pos = entity->GetWorldPos();
        const Quat turn = entity->GetWorldRotation();
        auto found = m_parked.find(entity->GetId());
        // Hidden ones are remembered too: brought out somewhere else than where the level has them, they count as moved. Without
        // that a window that joined later kept them at the level's place, 360 to 1000 m off (test194, latejoin).
        if (found != m_parked.end() && (entity->IsHidden() || entity->GetParent())) continue;
        if (found == m_parked.end())
        {
            Parked& fresh = m_parked[entity->GetId()];
            fresh.first = fresh.pos = pos;
            fresh.turn = turn;
            fresh.since = now;
            continue;
        }
        Parked& car = found->second;
        const bool afloat = Afloat(*vehicle);
        if (pos.GetDistance(car.pos) > (afloat ? 1.5f : 0.1f) || fabsf(turn | car.turn) < (afloat ? 0.97f : 0.9995f))
        {
            // Put somewhere else at once, not driven: the windows are told before a driver's window sends it back.
            if (pos.GetDistance(car.pos) > 60) car.jumped = now + 4;
            car.pos = pos;
            car.turn = turn;
            car.since = now;
            car.sent = 0;
            car.next = 0;
        }
        if (pos.GetDistance(car.first) > 1) car.moved = true;
        const bool jumped = now < car.jumped;
        // The engine is gone (water, a crash, shots): the vehicle looks whole but doesn't drive any more, as in the original game.
        IVehicleMovement* movement = vehicle->GetMovement();
        const bool broken = movement && movement->GetDamageRatio() >= 1;
        if (broken && !car.broken)
            CryLogAlways("[CrysisCoop] VEHICLE engine of %s is broken: destroyed=%d damage=%.2f speed=%.1f driver=%d underwater=%.1f pos=%.1f,%.1f,%.1f", entity->GetName(),
                vehicle->IsDestroyed() ? 1 : 0, vehicle->GetDamageRatio(), vehicle->GetStatus().speed, PlayerDrives(*vehicle) ? 1 : 0,
                gEnv->p3DEngine->GetWaterLevel(&pos) - pos.z, pos.x, pos.y, pos.z);
        car.broken = broken;
        // With a player at the wheel their window has the say, but the others lose the last metres of a stop as well.
        if (!car.moved || (!jumped && (now - car.since < 3 || now < car.next)) || (jumped && PlayerDrives(*vehicle))) continue;
        if (!jumped) car.next = now + (++car.sent < 3 ? 4.0f : 15.0f);
        string guid, place;
        guid.Format("%llx", entity->GetGuid());
        place.Format("%.3f,%.3f,%.3f,%.5f,%.5f,%.5f,%.5f", pos.x, pos.y, pos.z, turn.w, turn.v.x, turn.v.y, turn.v.z);
        SendFlowEvent(eFlow_ParkCheck, guid, place);
    }
}

// Client: a vehicle stands there on the server. Twice in a row somewhere else here: it is put there.
void CCoopRules::CheckParked(const string& guid, const string& place)
{
    IEntity* entity = EntityByGuid(guid);
    IVehicle* vehicle = entity ? g_pGame->GetIGameFramework()->GetIVehicleSystem()->GetVehicle(entity->GetId()) : nullptr;
    QuatT there;
    bool own = false;
    if (vehicle) PlayerDrives(*vehicle, &own);
    if (!vehicle || entity->IsHidden() || entity->GetParent() || own ||
        sscanf(place.c_str(), "%f,%f,%f,%f,%f,%f,%f", &there.t.x, &there.t.y, &there.t.z, &there.q.w, &there.q.v.x, &there.q.v.y, &there.q.v.z) != 7) return;
    there.q.Normalize();
    ParkedOff& off = m_parkedOff[entity->GetId()];
    const float away = entity->GetWorldPos().GetDistance(there.t);
    // About 20 degrees; a wreck lies a little differently on every PC.
    const bool afloat = Afloat(*vehicle);
    if (away < (vehicle->IsDestroyed() || afloat ? 3.0f : 1.0f) && fabsf(entity->GetWorldRotation() | there.q) > (afloat ? 0.94f : 0.985f)) { off.seen = 0; return; }
    if (vehicle->IsDestroyed() && away < 3) return;
    if (off.corrected && off.pos.GetDistance(there.t) > 1) off.corrected = 0;
    if (++off.seen < 2 || off.corrected >= 3) return;   // it does not stay there on this PC: leave it alone
    off.seen = 0;
    off.pos = there.t;
    ++off.corrected;
    CryLogAlways("[SplitScreen] Vehicle %s stood %.1f m from where the server has it: put there", entity->GetName(), away);
    entity->SetWorldTM(Matrix34::Create(entity->GetScale(), there.q, there.t));
    if (IPhysicalEntity* physics = entity->GetPhysics())
    {
        pe_action_set_velocity stop;
        stop.v = stop.w = Vec3(ZERO);
        physics->Action(&stop);
        pe_action_awake wake;
        physics->Action(&wake);
    }
}

// Once a second, moving or not: over a bad connection a window can have somebody who was moved (respawn, late join) or
// drove far away hundreds of metres from their place for 15 to 40 s (test159). The usual way is small and may lose
// what it sends; this one arrives.
void CCoopRules::SendPlaceChecks()
{
    static float s_next = 0;
    const float now = SplitScreen::Seconds();
    if (now < s_next || !m_coop || SceneHolding()) return;
    s_next = now + 1;
    IActorIteratorPtr actors = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
    while (IActor* next = actors->Next())
    {
        if (!next->IsPlayer() || next->GetHealth() <= 0) continue;
        CActor* actor = static_cast<CActor*>(next);
        IVehicle* vehicle = actor->GetLinkedVehicle();
        if (actor->GetSpectatorMode() || actor->GetLinkedEntity() && !vehicle) continue;
        IVehicleSeat* seat = vehicle ? vehicle->GetSeatForPassenger(actor->GetEntityId()) : nullptr;
        if (vehicle && (!seat || IsPlayerTransferringToVehicle(actor->GetEntityId(), vehicle->GetEntityId()))) continue;
        // v = drives, s = sits elsewhere in it: where the vehicle is, the driver's line tells.
        const Vec3 pos = (vehicle ? vehicle->GetEntity() : actor->GetEntity())->GetWorldPos();
        string place;
        place.Format("%.2f,%.2f,%.2f,%c", pos.x, pos.y, pos.z, vehicle ? seat->IsDriver() && !vehicle->GetEntity()->GetParent() ? 'v' : 's' : CCoopRevive::Downed(actor->GetEntityId()) ? 'd' : 'f');
        if (vehicle) place += string().Format(",%d,%s", int(seat->GetSeatId()), vehicle->GetEntity()->GetName());
        SendFlowEvent(eFlow_PlaceCheck, actor->GetEntity()->GetName(), place);
    }
}

bool CCoopRules::DownedPlace(EntityId player, Vec3& pos) const
{
    const auto found = m_downPlace.find(player);
    if (found == m_downPlace.end() || fabsf(SplitScreen::Seconds() - found->second.at) > 3) return false;
    pos = found->second.pos;
    return true;
}

// Client: twice in a row further off than somebody gets in the time that the message took.
void CCoopRules::CheckPlace(const string& name, const string& place)
{
    IEntity* entity = gEnv->pEntitySystem->FindEntityByName(name.c_str());
    CActor* actor = entity ? GetActorByEntityId(entity->GetId()) : nullptr;
    Vec3 there;
    char kind = 0;
    if (!actor || !actor->IsPlayer() || actor->IsClient() || sscanf(place.c_str(), "%f,%f,%f,%c", &there.x, &there.y, &there.z, &kind) != 4) return;
    if (kind == 'd') { DownPlace& down = m_downPlace[entity->GetId()]; down.pos = there; down.at = SplitScreen::Seconds(); }
    else m_downPlace.erase(entity->GetId());
    IVehicle* vehicle = actor->GetLinkedVehicle();
    // In or out of the seat only on one side, or in another one: that comes first.
    const char* seated = strchr(strchr(strchr(strchr(place.c_str(), ',') + 1, ',') + 1, ',') + 1, ',');
    const bool rides = seated != nullptr;
    IVehicleSeat* seat = vehicle ? vehicle->GetSeatForPassenger(entity->GetId()) : nullptr;
    const char* where = rides ? strchr(seated + 1, ',') : nullptr;
    const bool agrees = rides ? seat && where && atoi(seated + 1) == int(seat->GetSeatId()) && !strcmp(where + 1, vehicle->GetEntity()->GetName()) : !vehicle;
    if (!agrees)
    {
        m_placeOff.erase(entity->GetId());
        if (++m_seatOff[entity->GetId()] < 4 || actor->GetHealth() <= 0) return;
        m_seatOff[entity->GetId()] = -6;
        CryLogAlways("[SplitScreen] %s sits in %s seat %d here, on the server in %s", name.c_str(), vehicle ? vehicle->GetEntity()->GetName() : "none", seat ? int(seat->GetSeatId()) : 0, rides ? seated + 1 : "none");
        if (!rides) { if (seat) seat->Exit(false, true); return; }
        UseEntityParams params;
        params.entity = entity->GetId();
        params.index = kMateSeat;
        GetGameObject()->InvokeRMI(SvUseEntity(), params, eRMI_ToServer);
        return;
    }
    m_seatOff.erase(entity->GetId());
    if (kind == 's' || (!vehicle && entity->GetParent())) { m_placeOff.erase(entity->GetId()); return; }
    IEntity* moved = vehicle ? vehicle->GetEntity() : entity;
    const float away = moved->GetWorldPos().GetDistance(there);
    if (away < (kind == 'v' ? 50.0f : kind == 'd' ? 5.0f : 15.0f)) { m_placeOff.erase(entity->GetId()); return; }
    if (++m_placeOff[entity->GetId()] < 2) return;
    m_placeOff.erase(entity->GetId());
    CryLogAlways("[SplitScreen] %s was %.0f m from where the server has them (%s): put there", name.c_str(), away, kind == 'v' ? "in a vehicle" : kind == 'd' ? "down" : "on foot");
    moved->SetPos(there);
}

// A player on foot who has stood still for 2 s is told to all windows, three times and then every 15 s.
// On test158 and test159 one window sometimes showed somebody about 6 m from their place for as long as they stood there:
// a body that rests sends nothing any more, whatever happened to its copy in that window since.
// The mission's edge. ForbiddenArea.lua warns only whoever its own list saw crossing the line; anybody else it hurts at once
// (test172: 35 a second, no word on the screen). So the time to turn round and the warning are ours: both start with the
// script's first sign, a warning or a hit, whichever comes first.
namespace
{
const float EdgeGrace = 5;     // seconds without damage when the script had none
const float EdgeGone = 1.6f;   // it hits once a second: no hit for this long = back inside
}

void CCoopRules::ForbiddenAreaWarning(bool active, int timer, EntityId targetId)
{
    if (!m_coop || !gEnv->bServer || SplitScreen::AutoStartPlayers() <= 0) { CGameRules::ForbiddenAreaWarning(active, timer, targetId); return; }
    const float now = SplitScreen::Seconds();
    auto found = m_atEdge.find(targetId);
    if (!active)
    {
        // Another area may say "all is well" while this one still hits.
        if (found != m_atEdge.end() && now - found->second.hit > EdgeGone) found->second.until = found->second.hit = now - 2 * EdgeGone;
        return;
    }
    const IActor* actor = g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(targetId);
    if (found != m_atEdge.end() || !actor || actor->GetHealth() <= 0 || CCoopRevive::Downed(targetId)) return;
    AtEdge& player = m_atEdge[targetId];
    player.since = now;
    player.until = now + (timer > 0 ? float(timer) : EdgeGrace);
    CryLogAlways("[SplitScreen] EDGE player=%u outside, the game warns, seconds=%d", unsigned(targetId), timer);
}

// A hit of the mission's edge: may it hurt? Not before the warning has run down, and never somebody who is down.
bool CCoopRules::EdgeHurts(EntityId id)
{
    if (CCoopRevive::Downed(id) || SceneHolding()) return false;   // in a scene nobody can turn round
    const float now = SplitScreen::Seconds();
    auto found = m_atEdge.find(id);
    if (found == m_atEdge.end())
    {
        found = m_atEdge.insert(std::make_pair(id, AtEdge())).first;
        found->second.since = now;
        found->second.until = now + EdgeGrace;
        CryLogAlways("[SplitScreen] EDGE player=%u outside, hit without a warning, seconds=%.0f", unsigned(id), EdgeGrace);
    }
    AtEdge& player = found->second;
    player.hit = now;
    if (now < player.until) return false;
    if (!player.hurt) CryLogAlways("[SplitScreen] EDGE player=%u is hurt from now on, after %.1f s", unsigned(id), now - player.since);
    player.hurt = true;
    return true;
}

void CCoopRules::UpdateEdge()
{
    const float now = SplitScreen::Seconds();
    for (auto it = m_atEdge.begin(); it != m_atEdge.end(); )
    {
        AtEdge& player = it->second;
        const CActor* actor = static_cast<CActor*>(g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(it->first));
        const bool up = actor && actor->GetHealth() > 0 && !CCoopRevive::Downed(it->first) && !actor->GetSpectatorMode();
        // Hits come all the time: over when they stop. None yet (the script only warned): over a moment after they were due.
        const float last = player.hit ? player.hit : player.until;
        if (!up || now - last > EdgeGone)
        {
            if (actor) SendFlowEvent(eFlow_Edge, actor->GetEntity()->GetName(), "-1", actor->GetChannelId());
            CryLogAlways("[SplitScreen] EDGE player=%u over (%s)", unsigned(it->first), up ? "back inside" : "down or gone");
            m_atEdge.erase(it++);
            continue;
        }
        const int seconds = player.until > now ? int(player.until - now) + 1 : 0;
        if (seconds != player.shown || now - player.sent >= 1)
        {
            player.shown = seconds;
            player.sent = now;
            string text;
            text.Format("%d", seconds);
            SendFlowEvent(eFlow_Edge, actor->GetEntity()->GetName(), text, actor->GetChannelId());
        }
        ++it;
    }
}

void CCoopRules::GotOut(EntityId player, EntityId vehicle)
{
    JustOut& out = m_justOut[player];
    out = JustOut();
    out.vehicle = vehicle;
    out.until = SplitScreen::Seconds() + 3;
}

// The server puts whoever gets out beside the vehicle, but the player's own window has the say over their place, and for a gunner it
// said "in it" a moment later: crushed (test194, test196). So for 3 s after getting out, whoever is in or under that vehicle is put
// beside it, in their own window as well; the other windows hear it from SendStandChecks. Nobody walks back under it on purpose so soon.
// Not the roof, and not boats: people swim right beside those.
void CCoopRules::UpdateGotOut()
{
    const float now = SplitScreen::Seconds();
    for (auto it = m_justOut.begin(); it != m_justOut.end(); )
    {
        JustOut& out = it->second;
        CCoopPlayer* player = static_cast<CCoopPlayer*>(GetActorByEntityId(it->first));
        IVehicle* vehicle = g_pGame->GetIGameFramework()->GetIVehicleSystem()->GetVehicle(out.vehicle);
        if (now > out.until || !player || !vehicle || player->GetHealth() <= 0 || player->GetLinkedVehicle() || player->GetSpectatorMode()) { it = m_justOut.erase(it); continue; }
        ++it;
        if (now < out.next || SceneHolding() || CCoopRevive::Downed(player->GetEntityId()) || player->GetEntity()->GetParent() || Afloat(*vehicle)) continue;
        IEntity* entity = vehicle->GetEntity();
        AABB box;
        entity->GetLocalBounds(box);
        const Vec3 at = entity->GetWorldTM().GetInverted().TransformPoint(player->GetEntity()->GetWorldPos());
        if (at.x < box.min.x + 0.15f || at.x > box.max.x - 0.15f || at.y < box.min.y + 0.15f || at.y > box.max.y - 0.15f || at.z > box.max.z - 0.5f || at.z < box.min.z - 2) continue;
        // The box also holds a rotor, wings and a barrel turned to the side: people who stood well beside a helicopter or under a tank's
        // barrel were moved on test197. What counts is the vehicle at the body itself, or so low above it that nobody can stand there.
        IPhysicalEntity* hull = entity->GetPhysics();
        const Vec3 feet = player->GetEntity()->GetWorldPos(), chest = feet + Vec3(0, 0, 0.9f);
        // Above the head (from 1.6 m on) it counts only if there is some of it below the chest too: a tank's barrel does no harm (test197, test198).
        auto upright = [&](const Vec3& way)
        {
            ray_hit hit;
            return hull && (gEnv->pPhysicalWorld->RayTraceEntity(hull, chest, way, &hit) || gEnv->pPhysicalWorld->RayTraceEntity(hull, chest + way, -way, &hit));
        };
        bool close = upright(Vec3(0, 0, 0.7f)) || (upright(Vec3(0, 0, 1)) && upright(Vec3(0, 0, -0.8f)));
        for (const Vec3& way : { Vec3(0.25f, 0, 0), Vec3(-0.25f, 0, 0), Vec3(0, 0.25f, 0), Vec3(0, -0.25f, 0) })
        {
            ray_hit hit;
            close = close || (hull && (gEnv->pPhysicalWorld->RayTraceEntity(hull, chest, way, &hit) || gEnv->pPhysicalWorld->RayTraceEntity(hull, chest + way, -way, &hit)));
        }
        Vec3 beside;
        if (!close || !player->PlaceBeside(entity, beside)) continue;
        out.next = now + 0.4f;   // the window's answer takes its time; should it put them back, once more
        out.until = now + 3;
        if (++out.moved > 6) { out.until = 0; continue; }
        CryLogAlways("[CrysisCoop] VEHICLE exit: %s is in or under %s (%.1f,%.1f,%.1f from its middle), put beside it at %.1f,%.1f,%.1f, time %d", player->GetEntity()->GetName(), entity->GetName(),
            at.x, at.y, at.z, beside.x, beside.y, beside.z, out.moved);
        MovePlayer(player, beside, Ang3(player->GetEntity()->GetWorldRotation()));
    }
}

void CCoopRules::SendStandChecks()
{
    static float s_next = 0;
    const float now = SplitScreen::Seconds();
    if (now < s_next || !m_coop || SceneHolding()) return;
    s_next = now + 0.25f;
    IActorIteratorPtr actors = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
    while (IActor* next = actors->Next())
    {
        if (!next->IsPlayer()) continue;
        CActor* actor = static_cast<CActor*>(next);
        const EntityId id = actor->GetEntityId();
        if (actor->GetHealth() <= 0 || CCoopRevive::Downed(id) || actor->GetLinkedVehicle() || actor->GetLinkedEntity() || actor->GetEntity()->GetParent() || actor->GetSpectatorMode()) { m_standing.erase(id); continue; }
        const Vec3 pos = actor->GetEntity()->GetWorldPos();
        auto found = m_standing.find(id);
        if (found == m_standing.end() || pos.GetDistance(found->second.pos) > 0.1f)
        {
            // Not known until now: just out of a vehicle (or up again, or new). The place jumps then: the player's own window still has
            // another one and tells it before it hears of the server's (test187: 2 m to and fro), so this holds for a few seconds however
            // far they get. A jump of more than 5 m between two looks is no walking either.
            const float quick = found == m_standing.end() || pos.GetDistance(found->second.pos) > 5 ? now + 5 : found->second.quick;
            Standing& fresh = m_standing[id];
            fresh = Standing();
            fresh.quick = quick;
            fresh.pos = pos;
            fresh.since = now;
            continue;
        }
        Standing& player = found->second;
        const bool out = player.since < player.quick;
        // Every window finds its own place beside the vehicle for somebody who gets out: 2 to 7 m from the server's on test185, for 4 to
        // 5 s until the second check. So the first ones after that come at once, for 3 s (a window may still show the getting out), and one is enough.
        if (now - player.since < (out ? 0.5f : 2.0f) || now < player.next) continue;
        player.next = now + (++player.sent < (out ? 6 : 3) ? out ? 0.5f : 2.0f : 15.0f);
        string place;
        place.Format("%.3f,%.3f,%.3f%s", pos.x, pos.y, pos.z, out && player.sent <= 6 ? ",1" : "");
        SendFlowEvent(eFlow_StandCheck, actor->GetEntity()->GetName(), place);
    }
}

// Client: somebody else stands there on the server. Twice in a row somewhere else here: they are put there.
void CCoopRules::CheckStanding(const string& name, const string& place)
{
    IEntity* entity = gEnv->pEntitySystem->FindEntityByName(name.c_str());
    CActor* actor = entity ? GetActorByEntityId(entity->GetId()) : nullptr;
    Vec3 there;
    if (!actor || !actor->IsPlayer() || actor->IsClient() || actor->GetLinkedVehicle() || entity->GetParent() || sscanf(place.c_str(), "%f,%f,%f", &there.x, &there.y, &there.z) != 3) return;
    ParkedOff& off = m_standingOff[entity->GetId()];
    const Vec3 here = entity->GetWorldPos();
    const float away = here.GetDistance(there);
    if (away < 0.75f || (off.seen && off.pos.GetDistance(there) > 0.5f)) { off.seen = 0; if (away < 0.75f) return; }
    off.pos = there;
    int once = 0;   // just out of a vehicle
    sscanf(place.c_str(), "%*f,%*f,%*f,%d", &once);
    if (++off.seen < 2 && !once) return;
    off.seen = 0;
    CryLogAlways("[SplitScreen] %s stood %.1f m from where the server has them (%.1f,%.1f,%.1f instead of %.1f,%.1f,%.1f): put there", name.c_str(), away, here.x, here.y, here.z, there.x, there.y, there.z);
    entity->SetPos(there);
}

// Once a second: names, pings and lost connections. A ping is only measured for players on other PCs; the way
// through the launchers is part of it.
void CCoopRules::SendPlayers()
{
    static float s_next = 0;
    const float now = SplitScreen::Seconds();
    if (now < s_next && s_next - now <= 1) return;
    s_next = now + 1;
    IGameFramework* framework = g_pGame->GetIGameFramework();
    SplitPlayers::List list;
    IActorIteratorPtr actors = framework->GetIActorSystem()->CreateActorIterator();
    while (IActor* actor = actors->Next())
    {
        const char* name = actor->GetEntity()->GetName();
        if (!actor->IsPlayer() || strnicmp(name, "Player", 6) || name[6] < '1' || name[6] > '4' || name[7]) continue;
        const int number = name[6] - '0', channel = actor->GetChannelId();
        SplitPlayers::Entry& entry = list.players[number - 1];
        entry.in = true;
        auto known = m_playerNames.find(channel);
        entry.known = known != m_playerNames.end();
        if (entry.known) entry.name = SplitPlayers::Clean(known->second.c_str());
        auto suit = m_playerSuits.find(channel);
        if (suit != m_playerSuits.end()) entry.suit = suit->second;
        INetChannel* net = framework->GetNetChannel(channel);
        if (!net || !(SplitScreen::CurrentTeam().remote >> (number - 1) & 1)) continue;
        entry.ping = max(0, int(net->GetPing(true) * 1000 + 0.5f));
        int& quiet = m_quiet[channel];
        quiet = net->IsSufferingHighLatency(gEnv->pTimer->GetAsyncTime()) ? quiet + 1 : 0;
        entry.quiet = quiet >= 2;
    }
    SplitPlayers::Distinct(list);
    char text[160];
    SplitPlayers::Write(list, text);
    // With everybody on this PC nothing changes from second to second.
    static string s_last;
    static float s_sent = -10;
    if (!SplitScreen::CurrentTeam().online && s_last == text && now - s_sent < 5) return;
    s_last = text;
    s_sent = now;
    SendFlowEvent(eFlow_Players, text);
}

// Client: the server says that this player sits there. If this client does not agree three times in a row,
// it asks to be seated again: otherwise the view stays behind and no press reaches the vehicle.
void CCoopRules::CheckOwnSeat(const string& name, const string& state)
{
    CActor* local = static_cast<CActor*>(g_pGame->GetIGameFramework()->GetClientActor());
    if (!local || gEnv->bServer) return;
    IVehicle* vehicle = local->GetLinkedVehicle();
    IVehicleSeat* seat = vehicle ? vehicle->GetSeatForPassenger(local->GetEntityId()) : nullptr;
    // The other seat of the same vehicle counts too: a gunner who looks like a passenger cannot fire.
    const bool agrees = seat && name == vehicle->GetEntity()->GetName() && atoi(state.c_str()) == int(seat->GetSeatId());
    static float s_logged = 0;
    const float now = SplitScreen::Seconds();
    if (!agrees || (SplitTest::Enabled() && now - s_logged > 5))
    {
        s_logged = now;
        const CCamera& camera = gEnv->pSystem->GetViewCamera();
        const Vec3 eye = camera.GetPosition();
        const Vec3 view = camera.GetViewdir();
        const Vec3 at = vehicle ? vehicle->GetEntity()->GetWorldPos() : local->GetEntity()->GetWorldPos();
        CryLogAlways("[CrysisCoop] SEATCHECK agrees=%d own: vehicle=%s seat=%d pos=%.1f,%.1f,%.1f camera=%.1f,%.1f,%.1f view=%.2f,%.2f,%.2f server: vehicle=%s seat pos=%s",
            agrees ? 1 : 0, vehicle ? vehicle->GetEntity()->GetName() : "none", seat ? int(seat->GetSeatId()) : 0, at.x, at.y, at.z,
            eye.x, eye.y, eye.z, view.x, view.y, view.z, name.c_str(), state.c_str());
    }
    // At the wheel with the engine off: a late word that somebody else got out has stopped it in this window, and
    // without the engine no press moves the vehicle (test169, 120 ms and 3 % loss: throttle 0, engine 0).
    IVehicleMovement* movement = agrees && seat->IsDriver() && !vehicle->IsDestroyed() && !m_vehicleLockFilter ? vehicle->GetMovement() : nullptr;
    const bool off = movement && local->GetHealth() > 0 && movement->GetMovementType() != IVehicleMovement::eVMT_Air && !movement->IsPowered();
    static int s_engineOff = 0;
    if (!off) s_engineOff = 0;
    else if (++s_engineOff >= 2)
    {
        const bool started = movement->StartEngine(local->GetEntityId());
        s_engineOff = started ? 0 : -30;   // a broken engine stays broken: no new try every few seconds
        CryLogAlways("[CrysisCoop] VEHICLE engine of %s is off with this player at the wheel: %s (engine damage %.2f)", name.c_str(), started ? "started again" : "does not start", movement->GetDamageRatio());
    }
    if (agrees || local->GetHealth() <= 0) { m_seatMismatches = 0; return; }
    if (++m_seatMismatches < 3) return;
    m_seatMismatches = -5;
    UseEntityParams params;
    params.entity = local->GetEntityId();
    params.index = kSeatLost;
    GetGameObject()->InvokeRMI(SvUseEntity(), params, eRMI_ToServer);
    CryLogAlways("[CrysisCoop] VEHICLE seat lost here: asked the server to seat this player again in %s", name.c_str());
}

// The nearest vehicle within 100 m that a teammate sits in and that has an unlocked passenger seat free.
IVehicle* CCoopRules::FreeTeamVehicle(CActor& actor, IVehicle* except) const
{
    IVehicle* best = nullptr;
    float nearest = 100.0f * 100.0f;
    for (int channel : m_joinedChannels)
    {
        CActor* mate = GetActorByChannelId(channel);
        IVehicle* vehicle = mate && mate != &actor && mate->GetHealth() > 0 ? mate->GetLinkedVehicle() : nullptr;
        if (!vehicle || vehicle == except || vehicle->IsDestroyed()) continue;
        bool friends = false, enemies = false, seat = false;
        Occupants(*vehicle, friends, enemies);
        for (TVehicleSeatId id = 1; id <= TVehicleSeatId(vehicle->GetSeatCount()); ++id)
            if (IVehicleSeat* place = vehicle->GetSeatById(id))
                seat = seat || (!place->IsDriver() && !place->GetPassenger() && !place->IsLocked() && !IsSeatReservedByTransfer(vehicle->GetEntityId(), id));
        const float distance = vehicle->GetEntity()->GetWorldPos().GetSquaredDistance(actor.GetEntity()->GetWorldPos());
        if (enemies || !seat || distance >= nearest) continue;
        nearest = distance;
        best = vehicle;
    }
    return best;
}

void CCoopRules::UpdateSeatReturns()
{
    // Left the game in a vehicle and joined again: back into that seat, or another free one of the
    // same vehicle, also while it drives, or one in another vehicle of the team. Otherwise they stay
    // where they came in, beside the team.
    const float now = gEnv->pTimer->GetCurrTime();
    for (auto it = m_seatReturns.begin(); it != m_seatReturns.end(); )
    {
        const EntityId playerId = it->first;
        const SeatReturn wanted = it->second;
        if (now < wanted.tryAt) { ++it; continue; }
        CActor* actor = GetActorByEntityId(playerId);
        IVehicle* vehicle = g_pGame->GetIGameFramework()->GetIVehicleSystem()->GetVehicle(wanted.vehicle);
        const char* why = nullptr;
        bool wait = false;
        if (!actor || actor->GetHealth() <= 0 || actor->GetSpectatorMode()) why = "player gone or dead";
        else if (actor->GetLinkedVehicle()) why = "already in a vehicle";
        else if (!vehicle || vehicle->IsDestroyed() || vehicle->GetEntity()->IsHidden()) why = "vehicle gone";
        else if (SceneHolding() || CCoopRevive::Downed(playerId)) { why = "scene or down"; wait = true; }
        else
        {
            bool friends = false, enemies = false;
            Occupants(*vehicle, friends, enemies);
            // An empty vehicle counts only while the team is still near it.
            bool others = false, close = false;
            for (int channel : m_joinedChannels)
            {
                CActor* mate = GetActorByChannelId(channel);
                if (!mate || mate == actor || mate->GetHealth() <= 0 || mate->GetSpectatorMode()) continue;
                others = true;
                close = close || mate->GetEntity()->GetWorldPos().GetSquaredDistance(vehicle->GetEntity()->GetWorldPos()) < 50.0f * 50.0f;
            }
            if (enemies) why = "enemies in it";
            else if (!wanted.again && !friends && others && !close) why = "team moved on without it";
            else
            {
                // Their own seat even if a scripted ride has locked it meanwhile.
                IVehicleSeat* own = vehicle->GetSeatById(wanted.seat);
                bool ok = own && !own->GetPassenger() && !IsSeatReservedByTransfer(wanted.vehicle, wanted.seat) && own->Enter(playerId, false);
                if (!ok) ok = TransferPlayerSeat(playerId, vehicle, InvalidVehicleSeatId);
                if (!ok) why = "no free seat";
            }
        }
        if (why && !wait && actor && actor->GetHealth() > 0 && !actor->GetSpectatorMode() && !actor->GetLinkedVehicle())
            if (IVehicle* other = FreeTeamVehicle(*actor, vehicle))
                CryLogAlways("[SplitScreen] rejoin: player %u gets a seat in %s instead: %s", unsigned(playerId),
                    other->GetEntity()->GetName(), TransferPlayerSeat(playerId, other, InvalidVehicleSeatId) ? "ok" : "failed");
        if (wait && now < wanted.giveUpAt)
        {
            it->second.tryAt = now + 1;
            ++it;
            continue;
        }
        CryLogAlways("[SplitScreen] rejoin: player %u back in %s seat %d: %s", unsigned(playerId),
            vehicle ? vehicle->GetEntity()->GetName() : "none", int(wanted.seat), why ? why : "ok");
        it = m_seatReturns.erase(it);
    }
}

EntityId CCoopRules::GameUseTarget(IActor& actor)
{
    ScriptHandle offered;
    IScriptTable* script = actor.GetEntity()->GetScriptTable();
    return script && script->GetValue("OnUseEntityId", offered) && gEnv->pEntitySystem->GetEntity(EntityId(offered.n)) ? EntityId(offered.n) : 0;
}

// Client: the vehicle this player aims at from close by and can join, for the prompt and the use key.
// Seat locks are known to the server only; it tells the clients about locked vehicles (CoopLocked).
IVehicle* CCoopRules::BoardableVehicle(CActor& actor) const
{
    if (!m_coop || actor.GetHealth() <= 0 || actor.GetSpectatorMode() || actor.GetLinkedVehicle() || CCoopRevive::Downed(actor.GetEntityId()) || m_sceneFrozen) return nullptr;
    const EntityId target = GameUseTarget(actor);
    IWorldQuery* query = actor.GetGameObject()->GetWorldQuery();
    const EntityId lookAt = query ? query->GetLookAtEntityId() : 0;
    const CCamera& camera = gEnv->pSystem->GetViewCamera();
    IVehicleIteratorPtr vehicles = g_pGame->GetIGameFramework()->GetIVehicleSystem()->CreateVehicleIterator();
    while (IVehicle* vehicle = vehicles ? vehicles->Next() : nullptr)
    {
        IEntity* entity = vehicle->GetEntity();
        if (entity->IsHidden() || vehicle->IsDestroyed() || (target && target != entity->GetId())) continue;
        // In the vehicle's own axes: the world box of one that stands askew has empty corners.
        AABB bounds;
        entity->GetLocalBounds(bounds);
        const Matrix34 toLocal = entity->GetWorldTM().GetInverted();
        if (bounds.GetDistanceSqr(toLocal * actor.GetEntity()->GetWorldPos()) > 4.0f * 4.0f) continue;
        bounds.min -= Vec3(0.2f, 0.2f, 0.2f);
        bounds.max += Vec3(0.2f, 0.2f, 0.2f);
        // What the game itself finds in the middle of the view counts too (test176: looked at, and no seat offered).
        bool aimed = lookAt == entity->GetId();
        for (float reach = 0; !aimed && reach < 4; reach += 0.1f) aimed = bounds.IsContainPoint(toLocal * (camera.GetPosition() + camera.GetViewdir() * reach));
        if (!aimed || !TakesTeammates(*vehicle)) continue;
        bool locked = false, free = false;
        if (IScriptTable* script = entity->GetScriptTable()) script->GetValue("CoopLocked", locked);
        for (TVehicleSeatId id = 1; id <= TVehicleSeatId(vehicle->GetSeatCount()); ++id)
            if (IVehicleSeat* seat = vehicle->GetSeatById(id)) free = free || (!seat->IsDriver() && !seat->GetPassenger());
        if (free && !locked) return vehicle;
    }
    return nullptr;
}

// Server: a player on foot who aims at a vehicle with teammates in it and presses use gets any free
// passenger seat. The game itself only offers the seat of the door in front of the player, and nothing
// once that one is taken.
bool CCoopRules::BoardVehicle(CActor& actor, IVehicle& vehicle)
{
    if (actor.GetHealth() <= 0 || actor.GetSpectatorMode() || actor.GetLinkedVehicle() || CCoopRevive::Downed(actor.GetEntityId()) ||
        vehicle.IsDestroyed() || vehicle.GetEntity()->IsHidden() || SceneHolding()) return false;
    AABB bounds;
    vehicle.GetEntity()->GetLocalBounds(bounds);
    if (bounds.GetDistanceSqr(vehicle.GetEntity()->GetWorldTM().GetInverted() * actor.GetEntity()->GetWorldPos()) > 4.5f * 4.5f) return false;
    return TakesTeammates(vehicle) && TransferPlayerSeat(actor.GetEntityId(), &vehicle, InvalidVehicleSeatId);
}

// A use press inside a vehicle leaves a trace: whether it arrived, and what held the player in.
void CCoopRules::UpdateVehicleUse()
{
    if (!gEnv->bClient || gEnv->bServer || !m_coop || !SplitScreen::Enabled()) return;
    auto* local = static_cast<CActor*>(g_pGame->GetIGameFramework()->GetClientActor());
    IVehicle* vehicle = local && local->GetHealth() > 0 ? local->GetLinkedVehicle() : nullptr;
    const bool held = m_revive.UseHeld();
    if (vehicle && held && !m_vehicleUseHeld)
        CryLogAlways("[CrysisCoop] VEHICLE use pressed vehicle=%s lockfilter=%d frozen=%d", vehicle->GetEntity()->GetName(),
            m_localVehicleLockFilter ? 1 : 0, m_sceneFrozen ? 1 : 0);
    // On foot next to one: what the game offers here (its ENTER prompt) decides whether X does anything.
    if (!vehicle && local && local->GetHealth() > 0 && held && !m_vehicleUseHeld)
    {
        IVehicle* nearest = nullptr;
        float distance = 8;
        const Vec3 pos = local->GetEntity()->GetWorldPos();
        IVehicleIteratorPtr vehicles = g_pGame->GetIGameFramework()->GetIVehicleSystem()->CreateVehicleIterator();
        while (IVehicle* other = vehicles ? vehicles->Next() : nullptr)
            if (!other->GetEntity()->IsHidden() && other->GetEntity()->GetWorldPos().GetDistance(pos) < distance)
            {
                nearest = other;
                distance = other->GetEntity()->GetWorldPos().GetDistance(pos);
            }
        if (nearest)
        {
            ScriptHandle offered;
            IScriptTable* script = local->GetEntity()->GetScriptTable();
            IEntity* target = script && script->GetValue("OnUseEntityId", offered) ? gEnv->pEntitySystem->GetEntity(EntityId(offered.n)) : nullptr;
            const EntityId lookAt = local->GetGameObject()->GetWorldQuery() ? local->GetGameObject()->GetWorldQuery()->GetLookAtEntityId() : 0;
            bool locked = false;
            if (IScriptTable* car = nearest->GetEntity()->GetScriptTable()) car->GetValue("CoopLocked", locked);
            // How far the view is turned away from the vehicle, seen from above.
            Vec3 view = gEnv->pSystem->GetViewCamera().GetViewdir(), way = nearest->GetEntity()->GetWorldPos() - pos;
            view.z = way.z = 0;
            view.NormalizeSafe();
            way.NormalizeSafe();
            // Where the player stands in the vehicle's own axes (right, ahead) and how far that is from its box.
            AABB box;
            nearest->GetEntity()->GetLocalBounds(box);
            const Vec3 at = nearest->GetEntity()->GetWorldTM().GetInverted() * pos;
            int free = 0;
            for (TVehicleSeatId id = 1; id <= TVehicleSeatId(nearest->GetSeatCount()); ++id)
                if (IVehicleSeat* seat = nearest->GetSeatById(id)) free += seat->GetPassenger() ? 0 : 1;
            CryLogAlways("[CrysisCoop] VEHICLE use on foot vehicle=%s distance=%.1f offered=%s lookat=%d seats=%d free=%d team=%d ask=%d locked=%d turned=%.0f pitch=%.0f off=%.1f at=%.1f,%.1f size=%.1f,%.1f frozen=%d down=%d spectator=%d", nearest->GetEntity()->GetName(), distance,
                target ? target->GetName() : "nothing", lookAt == nearest->GetEntityId() ? 1 : 0, int(nearest->GetSeatCount()), free,
                TakesTeammates(*nearest) ? 1 : 0, BoardableVehicle(*local) == nearest ? 1 : 0, locked ? 1 : 0, RAD2DEG(acos_tpl(clamp_tpl(view | way, -1.0f, 1.0f))),
                RAD2DEG(asin_tpl(clamp_tpl(gEnv->pSystem->GetViewCamera().GetViewdir().z, -1.0f, 1.0f))), sqrtf(box.GetDistanceSqr(at)), at.x, at.y, box.max.x, box.max.y,
                m_sceneFrozen ? 1 : 0, CCoopRevive::Downed(local->GetEntityId()) ? 1 : 0, int(local->GetSpectatorMode()));
        }
        IVehicle* board = BoardableVehicle(*local);
        m_boardVehicle = board ? board->GetEntityId() : 0;
        m_boardAt = gEnv->pTimer->GetCurrTime() + 0.4f;
    }
    if (m_boardVehicle && (!local || vehicle || local->GetHealth() <= 0)) m_boardVehicle = 0;
    if (m_boardVehicle && gEnv->pTimer->GetCurrTime() >= m_boardAt)
    {
        UseEntityParams params;
        params.entity = m_boardVehicle;
        params.index = kBoardVehicle;
        m_boardVehicle = 0;
        GetGameObject()->InvokeRMI(SvUseEntity(), params, eRMI_ToServer);
    }
    m_vehicleUseHeld = held;
}

void CCoopRules::SetVehicleLockFilter(bool enable, int channel)
{
    if (!channel) m_vehicleLockFilter = enable;
    FlowEventParams params;
    params.kind = eFlow_ActionFilter;
    params.text = "vehicle_no_seat_change_and_exit";
    params.arg = enable ? "1" : "0";
    GetGameObject()->InvokeRMI(ClFlowEvent(), params, channel ? eRMI_ToClientChannel : eRMI_ToAllClients, channel);
    if (!channel)
        CryLogAlways("[CrysisCoop] FLOW vehicle lock filter enable=%d", enable ? 1 : 0);
}

void CCoopRules::UpdateVehicleLockFilter()
{
    if (!gEnv->bClient || !m_coop || CoopMode::Ascension()) return;
    IActor* local = g_pGame->GetIGameFramework()->GetClientActor();
    const bool want = m_localVehicleLockFilter && local && local->GetLinkedVehicle() != nullptr;
    if (want == m_appliedVehicleLockFilter) return;
    if (IActionFilter* filter = g_pGame->Actions().FilterVehicleNoSeatChangeAndExit())
        filter->Enable(want);
    m_appliedVehicleLockFilter = want;
}

IMPLEMENT_RMI(CCoopRules, SvAirstrike)
{
    if (params.kind == eFlow_Credits)
    {
        // A player skipped the credits (the airstrike request channel carries it): everyone ends them.
        CryLogAlways("[CrysisCoop] CREDITS skip request received on the server (coop=%d text=%s)", m_coop ? 1 : 0, params.text.c_str());
        if (m_coop && gEnv->bServer && params.text == "skip")
        {
            SendFlowEvent(eFlow_Credits, "", "skip");
            CryLogAlways("[CrysisCoop] CREDITS skip broadcast to all clients");
        }
        return true;
    }
    if (params.kind == eFlow_Players)
    {
        const int channel = g_pGame->GetIGameFramework()->GetGameChannelId(pNetChannel);
        const string name = SplitPlayers::Clean(params.text.c_str()).text;
        m_playerNames[channel] = name;
        SetPlayerSuit(channel, atoi(params.arg.c_str()));
        IActor* actor = GetActorByChannelId(channel);
        CryLogAlways("[SplitScreen] Name of %s: %s", actor ? actor->GetEntity()->GetName() : "somebody", name.empty() ? "(none)" : name.c_str());
        return true;
    }
    if (params.kind == eFlow_Chat)
    {
        ChatFrom(g_pGame->GetIGameFramework()->GetGameChannelId(pNetChannel), params.arg);
        return true;
    }
    CoopAirstrikeServer(g_pGame->GetIGameFramework()->GetGameChannelId(pNetChannel), params.text);
    return true;
}

void CCoopRules::SendChat(const char* coded)
{
    FlowEventParams params;
    params.kind = eFlow_Chat;
    params.arg = coded;
    GetGameObject()->InvokeRMI(SvAirstrike(), params, eRMI_ToServer);
}

// Whatever a window sends is only text: who it is from comes from the connection, and it is cleaned and counted here again.
void CCoopRules::ChatFrom(int channel, const string& coded)
{
    if (!m_coop || !gEnv->bServer || !SplitScreen::CurrentTeam().online) return;
    IActor* actor = GetActorByChannelId(channel);
    const char* name = actor ? actor->GetEntity()->GetName() : "";
    if (strnicmp(name, "Player", 6) || name[6] < '1' || name[6] > '4' || name[7]) return;
    const SplitChat::Text text = SplitChat::Decode(coded.c_str());
    if (!text.text[0]) return;
    if (!m_chatLimits[channel].Take(SplitScreen::Seconds()))
    {
        if (SplitTest::Enabled()) CryLogAlways("[SplitTest] CHAT TOO MANY from %s", name);
        return;
    }
    char again[SplitChat::kCoded];
    SplitChat::Encode(text, again);
    SendFlowEvent(eFlow_Chat, string(name + 6), again);
}

void CCoopRules::TestForgeChat(EntityId other)
{
    GetGameObject()->InvokeRMI(SvRequestChatMessage(), ChatMessageParams(eChatToAll, other, 0, "forged", false), eRMI_ToServer);
}

void CCoopRules::SendChatMessage(EChatMessageType type, EntityId sourceId, EntityId targetId, const char* msg)
{
    if (!m_coop) CGameRules::SendChatMessage(type, sourceId, targetId, msg);
    else if (SplitTest::Enabled()) CryLogAlways("[SplitTest] CHAT the game's own message is not passed on");
}

int CCoopRules::s_receivedFlowEvents = 0;

IMPLEMENT_RMI(CCoopRules, ClFlowEvent)
{
    if (params.kind == eFlow_SeatCheck)
    {
        CheckOwnSeat(params.text, params.arg);
        return true;
    }
    if (params.kind == eFlow_ParkCheck)
    {
        CheckParked(params.text, params.arg);
        return true;
    }
    if (params.kind == eFlow_PlaceCheck)
    {
        CheckPlace(params.text, params.arg);
        return true;
    }
    if (params.kind == eFlow_Edge)
    {
        SplitScreen::EdgePanel& panel = SplitScreen::Edge();
        panel.seconds = atoi(params.arg.c_str());
        panel.at = SplitScreen::Seconds();
        return true;
    }
    if (params.kind == eFlow_StandCheck)
    {
        CheckStanding(params.text, params.arg);
        return true;
    }
    if (params.kind == eFlow_Players)
    {
        SplitScreen::SetPlayers(params.text.c_str());
        const int own = SplitScreen::Player();
        if (own >= 1 && own <= 4 && SplitScreen::Players().players[own - 1].in && SplitScreen::NameToSend(SplitScreen::Players().players[own - 1].known))
        {
            FlowEventParams answer;
            answer.kind = eFlow_Players;
            answer.text = SplitScreen::OwnName();
            answer.arg.Format("%d", SplitLook::Own());
            GetGameObject()->InvokeRMI(SvAirstrike(), answer, eRMI_ToServer);
        }
        return true;
    }
    if (params.kind == eFlow_Chat)
    {
        SplitChat::Receive(params.text.c_str(), params.arg.c_str());
        return true;
    }
    ++s_receivedFlowEvents;
    // Relays, progress and entity events can arrive every frame; a log line each stalls frames.
    if (!CoopMode::QuietLog())
        CryLogAlways("[CrysisCoop] FLOW client kind=%d text=%s arg=%s", params.kind, params.text.c_str(), params.arg.c_str());
    if (params.kind == eFlow_VTOLReset)
    {
        if (IEntity* entity = gEnv->pEntitySystem->FindEntityByName(params.text.c_str()))
            if (IVehicle* vehicle = g_pGame->GetIGameFramework()->GetIVehicleSystem()->GetVehicle(entity->GetId()))
            {
                // A reset throws out whoever sits in it, on this client only.
                bool occupied = false;
                for (TVehicleSeatId id = 1; params.arg == "empty" && id <= TVehicleSeatId(vehicle->GetSeatCount()); ++id)
                    if (IVehicleSeat* seat = vehicle->GetSeatById(id)) occupied = occupied || seat->GetPassenger() != 0;
                if (occupied) CryLogAlways("[CrysisCoop] VEHICLE %s is taken already: not reset", params.text.c_str());
                else vehicle->Reset(true);
                if (IVehicleMovement* movement = vehicle->GetMovement())
                {
                    movement->EnableMovementProcessing(true);
                    movement->DisableEngine(false);
                    movement->OnEvent(IVehicleMovement::eVME_WarmUpEngine, SVehicleMovementEventParams());
                }
            }
    }
    else if (params.kind == eFlow_GameToken)
    {
        auto* tokens = g_pGame->GetIGameFramework()->GetIGameTokenSystem();
        IGameToken* token = tokens->FindToken(params.text.c_str());
        if (!token) token = tokens->SetOrCreateToken(params.text.c_str(), TFlowInputData(params.arg));
        if (token) token->SetValueAsString(params.arg.c_str());
    }
    else if (params.kind == eFlow_Message && m_hud)
    {
        int x = 0, y = 0;
        float r = 1, g = 1, b = 1, timeout = 0;
        if (params.arg == "hide") m_hud->FadeOutBigOverlayFlashMessage();
        else if (sscanf(params.arg.c_str(), "%d,%d,%f,%f,%f,%f", &x, &y, &r, &g, &b, &timeout) == 6)
            m_hud->DisplayBigOverlayFlashMessage(CoopText::Localize(params.text.c_str()), timeout, x, y, ColorF(r, g, b, 1));
        else m_hud->DisplayOverlayFlashMessage(CoopText::Localize(params.text.c_str()));
        if (params.text == "@game_saved") m_hud->PlaySound(ESound_GameSaved);
    }
    else if (params.kind == eFlow_Line && gEnv->pSoundSystem)
    {
        PlayFlowLine(params.text, params.arg);
    }
    else if (params.kind == eFlow_LineStop)
    {
        StopFlowLines(atoi(params.text.c_str()));
    }
    else if (params.kind == eFlow_Dialog && gEnv->pSoundSystem)
    {
        PlayFlowDialog(params.text, params.arg);
    }
    else if (params.kind == eFlow_Hud && m_hud)
    {
        if (params.text == "Show") m_hud->Show(true);
        else if (params.text == "Hide") m_hud->Show(false);
        else if (params.text == "BootSeq") RebootHud();
        else if (params.text == "BreakSeq") BreakHud();
        else if (params.text == "Repair")
        {
            m_hudIsBroken = false;
            m_hudRebreakAt = -1;
            m_hudBreakFrames = -1;
            m_hud->BreakHUD(0);
            CryLogAlways("[CrysisCoop] HUD repaired after team fail");
        }
    }
    else if (params.kind == eFlow_Interference && m_hud)
    {
        float distortion = 0, displacement = 0, alpha = 0, decay = 0;
        if (sscanf(params.text.c_str(), "%f,%f,%f,%f", &distortion, &displacement, &alpha, &decay) == 4)
            m_hud->StartInterference(distortion, displacement, alpha, decay);
    }
    else if (params.kind == eFlow_SequenceStart && gEnv->pMovieSystem)
    {
        if (IAnimSequence* sequence = gEnv->pMovieSystem->FindSequence(params.text.c_str()))
        {
            // The team vote is the only way to skip a shared cutscene.
            sequence->SetFlags(sequence->GetFlags() | IAnimSequence::NO_ABORT);
            SaveSceneScreen(params.text);
            static_cast<CCoopGame*>(g_pGame)->SceneSounds().Watch(sequence);
            BridgeCharacterGaps(sequence);
            gEnv->pMovieSystem->PlaySequence(sequence, true);
            IAnimSequence* current = m_sceneClock.empty() ? nullptr : gEnv->pMovieSystem->FindSequence(m_sceneClock.c_str());
            // Ambient/prop loops can start while a cinematic is playing. Keep
            // correcting the cinematic's clock; otherwise its lights and camera
            // drift behind effects that still arrive on the server's timeline.
            const bool follow = !current || !gEnv->pMovieSystem->IsPlaying(current) ||
                !(current->GetFlags() & IAnimSequence::CUT_SCENE) || (sequence->GetFlags() & IAnimSequence::CUT_SCENE);
            // The scene runs by this client's own clock from here. Its estimate of the
            // server's clock is still converging after a level load and gains seconds
            // over the opening scene; followed, it jumped the movie ahead time and again.
            if (follow)
            {
                m_sceneClock = params.text;
                m_sceneStart = gEnv->pTimer->GetAsyncCurTime();
                m_sceneHold = 0;
            }
            if (params.arg.find(',') != string::npos)
            {
                const Range range = sequence->GetTimeRange();
                const float elapsed = g_pGame->GetIGameFramework()->GetServerTime().GetSeconds() - (float)atof(params.arg.c_str());
                // A looping scene (a lift's idle) has gone round since it started.
                const float length = range.end - range.start;
                const float run = (sequence->GetFlags() & IAnimSequence::ORT_LOOP) && length > 0 ? fmodf(max(elapsed, 0.0f), length) : elapsed;
                const float joined = clamp_tpl(range.start + run, range.start, range.end - 0.01f);
                gEnv->pMovieSystem->SetPlayingTime(sequence, joined);
                if (follow) m_sceneStart -= joined - range.start;
                CryLogAlways("[CrysisCoop] FLOW scene joined name=%s elapsed=%.3f", params.text.c_str(), elapsed);
            }
        }
        CoopSceneEvent(params.text, true, false);
    }
    else if (params.kind == eFlow_SequenceStop)
    {
        if (gEnv->pMovieSystem && (params.arg == "Aborted" || params.arg == "Skipped"))
            static_cast<CCoopGame*>(g_pGame)->SceneSounds().Finish(gEnv->pMovieSystem->FindSequence(params.text.c_str()), true);
        if (gEnv->pMovieSystem) gEnv->pMovieSystem->StopSequence(params.text.c_str());
        if (params.text == m_sceneClock) m_sceneClock.clear();
        UpdateSceneTeam();
        // A skip or a stop is Aborted and Done, as on the server: the client graphs end
        // their scene's depth of field, blur and shake on Done.
        const bool skipped = params.arg == "Skipped";
        const bool aborted = params.arg == "Aborted" || skipped;
        CoopSceneEvent(params.text, false, aborted);
        if (aborted) CoopSceneEvent(params.text, false, false);
        if (skipped) RestoreSceneScreen(params.text);
        else m_sceneScreens.erase(params.text);
    }
    else if (params.kind == eFlow_EntityEvent)
    {
        IEntity* entity = EntityByGuid(params.text);
        // A scene's actor, out of sight but still in the world (CCoopSceneEvents).
        if (entity && (params.arg == "CoopDraw" || params.arg == "CoopNoDraw"))
        {
            const bool draw = params.arg == "CoopDraw";
            // Not Hide(): it drops physics and the net stream. The actor's third-person
            // weapon, holstered items and accessories are their own render nodes, so
            // UpdateSceneTeam suppresses all of them, like a teammate during a scene.
            if (g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(entity->GetId()))
            {
                if (draw) m_noDrawActors.erase(entity->GetId());
                else m_noDrawActors.insert(entity->GetId());
                UpdateSceneTeam();
            }
            else entity->SetSlotFlags(0, draw ? entity->GetSlotFlags(0) | ENTITY_SLOT_RENDER : entity->GetSlotFlags(0) & ~ENTITY_SLOT_RENDER);
            return true;
        }
        string name = params.arg, type, value;
        const size_t typeAt = name.find('\x1f');
        if (typeAt != string::npos)
        {
            const size_t valueAt = name.find('\x1f', typeAt + 1);
            type = name.substr(typeAt + 1, valueAt == string::npos ? string::npos : valueAt - typeAt - 1);
            if (valueAt != string::npos) value = name.substr(valueAt + 1);
            name = name.substr(0, typeAt);
        }
        const string method = "Event_" + name;
        if (entity && entity->GetScriptTable() && entity->GetScriptTable()->GetValueType(method.c_str()) == svtFunction)
        {
            SmartScriptTable clientTable;
            if (entity->GetScriptTable()->GetValue("Client", clientTable))
            {
                SmartScriptTable serverTable;
                if (!clientTable->GetValueType("OnUpdate") && entity->GetScriptTable()->GetValue("Server", serverTable))
                {
                    HSCRIPTFUNCTION onUpdate = nullptr;
                    if (serverTable->GetValue("OnUpdate", onUpdate))
                    {
                        clientTable->SetValue("OnUpdate", onUpdate);
                        gEnv->pScriptSystem->ReleaseFunc(onUpdate);
                    }
                }
            }
            // As the original entity node: the flow event's handler with the value that
            // reached its port, converted to the event's type (SoundEventSpot's Stop
            // and Enable, a Light's Active, an AmbientVolume's Radius). Called bare,
            // the handler saw neither sender nor value: Stop never stopped a sound.
            // An input and an output may share a name (MusicThemeSelector's Reset).
            IEntityClass* entityClass = entity->GetClass();
            int input = -1;
            for (int i = 0; !type.empty() && input < 0 && i < entityClass->GetEventCount(); ++i)
            {
                const IEntityClass::SEventInfo info = entityClass->GetEventInfo(i);
                if (!info.bOutput && info.name && !stricmp(info.name, name.c_str())) input = i;
            }
            auto* script = static_cast<IEntityScriptProxy*>(entity->GetProxy(ENTITY_PROXY_SCRIPT));
            if (input >= 0 && script)
            {
                const IEntityClass::SEventInfo info = entityClass->GetEventInfo(input);
                CallEntityEvent(*script, info.name, info.type, atoi(type.c_str()), value);
            }
            else
                Script::CallMethod(entity->GetScriptTable(), method.c_str());
            if (!CoopMode::QuietLog())
                CryLogAlways("[CrysisCoop] FLOW entity event client entity=%s class=%s event=%s value=%s", entity->GetName(),
                    entity->GetClass()->GetName(), name.c_str(), type.empty() ? "-" : value.c_str());
        }
    }
    else if (params.kind == eFlow_Progress && m_hud)
    {
        // "Show" carries x,y,top,locking and the text; anything else is the progress, -1 hiding it.
        int x = 0, y = 0, top = 0, locking = 0, text = 0;
        if (params.text == "Show" && sscanf(params.arg.c_str(), "%d,%d,%d,%d,%n", &x, &y, &top, &locking, &text) == 4 && text)
            m_hud->ShowProgress(0, true, x, y, params.arg.c_str() + text, top != 0, locking != 0);
        else if (params.text != "Show")
            m_hud->ShowProgress(atoi(params.text.c_str()));
    }
    else if (params.kind == eFlow_Material)
    {
        IEntity* entity = EntityByGuid(params.text);
        if (IMaterial* material = entity ? gEnv->p3DEngine->GetMaterialManager()->LoadMaterial(params.arg.c_str()) : nullptr)
            entity->SetMaterial(material);
    }
    else if (params.kind == eFlow_NanoMaterial)
    {
        int mode = -1, asian = 0;
        if (sscanf(params.arg.c_str(), "%d,%d", &mode, &asian) == 2)
            SetNanoMaterial(EntityByGuid(params.text), mode, asian != 0);
    }
    else if (params.kind == eFlow_MaterialParam)
    {
        IEntity* entity = EntityByGuid(params.text);
        const bool applied = entity && ApplyMaterialParam(entity, params.arg);
        if (!CoopMode::QuietLog())
            CryLogAlways("[CrysisCoop] FLOW material param client entity=%s applied=%d", entity ? entity->GetName() : "-", applied ? 1 : 0);
    }
    else if (params.kind == eFlow_MusicLogic && g_pGame->GetIGameFramework()->GetMusicLogic())
    {
        IMusicLogic* logic = g_pGame->GetIGameFramework()->GetMusicLogic();
        static const struct { const char* port; EMusicLogicEvents event; } events[] =
        {
            { "SetAI", eMUSICLOGICEVENT_SET_AI }, { "AddAI", eMUSICLOGICEVENT_CHANGE_AI },
            { "SetPlayer", eMUSICLOGICEVENT_SET_PLAYER }, { "AddPlayer", eMUSICLOGICEVENT_CHANGE_PLAYER },
            { "SetGame", eMUSICLOGICEVENT_SET_GAME }, { "AddGame", eMUSICLOGICEVENT_CHANGE_GAME },
            { "SetChange", eMUSICLOGICEVENT_SET_ALLOWCHANGE }, { "AddChange", eMUSICLOGICEVENT_CHANGE_ALLOWCHANGE },
            { "SetMultiplier", eMUSICLOGICEVENT_SET_MULTIPLIER }, { "SetAIMultiplier", eMUSICLOGICEVENT_SET_AI_MULTIPLIER },
        };
        if (params.text == "Start") logic->Start();
        else if (params.text == "Stop") logic->Stop();
        else for (const auto& entry : events)
            if (params.text == entry.port) logic->SetEvent(entry.event, (float)atof(params.arg.c_str()));
    }
    else if (params.kind == eFlow_SuitMode)
    {
        // NanoSuit:ModeControl on this client's own suit; its quick menu is the client's HUD.
        static const ENanoMode modes[] = { NANOMODE_SPEED, NANOMODE_DEFENSE, NANOMODE_STRENGTH, NANOMODE_CLOAK };
        auto* player = static_cast<CPlayer*>(g_pGame->GetIGameFramework()->GetClientActor());
        CNanoSuit* suit = player ? player->GetNanoSuit() : nullptr;
        const int index = atoi(params.arg.c_str());
        // NanoSuit:NanoSuit: the client owns its suit's mode (ASPECT_NANO_SUIT_SETTING).
        if (suit && params.text == "Select" && index >= 0 && index < NANOMODE_LAST) suit->SetMode(ENanoMode(index));
        else if (suit && params.text == "Energy")
        {
            CryLogAlways("[CrysisCoop] FLOW suit energy=%s (client)", params.arg.c_str());
            suit->SetSuitEnergy((float)atof(params.arg.c_str()));
        }
        else if (suit && params.text == "CloakLevel") suit->SetCloakLevel(ENanoCloakMode(index));
        else if (suit && index >= 0 && index < 4)
        {
            if (params.text == "Add") suit->ActivateMode(modes[index], true);
            else if (params.text == "Remove") suit->ActivateMode(modes[index], false);
            else if (params.text == "SetDefect") suit->SetModeDefect(modes[index], true);
            else if (params.text == "Repair") suit->SetModeDefect(modes[index], false);
        }
    }
    else if (params.kind == eFlow_CameraShake) ApplyCameraShake(params.text);
    else if (params.kind == eFlow_Relay) CoopClientRelay(params.text, params.arg);
    else if (params.kind == eFlow_ItemAnimation) ApplyItemAnimation(params.text, params.arg == "1");
    else if (params.kind == eFlow_Fade) ApplyFade(params.text, params.arg);
    else if (params.kind == eFlow_Collider)
    {
        if (params.arg.empty()) ApplyPlayerColliders(atoi(params.text.c_str()));
        else SetActorCollider(EntityByGuid(params.arg), atoi(params.text.c_str()));
    }
    else if (params.kind == eFlow_Airstrike) CoopAirstrikeClient(m_hud, params.text, params.arg);
    else if (params.kind == eFlow_PlayerLink) ApplyPlayerLink(params.text, params.arg);
    else if (params.kind == eFlow_VehicleTransition)
    {
        auto resolve = [](const string& guidHex, const string& name) -> IEntity* {
            EntityGUID guid = 0;
            if (!guidHex.empty() && sscanf(guidHex.c_str(), "%llx", &guid) == 1 && guid)
                if (EntityId id = gEnv->pEntitySystem->FindEntityByGuid(guid))
                    if (IEntity* e = gEnv->pEntitySystem->GetEntity(id)) return e;
            return !name.empty() ? gEnv->pEntitySystem->FindEntityByName(name.c_str()) : nullptr;
        };
        const int aBar = params.text.find('|');
        const string aGuid = aBar >= 0 ? params.text.substr(0, aBar) : params.text;
        const string aName = aBar >= 0 ? params.text.substr(aBar + 1) : string();
        IEntity* actorEnt = resolve(aGuid, aName);
        int b1 = params.arg.find('|');
        int b2 = b1 >= 0 ? params.arg.find('|', b1 + 1) : -1;
        int b3 = b2 >= 0 ? params.arg.find('|', b2 + 1) : -1;
        int b4 = b3 >= 0 ? params.arg.find('|', b3 + 1) : -1;
        if (actorEnt && IsCoopGrunt(actorEnt) && b1 >= 0 && b2 >= 0 && b3 >= 0 && b4 >= 0)
        {
            IEntity* vehEnt = resolve(params.arg.substr(0, b1), params.arg.substr(b1 + 1, b2 - b1 - 1));
            const uint8 seat = uint8(atoi(params.arg.substr(b2 + 1, b3 - b2 - 1).c_str()));
            const uint8 mode = uint8(atoi(params.arg.substr(b3 + 1, b4 - b3 - 1).c_str()));
            const uint8 seq = uint8(atoi(params.arg.substr(b4 + 1).c_str()));
            if (IActor* actor = g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(actorEnt->GetId()))
                if (!actor->IsPlayer())
                    static_cast<CCoopGrunt*>(actor)->OnClientVehicleTransition(vehEnt ? vehEnt->GetId() : 0, seat, mode, seq);
        }
        return true;
    }
    else if (params.kind == eFlow_Rotate)
    {
        Rotation rotation;
        IEntity* entity = EntityByGuid(params.text);
        if (entity && sscanf(params.arg.c_str(), "%f,%f,%f,%f,%f,%f,%f,%f,%f", &rotation.from.w, &rotation.from.v.x, &rotation.from.v.y,
                &rotation.from.v.z, &rotation.target.w, &rotation.target.v.x, &rotation.target.v.y, &rotation.target.v.z, &rotation.time) == 9)
        {
            rotation.from.Normalize();
            rotation.target.Normalize();
            m_rotations[entity->GetId()] = rotation;
        }
        return true;
    }
    else if (params.kind == eFlow_Transform || params.kind == eFlow_VTOLPlace || params.kind == eFlow_ActorBeam)
    {
        QuatT transform;
        IEntity* entity = EntityByGuid(params.text);
        if (entity) m_rotations.erase(entity->GetId());
        if (entity && sscanf(params.arg.c_str(), "%f,%f,%f,%f,%f,%f,%f", &transform.t.x, &transform.t.y, &transform.t.z,
                &transform.q.w, &transform.q.v.x, &transform.q.v.y, &transform.q.v.z) == 7)
        {
            entity->SetWorldTM(Matrix34::Create(entity->GetScale(), transform.q.GetNormalized(), transform.t));
            if (params.kind == eFlow_ActorBeam)
                if (IActor* actor = g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(entity->GetId()))
                    if (IAnimatedCharacter* character = static_cast<CActor*>(actor)->GetAnimatedCharacter())
                    {
                        character->ForceTeleportAnimationToEntity();
                        character->ForceRefreshPhysicalColliderMode();
                        // The refreshed living body is pushed out of the seat it was
                        // beamed into and stays there once the scene stops its
                        // collisions and gravity (Prophet 10 cm above the suit chair
                        // on clients). Put it where the server has it.
                        if (IPhysicalEntity* physics = entity->GetPhysics())
                        {
                            pe_params_pos place;
                            place.pos = transform.t;
                            place.q = transform.q.GetNormalized();
                            physics->SetParams(&place);
                        }
                        if (!CoopMode::QuietLog())
                            CryLogAlways("[CrysisCoop] SCENE actor beam entity=%s z=%.3f target=%.3f", entity->GetName(),
                                entity->GetWorldPos().z, transform.t.z);
                    }
            if (params.kind == eFlow_VTOLPlace && entity->GetPhysics())
            {
                pe_action_set_velocity velocity;
                velocity.v = velocity.w = Vec3(ZERO);
                entity->GetPhysics()->Action(&velocity);
            }
        }
        return true;
    }
    else if (params.kind == eFlow_Credits)
    {
        // The campaign is over: the end credits roll full screen for every player.
        if (m_creditsStart <= 0) m_creditsStart = SplitScreen::Seconds();
        if (params.arg == "skip") { m_creditsSkipped = true; CryLogAlways("[CrysisCoop] CREDITS skipped by a player"); }
        else CryLogAlways("[CrysisCoop] CREDITS start");
        return true;
    }
    else if (params.kind == eFlow_TestGun)
    {
        SplitTest::Gun(params.text);
        return true;
    }
    else if (params.kind == eFlow_TestKeys)
    {
        SplitTest::Keys();
        return true;
    }
    else if (params.kind == eFlow_TestSwap)
    {
        // Both players' windows ask for the same swap in the same moment, as if each had dropped a pad.
        int a = 0, b = 0;
        const SplitScreen::Team& team = SplitScreen::CurrentTeam();
        if (sscanf(params.text.c_str(), "%d %d", &a, &b) != 2 || a < 1 || a > 4 || b < 1 || b > 4) return true;
        if (!team.seq || (SplitScreen::Player() != a && SplitScreen::Player() != b)) return true;
        int pads[4];
        for (int p = 0; p < 4; ++p) pads[p] = team.players[p].in ? team.players[p].pad : -1;
        std::swap(pads[a - 1], pads[b - 1]);
        CryLogAlways("[SplitTest] SWAP asked=%d", SplitScreen::RequestPads(pads) ? 1 : 0);
        return true;
    }
    else if (params.kind == eFlow_TestSubtitle)
    {
        const bool show = params.arg == "on";
        if (m_hud) m_hud->ShowSubtitle("split_test", show);
        ICVar* subtitles = gEnv->pConsole->GetCVar("hud_subtitles");
        CryLogAlways("[SplitTest] SUBTITLE %s (hud=%d hud_subtitles=%d)", show ? "on" : "off", m_hud ? 1 : 0, subtitles ? subtitles->GetIVal() : -1);
        return true;
    }
    else if (params.kind == eFlow_TestSync)
    {
        if (params.text == "memory") SplitTest::Memory(params.arg.c_str());
        else if (params.text == "enemy") SplitTest::Enemy(params.arg.c_str());
        else SplitTest::Sync(float(atof(params.arg.c_str())));
        return true;
    }
    else if (params.kind == eFlow_TestLook)
    {
        SplitTest::Look(params.text, params.arg);
        return true;
    }
    else if (params.kind == eFlow_TestBack)
    {
        SplitTest::HoldBack(params.text, params.arg);
        return true;
    }
    else if (params.kind == eFlow_TestSpeed)
    {
        SplitTest::Speed(params.text);
        return true;
    }
    else if (params.kind == eFlow_VehiclePrompt)
    {
        // Seat locks exist on the server only; without this a client offers ENTER on a locked vehicle.
        // The server repeats it every 10 s: nothing to run when the vehicle is marked already.
        IEntity* marked = gEnv->pEntitySystem->FindEntityByName(params.text.c_str());
        bool locked = false;
        if (marked && marked->GetScriptTable()) marked->GetScriptTable()->GetValue("CoopLocked", locked);
        if (!marked || locked == (params.arg == "1")) return true;
        string code;
        code.Format("local e=System.GetEntityByName(\"%s\") if e then if %s then if not e.CoopLocked then e.CoopLocked=true "
            "e.CoopIsUsable=rawget(e,\"IsUsable\") e.IsUsable=function() return 0 end end elseif e.CoopLocked then "
            "e.CoopLocked=nil e.IsUsable=e.CoopIsUsable end end", params.text.c_str(), params.arg == "1" ? "true" : "false");
        gEnv->pScriptSystem->ExecuteBuffer(code.c_str(), code.size());
    }
    else if (params.kind == eFlow_VehicleLeave)
    {
        // The server let a player out of a vehicle. A split window whose own copy of the exit
        // is blocked (a teammate stands there) would keep its player in the seat: leave too.
        // Names identify players only in split-screen (PlayerN); online they may repeat.
        CActor* local = static_cast<CActor*>(g_pGame->GetIGameFramework()->GetClientActor());
        IVehicle* vehicle = local ? local->GetLinkedVehicle() : nullptr;
        if (!SplitScreen::Enabled() || !vehicle || params.text != local->GetEntity()->GetName()) return true;
        Vec3 pos(ZERO);
        sscanf(params.arg.c_str(), "%f,%f,%f", &pos.x, &pos.y, &pos.z);
        CryLogAlways("[CrysisCoop] VEHICLE leave from server player=%s vehicle=%s pos=%.2f,%.2f,%.2f",
            params.text.c_str(), vehicle->GetEntity()->GetName(), pos.x, pos.y, pos.z);
        if (IVehicleSeat* seat = vehicle->GetSeatForPassenger(local->GetEntityId())) seat->Exit(false, true);
        if (local->GetLinkedVehicle()) local->LinkToVehicle(0);
        if (!pos.IsZero())
        {
            Matrix34 tm = local->GetEntity()->GetWorldTM();
            tm.SetTranslation(pos);
            local->GetEntity()->SetWorldTM(tm);
        }
        return true;
    }
    else if (params.kind == eFlow_ActionFilter)
    {
        if (params.text == "vehicle_no_seat_change_and_exit")
        {
            m_localVehicleLockFilter = (params.arg == "1");
            UpdateVehicleLockFilter();
        }
        return true;
    }
    else if (params.kind == eFlow_Staging)
    {
        // As Game:PlayerStaging does for the local player.
        auto* player = static_cast<CPlayer*>(g_pGame->GetIGameFramework()->GetClientActor());
        Vec3 dir(ZERO);
        float yaw = 0, pitch = 0;
        int lock = 0, stance = STANCE_NULL;
        if (player && sscanf(params.text.c_str(), "%f,%f,%f,%f,%f,%d,%d", &dir.x, &dir.y, &dir.z, &yaw, &pitch, &lock, &stance) == 7)
        {
            CPlayer::SStagingParams staging;
            staging.vLimitDir = dir.GetNormalizedSafe(ZERO);
            staging.vLimitRangeH = DEG2RAD(yaw);
            staging.vLimitRangeV = DEG2RAD(pitch);
            staging.bLocked = lock != 0;
            staging.stance = stance < STANCE_NULL || stance >= STANCE_LAST ? STANCE_NULL : EStance(stance);
            const bool active = staging.bLocked || (!staging.vLimitDir.IsZero() && !iszero(staging.vLimitRangeH) && !iszero(staging.vLimitRangeV));
            player->StagePlayer(active, &staging);
            m_localStaged = active && staging.bLocked;
            UpdateSeatFreeze();
    UpdateVehicleLockFilter();
            UpdateSceneTeam();
        }
    }
    return true;
}

void CCoopRules::LinkTeam(EntityId id, int drawPlayer, bool keepTransform)
{
    IEntity* target = id ? gEnv->pEntitySystem->GetEntity(id) : nullptr;
    if (id && !target) return;
    m_teamLink.clear();
    if (target) m_teamLink.Format("%llx", target->GetGuid());
    m_teamLinkOptions.Format("%d,%d", drawPlayer, keepTransform ? 1 : 0);
    std::map<int, CActor*> players;
    IActorIteratorPtr actors = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
    while (IActor* actor = actors->Next())
        if (actor->IsPlayer() && (actor->GetHealth() > 0 || !target))
            players[actor->GetChannelId()] = static_cast<CActor*>(actor);
    int index = 0;
    for (const auto& player : players) LinkPlayer(*player.second, target, index++, drawPlayer, keepTransform);
    SendFlowEvent(eFlow_PlayerLink, m_teamLink, m_teamLinkOptions);
}

void CCoopRules::ApplyPlayerLink(const string& guid, const string& options)
{
    // A joining client's ClRevive can follow the scene snapshot. Keep the link
    // request and restore it after that normal revive resets the actor.
    m_teamLink = guid;
    m_teamLinkOptions = options;
    if (guid.empty()) m_localLinkHidden = false;
    auto* local = static_cast<CActor*>(g_pGame->GetIGameFramework()->GetClientActor());
    IEntity* target = guid.empty() ? nullptr : EntityByGuid(guid);
    int drawPlayer = 0, keepTransform = 1;
    if (!local || (!guid.empty() && (local->GetHealth() <= 0 || !target)) || sscanf(options.c_str(), "%d,%d", &drawPlayer, &keepTransform) != 2) return;
    int index = 0;
    IActorIteratorPtr actors = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
    while (IActor* actor = actors->Next())
        if (actor->IsPlayer() && actor->GetHealth() > 0 && actor->GetChannelId() < local->GetChannelId()) ++index;
    LinkPlayer(*local, target, index, drawPlayer, keepTransform != 0);
    m_localLinkHidden = local->GetActorStats() && local->GetActorStats()->isHidden;
    UpdateSceneTeam();
}

void CCoopRules::SendPlayerLink(int channel)
{
    CActor* player = GetActorByChannelId(channel);
    IEntity* target = EntityByGuid(m_teamLink);
    int drawPlayer = 0, keepTransform = 1, index = 0;
    if (!player || player->GetHealth() <= 0 || !target ||
        sscanf(m_teamLinkOptions.c_str(), "%d,%d", &drawPlayer, &keepTransform) != 2) return;
    IActorIteratorPtr actors = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
    while (IActor* actor = actors->Next())
        if (actor->IsPlayer() && actor->GetHealth() > 0 && actor->GetChannelId() < channel) ++index;
    LinkPlayer(*player, target, index, drawPlayer, keepTransform != 0);
    FlowEventParams params;
    params.kind = eFlow_PlayerLink;
    params.text = m_teamLink;
    params.arg = m_teamLinkOptions;
    GetGameObject()->InvokeRMI(ClFlowEvent(), params, eRMI_ToClientChannel, channel);
}

// The patched campaign scripts submit use to the authoritative mission graph.
// InteractiveEntity also repeats its local effects on both clients.
void CCoopRules::UpdateUse()
{
    IScriptTable* script = GetEntity()->GetScriptTable();
    if (!script) return;
    SmartScriptTable request;
    if (!gEnv->bServer && script->GetValue("coopUseRequest", request))
    {
        script->SetToNull("coopUseRequest");
        UseEntityParams params;
        ScriptHandle id;
        if (!request->GetValue("id", id) || !id.n) return;
        params.entity = EntityId(id.n);
        request->GetValue("index", params.index);
        GetGameObject()->InvokeRMI(SvUseEntity(), params, eRMI_ToServer);
        IEntity* entity = gEnv->pEntitySystem->GetEntity(params.entity);
        CryLogAlways("[CrysisCoop] USE request entity=%s", entity ? entity->GetName() : "");
    }
    SmartScriptTable used;
    if (!gEnv->bServer || !script->GetValue("coopUsed", used)) return;
    for (int i = 1; i <= used->Count(); ++i)
    {
        ScriptHandle id;
        IEntity* entity = used->GetAt(i, id) ? gEnv->pEntitySystem->GetEntity(EntityId(id.n)) : nullptr;
        if (!entity) continue;
        string guid;
        guid.Format("%llx", entity->GetGuid());
        SendFlowEvent(eFlow_EntityEvent, guid, "CoopUsed");
        CryLogAlways("[CrysisCoop] USE done entity=%s", entity->GetName());
    }
    script->SetToNull("coopUsed");
}

IMPLEMENT_RMI(CCoopRules, SvUseEntity)
{
    const int channel = g_pGame->GetIGameFramework()->GetGameChannelId(pNetChannel);
    CActor* actor = GetActorByChannelId(channel);
    IEntity* entity = gEnv->pEntitySystem->GetEntity(params.entity);
    if (params.index == kMateSeat)
    {
        // The same for somebody else, seen wrong in this player's window. Not a driver on the way, and seldom: they notice it.
        CActor* mate = m_coop ? GetActorByEntityId(params.entity) : nullptr;
        IVehicle* vehicle = mate && mate->IsPlayer() && mate->GetHealth() > 0 ? mate->GetLinkedVehicle() : nullptr;
        IVehicleSeat* seat = vehicle ? vehicle->GetSeatForPassenger(mate->GetEntityId()) : nullptr;
        const float now = gEnv->pTimer->GetCurrTime();
        if (!seat || SceneHolding() || m_seatReturns.count(mate->GetEntityId())) return true;
        if (seat->IsDriver() && vehicle->GetStatus().speed > 1) return true;
        auto last = m_seatedAgain.find(mate->GetEntityId());
        if (last != m_seatedAgain.end() && now >= last->second && now - last->second < 30) return true;
        const SeatReturn again = { vehicle->GetEntityId(), seat->GetSeatId(), now + 0.5f, now + 5, true };
        const bool out = !LetsOutHurt(*vehicle) ? false : seat->Exit(false, true);   // nobody is put out in the air, on the water or in a scripted ride
        if (out)
        {
            m_seatReturns[mate->GetEntityId()] = again;
            m_seatedAgain[mate->GetEntityId()] = now;
        }
        CryLogAlways("[CrysisCoop] VEHICLE another window has %s wrong in %s seat=%d: seated again (out=%d)", mate->GetEntity()->GetName(), vehicle->GetEntity()->GetName(), int(again.seat), out ? 1 : 0);
        return true;
    }
    if (params.index == kSeatLost)
    {
        // Out and in again, so that the seat reaches every client once more.
        IVehicle* vehicle = m_coop && actor && actor->GetHealth() > 0 ? actor->GetLinkedVehicle() : nullptr;
        IVehicleSeat* seat = vehicle ? vehicle->GetSeatForPassenger(actor->GetEntityId()) : nullptr;
        if (!seat || SceneHolding() || m_seatReturns.count(actor->GetEntityId())) return true;
        const float now = gEnv->pTimer->GetCurrTime();
        const SeatReturn again = { vehicle->GetEntityId(), seat->GetSeatId(), now + 0.5f, now + 5, true };
        const bool out = seat->Exit(false, true);
        if (out) m_seatReturns[actor->GetEntityId()] = again;
        CryLogAlways("[CrysisCoop] VEHICLE seat lost on the client of %s: seated again in %s seat=%d (out=%d)", actor->GetEntity()->GetName(),
            vehicle->GetEntity()->GetName(), int(again.seat), out ? 1 : 0);
        return true;
    }
    if (params.index == kBoardVehicle)
    {
        IVehicle* vehicle = m_coop && entity ? g_pGame->GetIGameFramework()->GetIVehicleSystem()->GetVehicle(params.entity) : nullptr;
        const bool in = actor && vehicle && BoardVehicle(*actor, *vehicle);
        CryLogAlways("[CrysisCoop] VEHICLE board request player=%s vehicle=%s seated=%d", actor ? actor->GetEntity()->GetName() : "", entity ? entity->GetName() : "", in ? 1 : 0);
        return true;
    }
    // Validate the server's current usable state too: a second client's queued
    // press must not restart a scene after its graph has disabled the door.
    IScriptTable* target = entity ? entity->GetScriptTable() : nullptr;
    AABB bounds;
    if (entity) entity->GetWorldBounds(bounds);
    int usable = 0;
    bool valid = actor && actor->GetHealth() > 0 && entity && !entity->IsHidden() && target &&
        target->GetValueType("CoopCanUse") == svtFunction &&
        bounds.GetDistanceSqr(actor->GetEntity()->GetWorldPos()) < UseReach * UseReach;
    if (valid)
    {
        IScriptSystem* scripts = gEnv->pScriptSystem;
        valid = scripts->BeginCall(target, "CoopCanUse");
        if (valid)
        {
            scripts->PushFuncParam(target);
            valid = scripts->EndCall(usable) && usable > 0;
        }
    }
    CryLogAlways("[CrysisCoop] USE server channel=%d entity=%s valid=%d", channel, entity ? entity->GetName() : "", valid ? 1 : 0);
    if (valid) Script::CallMethod(target, "OnUsed", actor->GetEntity()->GetScriptTable(), params.index);
    return true;
}

void CCoopRules::SendReviveHold(const CCoopRevive::HoldParams& params)
{
    GetGameObject()->InvokeRMI(SvReviveHold(), params, eRMI_ToServer);
}

IMPLEMENT_RMI(CCoopRules, SvReviveHold)
{
    m_revive.ReceiveHold(g_pGame->GetIGameFramework()->GetGameChannelId(pNetChannel), params, *this);
    return true;
}

// A cutscene plays for the whole team, where the player who started it stands.
void CCoopRules::GatherPlayers()
{
    ScriptHandle leaderId;
    IScriptTable* script = GetEntity()->GetScriptTable();
    IEntity* leader = script && script->GetValue("coopLastEnter", leaderId) ?
        gEnv->pEntitySystem->GetEntity(EntityId(leaderId.n)) : nullptr;
    if (!leader) return;
    int offset = 0;
    for (int channel : m_joinedChannels)
    {
        CActor* actor = GetActorByChannelId(channel);
        if (!actor || actor->GetEntity() == leader || actor->GetHealth() <= 0) continue;
        offset += 3;
        if (actor->GetEntity()->GetWorldPos().GetDistance(leader->GetWorldPos()) < 15) continue;
        const Vec3 position = leader->GetWorldPos() + Vec3(float(offset), 0, 0.15f);
        MovePlayer(actor, position, Ang3(leader->GetWorldRotation()));
        CryLogAlways("[CrysisCoop] FLOW gather channel=%d x=%.3f y=%.3f z=%.3f", channel, position.x, position.y, position.z);
    }
}

void CCoopRules::HoldScenePlayers(bool hold)
{
    if (!gEnv->bServer) return;
    m_sceneHoldCount = max(0, m_sceneHoldCount + (hold ? 1 : -1));
    if (!m_sceneHoldCount) m_sceneAnchors.clear();
    CryLogAlways("[CrysisCoop] SCENE hold active=%d", m_sceneHoldCount);
}

// What the server places during a held scene (its gather, the scene's beam) is
// where that player stays.
void CCoopRules::MovePlayer(CActor* actor, const Vec3& pos, const Ang3& angles)
{
    CGameRules::MovePlayer(actor, pos, angles);
    if (m_sceneHoldCount > 0 && actor && gEnv->bServer)
        m_sceneAnchors[actor->GetEntityId()] = { pos, gEnv->pTimer->GetCurrTime() };
}

// The source's player stands where the scene put it until the scene ends. A co-op
// client owns its player's position: one whose input went on (a key held through the
// scene's start, or released in a window in the background) ran through Island's
// scenes into the triggers that follow them (the next patrol, its dialog) and into
// the frozen ship, which shattered. The server puts such a player back.
void CCoopRules::UpdateSceneHold()
{
    if (m_sceneHoldCount <= 0) return;
    // Seats and links move the team on purpose.
    if (!m_staging.empty() || !m_teamLink.empty()) return;
    const float now = gEnv->pTimer->GetCurrTime();
    IActorIteratorPtr actors = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
    while (IActor* next = actors->Next())
    {
        if (!next->IsPlayer()) continue;
        CActor* actor = static_cast<CActor*>(next);
        const EntityId id = actor->GetEntityId();
        const uint8 spectator = actor->GetSpectatorMode();
        if (actor->GetHealth() <= 0 || actor->GetLinkedEntity() || actor->GetLinkedVehicle() ||
            (spectator >= CActor::eASM_FirstMPMode && spectator <= CActor::eASM_LastMPMode))
        {
            m_sceneAnchors.erase(id);
            continue;
        }
        const Vec3 pos = actor->GetEntity()->GetWorldPos();
        auto anchor = m_sceneAnchors.find(id);
        if (anchor == m_sceneAnchors.end())
        {
            m_sceneAnchors[id] = { pos, now };
            continue;
        }
        // The client takes a move a moment later; until then it still reports where it was.
        if (now - anchor->second.since < 1.5f) continue;
        const Vec3 drift = pos - anchor->second.pos;
        if (Vec2(drift.x, drift.y).GetLength() < 1.0f) continue;
        CGameRules::MovePlayer(actor, anchor->second.pos, Ang3(actor->GetEntity()->GetWorldRotation()));
        anchor->second.since = now;
        CryLogAlways("[CrysisCoop] SCENE hold returned channel=%u drift=%.2f x=%.3f y=%.3f z=%.3f", actor->GetChannelId(),
            drift.GetLength(), anchor->second.pos.x, anchor->second.pos.y, anchor->second.pos.z);
    }
}

// The client half: what CHUD::OnBeginCutScene does once, filter the player's actions
// and reset its input, here for every frame of a NO_PLAYER scene.
void CCoopRules::UpdateSceneFreeze()
{
    CPlayer* local = static_cast<CPlayer*>(g_pGame->GetIGameFramework()->GetClientActor());
    bool freeze = false;
    // The opening keeps its own controls (the player's freefall).
    if (m_coop && local && local->GetHealth() > 0 && !static_cast<CCoopGame*>(g_pGame)->Intro().BlocksGameplay())
        if (ISequenceIt* sequences = gEnv->pMovieSystem->GetSequences(true, false))
        {
            for (IAnimSequence* sequence = sequences->first(); sequence && !freeze; sequence = sequences->next())
                freeze = (sequence->GetFlags() & IAnimSequence::CUT_SCENE) && (sequence->GetFlags() & IAnimSequence::NO_PLAYER);
            sequences->Release();
        }
    if (freeze)
    {
        if (!g_pGameActions->FilterCutsceneNoPlayer()->Enabled()) g_pGameActions->FilterCutsceneNoPlayer()->Enable(true);
        if (IPlayerInput* input = local->GetPlayerInput()) input->Reset();
        // CHUD::OnBeginCutScene holsters what the player holds once, as the scene starts.
        // The server gives the team its gear a moment after spawning (Recovery's opening),
        // and a respawn or a late join can also select an item mid-scene: its first-person
        // arms then filled the scene. Keep the hands empty while it plays; OnEndCutScene's
        // HolsterItem(false) gives back what was holstered.
        IInventory* inventory = local->GetInventory();
        if (inventory && inventory->GetCurrentItem())
        {
            const EntityId item = inventory->GetCurrentItem();
            local->HolsterItem(true);
            // HolsterItem does nothing if the scene already saved a holstered item.
            if (inventory->GetCurrentItem())
            {
                g_pGame->GetIGameFramework()->GetIItemSystem()->SetActorItem(local, EntityId(0), false);
                local->GetGameObject()->ChangedNetworkState(CPlayer::ASPECT_CURRENT_ITEM);
            }
            IEntity* entity = gEnv->pEntitySystem->GetEntity(item);
            CryLogAlways("[CrysisCoop] SCENE holstered item=%s current=%u", entity ? entity->GetClass()->GetName() : "?",
                inventory->GetCurrentItem());
        }
        // -coop_scenecapture <dir>: a frame every 3 s of the scene, to see what it shows.
        if (const ICmdLineArg* capture = gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_scenecapture"))
            if (gEnv->pRenderer && gEnv->pTimer->GetCurrTime() >= m_sceneCaptureAt)
            {
                m_sceneCaptureAt = gEnv->pTimer->GetCurrTime() + 3;
                string file;
                file.Format("%s/scene-%03u.jpg", capture->GetValue(), ++m_sceneCaptureFrame);
                const bool saved = gEnv->pRenderer->ScreenShot(file.c_str());
                CryLogAlways("[CrysisCoop] SCENE capture file=%s saved=%d item=%u", file.c_str(), saved ? 1 : 0,
                    inventory ? inventory->GetCurrentItem() : 0);
            }
    }
    if (freeze != m_sceneFrozen)
    {
        m_sceneFrozen = freeze;
        // The probe's last step is read after the scene, once the server has placed the player.
        if (freeze || m_sceneWalkProbeStep != 3)
        {
            m_sceneWalkProbeAt = freeze && gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_scenewalkprobe") ?
                gEnv->pTimer->GetCurrTime() : -1;
            m_sceneWalkProbeStep = 0;
        }
        else
        {
            m_sceneWalkProbeAt = gEnv->pTimer->GetCurrTime();
            m_sceneWalkProbeStep = 4;
        }
        // CHUD::OnEndCutScene releases it too; a player who died in the scene must not wait for that.
        if (!freeze && !static_cast<CCoopGame*>(g_pGame)->Intro().BlocksGameplay())
            g_pGameActions->FilterCutsceneNoPlayer()->Enable(false);
        CryLogAlways("[CrysisCoop] SCENE freeze local=%d", freeze ? 1 : 0);
    }
    // -coop_scenewalkprobe: a stuck sprint 2 s into the scene, then a 4 m step aside
    // that only the server's hold puts right (it hears of it when the client next sends
    // its input, at the latest when the scene ends).
    if (m_sceneWalkProbeAt < 0 || (!freeze && m_sceneWalkProbeStep != 4) || !local) return;
    const float elapsed = gEnv->pTimer->GetCurrTime() - m_sceneWalkProbeAt;
    if (m_sceneWalkProbeStep == 0 && elapsed > 2.0f)
    {
        m_sceneWalkProbePos = local->GetEntity()->GetWorldPos();
        if (IPlayerInput* input = local->GetPlayerInput())
        {
            input->OnAction(g_pGame->Actions().sprint, eAAM_OnPress, 1.0f);
            input->OnAction(g_pGame->Actions().moveforward, eAAM_OnPress, 1.0f);
        }
        ++m_sceneWalkProbeStep;
        CryLogAlways("[CrysisCoop] SCENE walkprobe pressed x=%.3f y=%.3f", m_sceneWalkProbePos.x, m_sceneWalkProbePos.y);
    }
    else if (m_sceneWalkProbeStep == 1 && elapsed > 4.0f)
    {
        // The scene may beam the team just after the press; the walk is timed after that.
        m_sceneWalkProbePos = local->GetEntity()->GetWorldPos();
        ++m_sceneWalkProbeStep;
    }
    else if (m_sceneWalkProbeStep == 2 && elapsed > 5.0f)
    {
        const Vec3 pos = local->GetEntity()->GetWorldPos();
        CryLogAlways("[CrysisCoop] SCENE walkprobe walked=%.2f in 1 s", Vec2(pos - m_sceneWalkProbePos).GetLength());
        local->GetEntity()->SetWorldTM(Matrix34::Create(Vec3(1, 1, 1), local->GetEntity()->GetWorldRotation(), pos + Vec3(4, 0, 0.2f)));
        ++m_sceneWalkProbeStep;
    }
    else if (m_sceneWalkProbeStep == 4 && elapsed > 3.0f)
    {
        const Vec3 pos = local->GetEntity()->GetWorldPos();
        CryLogAlways("[CrysisCoop] SCENE walkprobe settled offset=%.2f after the scene", Vec2(pos - m_sceneWalkProbePos).GetLength());
        m_sceneWalkProbeAt = -1;
    }
}

namespace
{
// A scene's character keys are authored clip by clip, and a clip often ends a frame or
// two before the next key, the end of a looping sequence or the character's Hide (Reckoning's
// suit lab: a 2.667 s idle in a 2.7 s loop). TrackView lets go of the character in that
// gap; a scene-only AnimObject, or a client's actor whose graph has no clip of its own to
// resume, is drawn in its bind pose (a T-pose) for those frames. Such a key loops its clip
// instead, which holds the character until the next key takes over.
void BridgeCharacterGaps(IAnimSequence* sequence)
{
    const Range range = sequence->GetTimeRange();
    const bool loops = (sequence->GetFlags() & IAnimSequence::ORT_LOOP) != 0;
    const float MaxGap = 0.25f;
    int bridged = 0;
    for (int i = 0; i < sequence->GetNodeCount(); ++i)
    {
        // The sequence's own block: a node is bound to a block only while one of
        // its sequences plays, and a node can belong to several sequences.
        IAnimNode* node = sequence->GetNode(i);
        IAnimBlock* block = node ? sequence->GetAnimBlock(i) : nullptr;
        if (!block) continue;
        // The node's Hide events end its animation as well.
        std::vector<float> hides;
        if (IAnimTrack* events = block->GetTrack(APARAM_EVENT))
            for (int k = 0; k < events->GetNumKeys(); ++k)
            {
                IEventKey key;
                events->GetKey(k, &key);
                if (stricmp(key.event, "Hide") == 0) hides.push_back(key.time);
            }
        for (int t = 0; t < block->GetTrackCount(); ++t)
        {
            int param = 0;
            IAnimTrack* track = nullptr;
            if (!block->GetTrackInfo(t, param, &track) || !track) continue;
            if (!((param >= APARAM_CHARACTER1 && param <= APARAM_CHARACTER3) ||
                (param >= APARAM_CHARACTER4 && param <= APARAM_CHARACTER10))) continue;
            const int count = track->GetNumKeys();
            for (int k = 0; k < count; ++k)
            {
                ICharacterKey key;
                track->GetKey(k, &key);
                if (key.bLoop || !key.animation[0] || key.speed <= 0) continue;
                // A key's duration is filled in only once TrackView first plays it;
                // before that it reads 0, so take the clip's own length.
                float duration = key.duration;
                if (duration <= 0)
                {
                    IEntity* entity = node->GetEntity();
                    ICharacterInstance* character = entity ? entity->GetCharacter(0) : nullptr;
                    IAnimationSet* set = character ? character->GetIAnimationSet() : nullptr;
                    const int id = set ? set->GetAnimIDByName(key.animation) : -1;
                    if (id >= 0) duration = set->GetDuration_sec(id);
                }
                if (!CoopMode::QuietLog())
                    CryLogAlways("[CrysisCoop] SCENE character key sequence=%s node=%s anim=%s time=%.3f duration=%.3f clip=%.3f start=%.3f speed=%.2f",
                        sequence->GetName(), node->GetName(), key.animation, key.time, key.duration, duration, key.startTime, key.speed);
                if (duration <= 0) continue;
                const float end = key.time + max(0.0f, duration - key.startTime) / key.speed;
                float next = -1;
                if (k + 1 < count) next = track->GetKeyTime(k + 1);
                else if (loops) next = range.end;
                for (float hide : hides)
                    if (hide >= end - 0.001f && (next < 0 || hide < next)) next = hide;
                if (next < 0 && !loops) next = range.end;
                const float gap = next - end;
                if (gap <= 0.001f || gap >= MaxGap) continue;
                key.bLoop = true;
                track->SetKey(k, &key);
                ++bridged;
            }
        }
    }
    if (bridged && !CoopMode::QuietLog())
        CryLogAlways("[CrysisCoop] SCENE character gaps bridged sequence=%s keys=%d", sequence->GetName(), bridged);
}
}

// A client that stalls (a hitch, a window in the background) advances its movie
// by a clamped frame while the scene's voices and music play on in real time, so
// the movie follows the real time since the scene started here.
void CCoopRules::UpdateSceneClock()
{
    if (m_sceneClock.empty()) return;
    IAnimSequence* scene = gEnv->pMovieSystem->FindSequence(m_sceneClock.c_str());
    if (!scene || !gEnv->pMovieSystem->IsPlaying(scene))
    {
        m_sceneClock.clear();
        return;
    }
    const Range range = scene->GetTimeRange();
    const float movie = gEnv->pMovieSystem->GetPlayingTime(scene);
    const float elapsed = gEnv->pTimer->GetAsyncCurTime() - m_sceneStart;
    // A looping scene wraps back to its start, by the movie system's clock and by this one.
    const float length = range.end - range.start;
    const bool loops = (scene->GetFlags() & IAnimSequence::ORT_LOOP) && length > 0;
    // Its first second loads the scene's actors; hold the timeline rather than skip what it opens with.
    if (movie - range.start < 1.0f && (!loops || elapsed - m_sceneHold < length))
    {
        m_sceneHold = elapsed - (movie - range.start);
        return;
    }
    float behind = range.start + elapsed - m_sceneHold - movie;
    if (loops) behind = fmodf(fmodf(behind, length) + length * 1.5f, length) - length * 0.5f;
    // Only a stall needs a seek. Ride out frame jitter, and never seek
    // back: that would replay the track events just passed.
    if (behind <= 0.30f) return;
    float expected = movie + behind;
    if (loops && expected >= range.end) expected -= length;
    const float target = clamp_tpl(expected, range.start, range.end - 0.01f);
    gEnv->pMovieSystem->SetPlayingTime(scene, target);
    if (!CoopMode::QuietLog())
        CryLogAlways("[CrysisCoop] FLOW scene clock name=%s movieTime=%.3f expected=%.3f held=%.3f",
            m_sceneClock.c_str(), movie, target, m_sceneHold);
}

// A scene moves its props by placing them each frame (Awakening's lift). The
// player's own physics does not ride a floor that is placed rather than driven:
// it lags, sinks through and falls. The lift's floor is not even under the player
// as it starts: its collision proxies appear only as the ride begins. A client owns
// its player's position, so it carries its player by what a playing scene's prop
// moved while the player stands within it, at its floor.
void CCoopRules::UpdatePlatformRide()
{
    std::map<EntityId, Vec3> props;
    ISequenceIt* sequences = gEnv->pMovieSystem->GetSequences(true, false);
    for (IAnimSequence* sequence = sequences ? sequences->first() : nullptr; sequence; sequence = sequences->next())
        for (int i = 0; i < sequence->GetNodeCount(); ++i)
        {
            IEntity* entity = sequence->GetNode(i) ? sequence->GetNode(i)->GetEntity() : nullptr;
            if (entity && !entity->GetParent() && strcmp(entity->GetClass()->GetName(), "BasicEntity") == 0)
                props[entity->GetId()] = entity->GetWorldPos();
        }
    if (sequences) sequences->Release();
    CActor* local = static_cast<CActor*>(g_pGame->GetIGameFramework()->GetClientActor());
    const bool free = local && local->GetHealth() > 0 && !local->GetLinkedVehicle() && !local->GetLinkedEntity();
    EntityId riding = 0;
    for (const auto& prop : props)
    {
        const auto last = m_scenePropPos.find(prop.first);
        if (!free || last == m_scenePropPos.end()) continue;
        const Vec3 moved = prop.second - last->second;
        // A jump of the prop (a seek, a reset) is not a ride.
        if (moved.GetLengthSquared() <= 1e-8f || moved.GetLengthSquared() >= 1.0f) continue;
        IEntity* entity = gEnv->pEntitySystem->GetEntity(prop.first);
        AABB bounds;
        entity->GetWorldBounds(bounds);
        const Vec3 feet = local->GetEntity()->GetWorldPos();
        // Within its walls and at its floor (the prop's origin), where it was a frame ago.
        if (feet.x < bounds.min.x || feet.x > bounds.max.x || feet.y < bounds.min.y || feet.y > bounds.max.y ||
            feet.z < last->second.z - 0.75f || feet.z > last->second.z + 1.5f) continue;
        Vec3 position = feet + moved;
        position.z = max(position.z, prop.second.z);
        local->GetEntity()->SetWorldTM(Matrix34::Create(Vec3(1, 1, 1), local->GetEntity()->GetWorldRotation(), position));
        riding = prop.first;
        break;
    }
    // A prop at rest between its moves does not end the ride.
    if (riding && riding != m_rideEntity)
    {
        CryLogAlways("[CrysisCoop] RIDE entity=%s", gEnv->pEntitySystem->GetEntity(riding)->GetName());
        m_rideEntity = riding;
    }
    if (!free) m_rideEntity = 0;
    m_scenePropPos.swap(props);
}

namespace
{
// Where a speaker's voice comes from: its head, as the dialog system places a line. A fixed
// 1.6 m left seated, crouched, lying or scene-animated speakers' lines (Reckoning's suit lab)
// above or beside them; an entity without the head bone keeps it.
Vec3 SpeakerMouthWorld(IEntity* speaker)
{
    ICharacterInstance* character = speaker->GetCharacter(0);
    ISkeletonPose* pose = character ? character->GetISkeletonPose() : nullptr;
    const int head = pose ? pose->GetJointIDByName("Bip01 Head") : -1;
    if (head < 0) return speaker->GetWorldTM() * Vec3(0, 0, 1.6f);
    return Matrix34(speaker->GetSlotWorldTM(0)) * pose->GetAbsJointByID(head).t;
}

// The same, relative to the speaker's entity, as its sound proxy takes it.
Vec3 SpeakerMouth(IEntity* speaker)
{
    return speaker->GetWorldTM().GetInverted() * SpeakerMouthWorld(speaker);
}
}

void CCoopRules::UpdateFlowLines()
{
    const float now = gEnv->pTimer->GetCurrTime();
    for (auto it = m_flowVoices.begin(); it != m_flowVoices.end(); )
    {
        ISound* voice = it->sound.get();
        if (it->own) voice->SetPosition(gEnv->pSystem->GetViewCamera().GetPosition());
        else if (IEntity* speaker = it->speaker ? gEnv->pEntitySystem->GetEntity(it->speaker) : nullptr)
        {
            // As the dialog system does for each speaking actor every frame
            // (CDialogActorContext::Update), the speaker's sounds are updated while the
            // line plays, here to its mouth now. Placed once, a line kept the panning
            // and the wall's muffling it started with until it ended, wherever the
            // listener went or looked, and stayed where a walking or animated
            // speaker's head had been.
            if (auto* proxy = static_cast<IEntitySoundProxy*>(speaker->GetProxy(ENTITY_PROXY_SOUND))) proxy->UpdateSounds();
            voice->SetPosition(SpeakerMouthWorld(speaker));
            if (!CoopMode::QuietLog())
                if (const SObstruction* obstruction = voice->GetObstruction())
                    if (fabsf(obstruction->GetDirect() - it->obstruction) >= 0.15f)
                    {
                        it->obstruction = obstruction->GetDirect();
                        CryLogAlways("[CrysisCoop] FLOW line obstruction sound=%s direct=%.2f reverb=%.2f", voice->GetName(),
                            obstruction->GetDirect(), obstruction->GetReverb());
                    }
        }
        const bool playing = voice->IsPlaying() || voice->IsPlayingVirtual();
        // The HUD times a line's text and its "##" parts by the voice's length, which
        // a streamed voice has only once loaded; asked before, it shows the whole raw
        // text for 0.8 s. The sound system's own subtitles, if on, then find it taken.
        if (!it->subtitle && !voice->IsLoading() && voice->GetLengthMs() > 0 && playing)
        {
            it->subtitle = true;
            if (m_hud) m_hud->ShowSubtitle(voice, true);
            CryLogAlways("[CrysisCoop] FLOW line subtitle sound=%s length=%d", voice->GetName(), voice->GetLengthMs());
        }
        // A line that never started (a missing file, a template that refused it) is silent.
        const bool stale = now - it->since > 2;
        if (!it->subtitle && !it->reported && stale)
        {
            it->reported = true;
            CryLogAlways("[CrysisCoop] FLOW line voice sound=%s loading=%d playing=%d virtual=%d length=%d", voice->GetName(),
                voice->IsLoading() ? 1 : 0, voice->IsPlaying() ? 1 : 0, voice->IsPlayingVirtual() ? 1 : 0, voice->GetLengthMs());
        }
        if (!voice->IsLoading() && !playing && (it->subtitle || stale)) it = m_flowVoices.erase(it);
        else ++it;
    }
}

// A line of a dialog script (UpdateFlowDialogs) or a lone Sound:Dialog the server
// sends. As in the dialog system, every line plays at once: where many NPCs talk
// (Reckoning's deck), several speakers overlap.
ISound* CCoopRules::PlayFlowLine(const string& sound, const string& speakerArg)
{
    // "<speaker GUID>#<session>" from a dialog script; a lone Sound:Dialog has no session.
    const size_t hash = speakerArg.find('#');
    const string speakerGuid = hash == string::npos ? speakerArg : speakerArg.substr(0, hash);
    const int session = hash == string::npos ? 0 : atoi(speakerArg.c_str() + hash + 1);
    const string file = "languages/dialog/" + sound + ".mp2";
    IEntity* speaker = speakerGuid.empty() ? nullptr : EntityByGuid(speakerGuid);
    // From the speaker's mouth, the line's dialog template turns it to radio
    // with distance, as the dialog system plays it. A line the player says (the
    // radio calls of a dialog whose actor is the player) is heard where the
    // listener is: its template may be 3D (the carrier's PA, "pa3d"), which does
    // not play without a place, and the player's body is not where the camera is
    // in a vehicle seat (Exodus' LTV gunner hears Helena from the side).
    const bool own = !speaker;
    IEntitySoundProxy* proxy = speaker ? static_cast<IEntitySoundProxy*>(speaker->GetProxy(ENTITY_PROXY_SOUND)) : nullptr;
    if (speaker && !proxy) proxy = static_cast<IEntitySoundProxy*>(speaker->CreateProxy(ENTITY_PROXY_SOUND));
    // The listener's own place neither culls nor muffles what it says.
    _smart_ptr<ISound> voice = gEnv->pSoundSystem->CreateSound(file.c_str(), FLAG_SOUND_16BITS | FLAG_SOUND_VOICE |
        (own ? FLAG_SOUND_3D : !proxy ? FLAG_SOUND_2D : FLAG_SOUND_3D | FLAG_SOUND_DEFAULT_3D));
    if (!voice) return nullptr;
    voice->SetSemantic(eSoundSemantic_Dialog);
    if (own) voice->SetPosition(gEnv->pSystem->GetViewCamera().GetPosition());
    if (proxy) proxy->PlaySound(voice, SpeakerMouth(speaker), FORWARD_DIRECTION, 1.0f, true);
    else voice->Play();
    CryLogAlways("[CrysisCoop] FLOW line play sound=%s speaker=%s overlapping=%u", file.c_str(), own ? "<listener>" : speaker ? speaker->GetName() : "",
        unsigned(m_flowVoices.size()));
    m_flowVoices.push_back({ voice, gEnv->pTimer->GetCurrTime(), false, false, session, own, proxy ? speaker->GetId() : 0, 0.0f });
    UpdateFlowLines();
    return voice.get();
}

void CCoopRules::StartDialog(int session, const string& name, int line, const string& actors)
{
    m_serverDialogs[session] = { name, actors, line };
    SendDialog(session, 0);
}

void CCoopRules::DialogProgress(int session, int line)
{
    auto found = m_serverDialogs.find(session);
    if (found != m_serverDialogs.end()) found->second.line = line;
}

void CCoopRules::EndDialog(int session, bool stopped)
{
    m_serverDialogs.erase(session);
    if (!stopped) return;
    string text;
    text.Format("%d", session);
    SendFlowEvent(eFlow_LineStop, text);
}

// "<session>#<first line>#<actor GUIDs>"
void CCoopRules::SendDialog(int session, int channel)
{
    const auto found = m_serverDialogs.find(session);
    if (found == m_serverDialogs.end()) return;
    FlowEventParams params;
    params.kind = eFlow_Dialog;
    params.text = found->second.name;
    params.arg.Format("%d#%d#%s", session, found->second.line, found->second.actors.c_str());
    GetGameObject()->InvokeRMI(ClFlowEvent(), params, channel ? eRMI_ToClientChannel : eRMI_ToAllClients, channel);
}

void CCoopRules::PlayFlowDialog(const string& name, const string& arg)
{
    ClientDialog dialog;
    dialog.session = atoi(arg.c_str());
    const size_t first = arg.find('#');
    const size_t second = first == string::npos ? string::npos : arg.find('#', first + 1);
    if (second == string::npos) return;
    dialog.line = atoi(arg.c_str() + first + 1);
    for (size_t start = second + 1; ; )
    {
        const size_t comma = arg.find(',', start);
        dialog.actors.push_back(arg.substr(start, comma == string::npos ? string::npos : comma - start));
        if (comma == string::npos) break;
        start = comma + 1;
    }
    dialog.name = name;
    dialog.next = gEnv->pTimer->GetCurrTime();
    dialog.timeout = 0;
    // A session's line arriving again (a rejoin) starts it over from there.
    StopFlowLines(dialog.session);
    if (!CoopFindDialog(name))
        CryLogAlways("[CrysisCoop] FLOW dialog missing name=%s session=%d", name.c_str(), dialog.session);
    m_clientDialogs.push_back(dialog);
    UpdateFlowDialogs();
}

// CDialogSession and CDialogActorContext: a line's voice starts once loaded; the next line
// follows when that voice's length and the line's delay have passed. A voice that has not
// started within a second is given up (SOUND_TIMEOUT), and so is a line without one.
void CCoopRules::UpdateFlowDialogs()
{
    const float now = gEnv->pTimer->GetCurrTime();
    for (auto it = m_clientDialogs.begin(); it != m_clientDialogs.end(); )
    {
        ClientDialog& dialog = *it;
        const std::vector<CoopDialogLine>* lines = CoopFindDialog(dialog.name);
        if (!lines || dialog.line < 0 || dialog.line >= int(lines->size()))
        {
            it = m_clientDialogs.erase(it);
            continue;
        }
        const CoopDialogLine& line = (*lines)[dialog.line];
        if (dialog.voice)
        {
            ISound* voice = dialog.voice.get();
            const bool started = !voice->IsLoading() && (voice->IsPlaying() || voice->IsPlayingVirtual());
            if (started)
                dialog.next = now + std::max(voice->GetLengthMs() * 0.001f + line.delay, 0.0f);
            else if (now >= dialog.timeout)
            {
                CryLogAlways("[CrysisCoop] FLOW dialog voice timeout sound=%s session=%d", voice->GetName(), dialog.session);
                voice->Stop();
                for (auto playing = m_flowVoices.begin(); playing != m_flowVoices.end(); ++playing)
                    if (playing->sound == dialog.voice) { m_flowVoices.erase(playing); break; }
                dialog.next = now + std::max(line.delay, 0.0f);
            }
            else { ++it; continue; }
            dialog.voice = nullptr;
            ++dialog.line;
            ++it;
            continue;
        }
        if (now < dialog.next) { ++it; continue; }
        // "<speaker GUID>#<session>", as a lone line names its speaker.
        string speaker;
        speaker.Format("%s#%d", line.actor >= 0 && line.actor < int(dialog.actors.size()) ? dialog.actors[line.actor].c_str() : "",
            dialog.session);
        if (ISound* voice = line.sound.empty() ? nullptr : PlayFlowLine(line.sound, speaker))
        {
            dialog.voice = voice;
            dialog.timeout = now + 1.0f;
        }
        else
        {
            dialog.next = now + std::max(line.delay, 0.0f);
            ++dialog.line;
        }
        ++it;
    }
}

// A dialog stopped, or played again by its node, ends its own line as the dialog
// system does; other dialogs go on.
void CCoopRules::StopFlowLines(int session)
{
    if (session)
        for (auto it = m_clientDialogs.begin(); it != m_clientDialogs.end(); )
            if (it->session == session) it = m_clientDialogs.erase(it);
            else ++it;
    for (auto it = m_flowVoices.begin(); it != m_flowVoices.end(); )
    {
        if (!session || it->session != session) { ++it; continue; }
        if (it->subtitle && m_hud) m_hud->ShowSubtitle(it->sound.get(), false);
        it->sound->Stop();
        CryLogAlways("[CrysisCoop] FLOW line stop sound=%s session=%d", it->sound->GetName(), session);
        it = m_flowVoices.erase(it);
    }
}

bool CCoopRules::OnBeginCutScene(IAnimSequence* sequence, bool resetFX)
{
    const bool result = CGameRules::OnBeginCutScene(sequence, resetFX);
    // Hide before the first cinematic frame, including scenes started by the
    // opening or TrackView itself rather than a Coop:PlaySequence flow node.
    if (sequence && gEnv->bClient && m_coop) UpdateSceneTeam(true);
    return result;
}

void CCoopRules::HideSceneEntity(IEntity* entity, std::set<EntityId>& hidden)
{
    if (!entity || !hidden.insert(entity->GetId()).second) return;
    auto* proxy = static_cast<IEntityRenderProxy*>(entity->GetProxy(ENTITY_PROXY_RENDER));
    if (IRenderNode* node = proxy ? proxy->GetRenderNode() : nullptr)
    {
        // Hide/Invisible disable physics and break live actors' and items' net
        // streams. Draw(false) only changes slot 0 and native updates undo it.
        // ERF_HIDDEN suppresses every slot (and its shadows) without either cost.
        if (!(node->GetRndFlags() & ERF_HIDDEN)) m_sceneRenderNodes[entity->GetId()] = node;
        node->SetRndFlags(ERF_HIDDEN, true);
    }
    for (int i = 0; i < entity->GetChildCount(); ++i)
        HideSceneEntity(entity->GetChild(i), hidden);
}

void CCoopRules::UpdateSceneTeam(bool entering)
{
    if (!gEnv->bClient || !m_coop) return;
    auto* framework = g_pGame->GetIGameFramework();
    auto* views = framework->GetIViewSystem();
    // ViewSystem counts overlapping scenes and also covers local/nested movies;
    // neither a scene name nor NO_PLAYER is a reliable test for a cinematic.
    // The opening also has preparation gaps and a player-controlled freefall.
    // A locked seat is the source's first-person scene: there is no one else in it.
    const bool hide = entering || views->IsPlayingCutScene() || m_localStaged || m_localLinkHidden ||
        static_cast<CCoopGame*>(g_pGame)->Intro().BlocksGameplay();
    if (!hide && !m_sceneTeamHidden && m_sceneRenderNodes.empty() && m_noDrawActors.empty()) return;
    std::set<EntityId> hidden;
    unsigned players = 0;
    auto hideWithItems = [&](IActor* actor)
    {
        HideSceneEntity(actor->GetEntity(), hidden);
        // Include holstered weapons, offhand objects, and their accessories;
        // a selection/respawn arriving mid-scene must not reveal any of them.
        IInventory* inventory = actor->GetInventory();
        for (int i = 0; inventory && i < inventory->GetCount(); ++i)
            HideSceneEntity(gEnv->pEntitySystem->GetEntity(inventory->GetItem(i)), hidden);
    };
    for (auto it = m_noDrawActors.begin(); it != m_noDrawActors.end(); )
    {
        IActor* actor = framework->GetIActorSystem()->GetActor(*it);
        if (!actor) { it = m_noDrawActors.erase(it); continue; }
        hideWithItems(actor);
        ++it;
    }
    if (hide)
    {
        IActorIteratorPtr actors = framework->GetIActorSystem()->CreateActorIterator();
        while (IActor* actor = actors->Next())
        {
            // The native HUD already handles the local player. Keep its scripted
            // first-person presentation (including freefall hands) unchanged.
            if (!actor->IsPlayer()) continue;
            // A locked seat's body is not posed for it; the source shows no player there,
            // so its third-person body and shadow go too.
            if (actor->IsClient())
            {
                if (m_localStaged || m_localLinkHidden) hideWithItems(actor);
                continue;
            }
            ++players;
            hideWithItems(actor);
        }
    }
    RestoreSceneEntities(hidden);
    if (hide != m_sceneTeamHidden)
    {
        CryLogAlways("[CrysisCoop] SCENE team hidden=%d players=%u renderNodes=%u",
            hide ? 1 : 0, players, unsigned(m_sceneRenderNodes.size()));
        m_sceneTeamHidden = hide;
    }
}

void CCoopRules::RestoreSceneEntities(const std::set<EntityId>& hidden, bool releasing)
{
    // Restore only our render bit on the same live render node. Items dropped
    // during a scene leave the set immediately. Native hidden inventory items,
    // spectators and deleted/replaced entities retain their own state.
    for (auto it = m_sceneRenderNodes.begin(); it != m_sceneRenderNodes.end(); )
    {
        if (hidden.count(it->first)) { ++it; continue; }
        IEntity* entity = gEnv->pEntitySystem->GetEntity(it->first);
        auto* proxy = entity ? static_cast<IEntityRenderProxy*>(entity->GetProxy(ENTITY_PROXY_RENDER)) : nullptr;
        IRenderNode* node = proxy ? proxy->GetRenderNode() : nullptr;
        if (node == it->second)
        {
            // A weapon can be holstered while suppressed and drawn later. Keep
            // ownership of our bit until it is visible again; dropping this entry
            // while hidden would leave that later selection permanently invisible.
            if (!releasing && (entity->IsHidden() || entity->IsInvisible())) { ++it; continue; }
            node->SetRndFlags(ERF_HIDDEN, false);
        }
        it = m_sceneRenderNodes.erase(it);
    }
}

// Both players wait on the beach's spawns during the opening; its triggers wait too.
void CCoopRules::UpdateFlowHold()
{
    auto& intro = static_cast<CCoopGame*>(g_pGame)->Intro();
    const bool hold = intro.BlocksGameplay();
    auto* tokens = g_pGame->GetIGameFramework()->GetIGameTokenSystem();
    // The time-of-day graph follows these; FG_cine_0 and FG_cine_1 would set them.
    if (!m_flowOpeningDone && intro.Enabled() && (intro.Stage() >= 2 || !hold) && tokens)
        if (IGameToken* token = tokens->FindToken("Cinematics.Island.cine_0_done"))
        {
            m_flowOpeningDone = true;
            token->SetValueAsString("true");
            CryLogAlways("[CrysisCoop] FLOW opening token set");
        }
    const float now = gEnv->pTimer->GetCurrTime();
    if (m_flowSplashTime > 0 && now >= m_flowSplashTime)
    {
        m_flowSplashTime = 0;
        // The source beams the player through this area. Here a held trigger misses it.
        IEntity* splash = gEnv->pEntitySystem->FindEntityByName("Water_Splash");
        bool occupied = true;
        if (IScriptTable* script = splash ? splash->GetScriptTable() : nullptr)
            if (script->GetScriptSystem()->BeginCall(script, "CoopEnterPresent"))
            {
                script->GetScriptSystem()->PushFuncParam(script);
                script->GetScriptSystem()->EndCall(occupied);
            }
        // Leave in the same frame reaches the graph before Enter and leaves
        // Player_in_water set, so Prophet nags the team wherever it is.
        if (!occupied) m_flowSplashLeaveTime = now + 0.5f;
    }
    if (m_flowSplashLeaveTime > 0 && now >= m_flowSplashLeaveTime)
    {
        m_flowSplashLeaveTime = 0;
        IEntity* splash = gEnv->pEntitySystem->FindEntityByName("Water_Splash");
        if (splash && splash->GetScriptTable()) Script::CallMethod(splash->GetScriptTable(), "CoopLeaveIfEmpty");
    }
    if (hold == m_flowHold) return;
    m_flowHold = hold;
    if (IScriptTable* script = GetEntity()->GetScriptTable()) script->SetValue("coopHold", hold);
    CryLogAlways("[CrysisCoop] FLOW hold=%d", hold ? 1 : 0);
    if (hold || !intro.Enabled()) return;
    if (IGameToken* token = tokens ? tokens->FindToken("Cinematics.Island.cine_1_done") : nullptr) token->SetValueAsString("true");
    if (intro.HasStart())
    {
        StartAwayFromBeach();
        return;
    }
    // After a skipped opening the graph's delayed 5.5 would overwrite the splash's 5.78.
    m_flowSplashTime = now + 0.5f;
}

// A chosen start skips the splash and the beach. Their graphs break the suit and
// the HUD, start Prophet's swim nags and wait for the beach to repair them all,
// so the team starts as the beach leaves it instead.
void CCoopRules::StartAwayFromBeach()
{
    // The splash puts out the distant lights that cine_1_done just lit.
    for (int index = 1; index <= 14; ++index)
    {
        string name;
        name.Format(index <= 8 ? "citylights%d" : "Plane%d", index <= 8 ? index : index - 8);
        if (IEntity* entity = gEnv->pEntitySystem->FindEntityByName(name.c_str()))
        {
            string guid;
            guid.Format("%llx", entity->GetGuid());
            SendFlowEvent(eFlow_EntityEvent, guid, "Disable");
        }
    }
    // What Prophet's remote reboot gives on the beach.
    auto* framework = g_pGame->GetIGameFramework();
    IActorIteratorPtr actors = framework->GetIActorSystem()->CreateActorIterator();
    while (IActor* actor = actors->Next())
        if (actor->IsPlayer())
            for (const char* item : {"Binoculars", "NightVision"})
                framework->GetIItemSystem()->GiveItem(actor, item, false, false, true);
    if (IGameToken* token = framework->GetIGameTokenSystem()->FindToken("Level.Tutorial.Suit_modes_enabled"))
        token->SetValueAsString("1");
    CryLogAlways("[CrysisCoop] FLOW start away from beach");
    // The hold kept the team out of the areas it was placed in.
    IEntityClass* triggerClass = gEnv->pEntitySystem->GetClassRegistry()->FindClass("AreaTrigger");
    IEntityItPtr entities = gEnv->pEntitySystem->GetEntityIterator();
    while (IEntity* entity = entities->Next())
        if (entity->GetClass() == triggerClass && entity->GetScriptTable())
            Script::CallMethod(entity->GetScriptTable(), "CoopEnterIfPresent");
}

IMPLEMENT_RMI(CCoopRules, SvIntroAck)
{
    static_cast<CCoopGame*>(g_pGame)->Intro().OnAck(
        g_pGame->GetIGameFramework()->GetGameChannelId(pNetChannel), params.stage, params.status);
    return true;
}

IMPLEMENT_RMI(CCoopRules, ClIntroState)
{
    static_cast<CCoopGame*>(g_pGame)->Intro().OnState(params.stage, params.startsAt, params.catchUp, params.skipped);
    return true;
}

CCoopRules::~CCoopRules()
{
    SplitChat::Close("the game rules end");
    SplitTurret::Reset();
    if (m_appliedVehicleLockFilter)
        if (IActionFilter* filter = g_pGame->Actions().FilterVehicleNoSeatChangeAndExit())
            filter->Enable(false);
    m_vtols.Shutdown();
    RestoreSceneEntities({}, true);
    if (m_inputListening && gEnv->pInput) gEnv->pInput->RemoveEventListener(this);
    if (m_hud) m_hud->DeregisterHUDObject(this);
    if (m_hud) CoopAirstrikeHud(nullptr);
}

void CCoopRules::VTOLCheckpoint(Vec3& position, Quat& rotation) const
{
    if (!m_save.count) return;
    position = m_save.pos + Vec3(0, 0, 15);
    rotation = Quat::CreateRotationZ(m_save.angles.z);
}

bool CCoopRules::Init(IGameObject* object)
{
    if (!CGameRules::Init(object)) return false;
    SplitTurret::Reset();
    m_aliens.Init(*this);
    m_warrior.Init(*this);
    if (gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_scriptprobe"))
    {
        IScriptTable* script = GetEntity()->GetScriptTable();
        const bool alien = script->GetValueType("CoopAlienEvent") == svtFunction;
        const bool warrior = script->GetValueType("CoopWarriorEvent") == svtFunction;
        const bool map = script->GetValueType("CoopWarriorMap") == svtFunction;
        CryLogAlways("[CrysisCoop] SCRIPT bridges server=%d alien=%d warrior=%d map=%d valid=%d",
            gEnv->bServer ? 1 : 0, alien, warrior, map, alien == gEnv->bServer && warrior == gEnv->bServer && map);
    }
    ResolveMode();
    m_lobby.Init();
    return true;
}

// A menu client creates the rules before it learns the level, and the
// serialized aspects must match the server's from the first update.
void CCoopRules::ResolveMode()
{
    const ICmdLine* command = gEnv->pSystem->GetICmdLine();
    m_island = CoopMode::Island();
    // Core's screen refraction (heat haze, glass) crashes a multiplayer
    // client's DX10 renderer on its first frame: the refraction copy runs
    // with no current render object (CHWShaderSetParams). Off in Core only.
    if (gEnv->bClient && !gEnv->bServer)
        if (ICVar* refraction = gEnv->pConsole->GetCVar("r_refraction"))
        {
            static int saved = -1;
            if (CoopMode::Core() && saved < 0)
            {
                saved = refraction->GetIVal();
                refraction->Set(0);
            }
            else if (!CoopMode::Core() && saved >= 0)
            {
                refraction->Set(saved);
                saved = -1;
            }
            if (CoopMode::Core()) CryLogAlways("[CrysisCoop] COOP core refraction=%d", refraction->GetIVal());
        }
    const bool wasCoop = m_coop;
    m_coop = gEnv->bMultiplayer &&
        (CoopMode::Ai() || command->FindArg(eCLAT_Pre, "coop_sessionprobe")) &&
        !command->FindArg(eCLAT_Pre, "coop_netprobe");
    // Multiplayer's day cycle replaces the mission's clock speed and range at
    // game start (24 h in sv_timeofdaylength). The campaign's graphs run the clock.
    if (m_coop && gEnv->bServer)
        if (ICVar* cycle = gEnv->pConsole->GetCVar("sv_timeofdayenable"))
            if (cycle->GetIVal()) { cycle->Set(0); CryLogAlways("[CrysisCoop] TOD multiplayer day cycle off"); }
    if (m_coop && !wasCoop)
    {
        if (gEnv->bClient && gEnv->pInput)
        {
            gEnv->pInput->AddEventListener(this);
            m_inputListening = true;
        }
        if (const ICmdLineArg* test = command->FindArg(eCLAT_Pre, "coop_skipvotetest")) m_skipTestRole = test->GetIValue();
        m_team = CreateTeam("tan");
        CryLogAlways("[CrysisCoop] COOP rules enabled server=%d team=%d immersive=%d", gEnv->bServer ? 1 : 0, m_team,
            g_pGame->GetIGameFramework()->IsImmersiveMPEnabled() ? 1 : 0);
    }
}

void CCoopRules::ProcessEvent(SEntityEvent& event)
{
    CGameRules::ProcessEvent(event);
    if (event.event == ENTITY_EVENT_RESET)
    {
        if (m_coop && m_island)
            CryLogAlways("[CrysisCoop] TOD reset server=%d phase=%d", gEnv->bServer ? 1 : 0, m_timeOfDayPhase);
        m_timeOfDayPhase = -1;
        m_timeOfDayStarted = false;
        m_missionClockRestored = 0;
        m_timeOfDaySequence = -1;
        m_moonSequence = -1;
        m_timeOfDayTargetValue = INT_MIN;
        m_timeOfDaySentSpeed = m_timeOfDaySentStart = m_timeOfDaySentEnd = INT_MIN;
        m_timeOfDayAdvanced = -1;
        m_sceneHoldCount = 0;
        m_sceneAnchors.clear();
        m_corpses.clear();
        m_pendingCorpses.clear();
        m_nextCorpseCheck = 0;
    }
}

bool CCoopRules::NetSerialize(TSerialize ser, EEntityAspects aspect, uint8 profile, int flags)
{
    if (aspect == eEA_GameServerStatic || aspect == eEA_GameServerDynamic)
    {
        // One clock owns the sky. The native multiplayer serializer applies
        // its quantized time to the engine before we can restore our exact
        // time; undoing the number does not undo its sky/lighting updates.
        // Co-op already sends the mission's complete clock through storage.
        // Read the server's choice from the wire: rules exist before a menu
        // client knows its map, and may still describe the previous level.
        bool missionClock = !ser.IsReading() && m_coop;
        ser.Value("missionClock", missionClock);
        if (missionClock) return true;
    }
    return CGameRules::NetSerialize(ser, aspect, profile, flags);
}

void CCoopRules::RevivePlayer(CActor* actor, const Vec3& pos, const Ang3& angles,
    int teamId, bool clearInventory)
{
    if (m_coop && gEnv->bServer && actor && actor->IsPlayer())
    {
        teamId = m_team;
        SetTeam(teamId, actor->GetEntityId());
        m_joinedChannels.insert(actor->GetChannelId());
        m_pendingEquipment.insert(actor->GetEntityId());
        m_revive.OnRevived(actor->GetEntityId());
        if (!m_suitState.empty()) m_suitReplay[int(actor->GetChannelId())] = gEnv->pTimer->GetCurrTime() + 1.5f;
        if (CoopMode::Ascension()) m_vtols.OnRevive(actor->GetEntityId());
        CryLogAlways("[CrysisCoop] COOP spawn channel=%u checkpoint=%d killed=%d x=%.3f y=%.3f z=%.3f",
            actor->GetChannelId(), m_checkpoint, m_progress, pos.x, pos.y, pos.z);
    }
    CGameRules::RevivePlayer(actor, pos, angles, teamId, clearInventory);
}

EntityId CCoopRules::GetSpawnLocation(EntityId playerId, bool ignoreTeam, bool includeNeutral,
    EntityId groupId, float minDistToDeath, const Vec3& deathPos, float* zOffset) const
{
    if (!m_coop || !gEnv->bServer)
        return CGameRules::GetSpawnLocation(playerId, ignoreTeam, includeNeutral, groupId, minDistToDeath, deathPos, zOffset);
    // Keep Lua's death delay, spectator reset and equipment path. During a wipe,
    // its individual revive requests wait for the shared server countdown.
    if (m_wipeTimer >= 0 && m_wipeTimer < 5) return 0;
    // The start hold revives the whole team at once.
    if (StartHolding()) return 0;
    // One point per player (up to four); each starts at its own and takes the
    // next free one when that is occupied.
    const CActor* actor = GetActorByEntityId(playerId);
    const int first = actor && actor->GetChannelId() ? int(actor->GetChannelId() - 1) % CoopSpawnCount : 0;
    // A save does not roll the world back, so what stood there may be gone since
    // (Reckoning's Warrior blows the deck apart under its mid-fight save): every
    // point is tried at each reach before any goes farther (PlaceSpawn).
    for (int search = 0; search < int(SpawnSearch::Count); ++search)
    for (int i = 0; i < CoopSpawnCount; ++i)
    {
        const int index = (first + i) % CoopSpawnCount;
        string name;
        name.Format(!m_save.count && m_checkpoint == 1 ? "CoopCheckpoint%d" : "CoopSpawn%d", index + 1);
        IEntity* spawn = gEnv->pEntitySystem->FindEntityByName(name.c_str());
        if (!spawn) continue;
        Vec3 home = SpawnOrigin(spawn);
        if (m_save.count)
        {
            // Beside where the player who reached the save point stood, facing the same way.
            const Vec3 side = Matrix33::CreateRotationZ(m_save.angles.z).GetColumn0();
            home = SavedPosition() + side * (1.5f * float((index + 1) / 2) * (index % 2 ? 1.0f : -1.0f));
            spawn->SetRotation(Quat::CreateRotationZ(m_save.angles.z));
        }
        else if (CoopMode::Ice())
        {
            // Paradise Lost's opening scene leaves the team at cine_1_endPoint, 80 m from the
            // level's start inside the alien wreck, which a respawn there cannot leave.
            if (IEntity* end = gEnv->pEntitySystem->FindEntityByName("cine_1_endPoint"))
            {
                const Vec3 side = end->GetWorldRotation().GetColumn0();
                home = end->GetWorldPos() + side * (1.5f * float((index + 1) / 2) * (index % 2 ? 1.0f : -1.0f));
                spawn->SetRotation(end->GetWorldRotation());
            }
        }
        // Split-screen: the team moved on past the save; come back beside a teammate who is
        // still standing rather than alone among the enemies left at the save (Contact).
        if (SplitScreen::AutoStartPlayers() > 0 && m_wipeTimer < 0)
        {
            IVehicle* ride = nullptr;
            bool beside = false;
            IActorIteratorPtr actors = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
            while (IActor* other = actors->Next())
            {
                if (!other->IsPlayer() || other->GetEntityId() == playerId || other->GetHealth() <= 0 ||
                    static_cast<CActor*>(other)->GetSpectatorMode() || CCoopRevive::Downed(other->GetEntityId())) continue;
                if (IVehicle* vehicle = other->GetLinkedVehicle())
                {
                    if (!ride) ride = vehicle;
                    continue;
                }
                beside = true;
                const Vec3 mate = other->GetEntity()->GetWorldPos();
                if (mate.GetSquaredDistance(home) < 50.0f * 50.0f) break;
                const Quat facing = Quat::CreateRotationZ(Ang3(other->GetEntity()->GetWorldRotation()).z);
                home = mate - facing.GetColumn1() * 2.0f + facing.GetColumn0() * (1.5f * float((index + 1) / 2) * (index % 2 ? 1.0f : -1.0f));
                spawn->SetRotation(facing);
                CryLogAlways("[SplitScreen] respawn beside %s", other->GetEntity()->GetName());
                break;
            }
            // Everyone else rides: come back behind their vehicle if it is on the ground (not in the
            // air or on water), instead of at a save the convoy left far behind.
            if (!beside && ride)
            {
                const Vec3 at = ride->GetEntity()->GetWorldPos();
                const Quat facing = Quat::CreateRotationZ(Ang3(ride->GetEntity()->GetWorldRotation()).z);
                ray_hit ground;
                if (at.GetSquaredDistance(home) >= 50.0f * 50.0f &&
                    gEnv->pPhysicalWorld->RayWorldIntersection(at + Vec3(0, 0, 1), Vec3(0, 0, -4), ent_static | ent_terrain,
                        rwi_stop_at_pierceable | rwi_colltype_any, &ground, 1))
                {
                    home = ground.pt - facing.GetColumn1() * 8.0f + facing.GetColumn0() * (1.5f * float((index + 1) / 2) * (index % 2 ? 1.0f : -1.0f));
                    spawn->SetRotation(facing);
                    CryLogAlways("[SplitScreen] respawn behind vehicle %s", ride->GetEntity()->GetName());
                }
                else if (at.GetSquaredDistance(home) >= 50.0f * 50.0f)
                {
                    // In the air or on water: from the save into a free seat, as after leaving and joining again.
                    const float now = gEnv->pTimer->GetCurrTime();
                    m_seatReturns[playerId] = { ride->GetEntityId(), InvalidVehicleSeatId, now + 1, now + 10 };
                    CryLogAlways("[SplitScreen] respawn into vehicle %s", ride->GetEntity()->GetName());
                }
            }
        }
        // Never force a spawn inside a player or solid geometry. With no safe
        // place, the request remains pending until it can succeed.
        if (PlaceSpawn(playerId, spawn, home, SpawnSearch(search)))
        {
            if (zOffset) *zOffset = 0.15f;
            return spawn->GetId();
        }
    }
    return 0;
}

Vec3 CCoopRules::SpawnOrigin(IEntity* spawn) const
{
    auto origin = m_spawnOrigins.find(spawn->GetId());
    if (origin == m_spawnOrigins.end())
        origin = m_spawnOrigins.emplace(spawn->GetId(), spawn->GetWorldPos()).first;
    return origin->second;
}

bool CCoopRules::Campaign() const
{
    return m_save.count > 0 || static_cast<CCoopGame*>(g_pGame)->Intro().Enabled() || CoopMode::LaterLevel();
}

void CCoopRules::FailTeam(const char* reason)
{
    if (!gEnv->bServer || m_wipeTimer >= 0) return;
    int killed = 0;
    for (int channel : m_joinedChannels)
    {
        CActor* actor = GetActorByChannelId(channel);
        if (!actor || actor->GetHealth() <= 0) continue;
        HitInfo hit(actor->GetEntityId(), actor->GetEntityId(), 0);
        hit.damage = 10000.0f;
        hit.type = GetHitTypeId("normal");
        hit.pos = actor->GetEntity()->GetWorldPos();
        hit.dir = Vec3(0, 0, -1);
        hit.normal = -hit.dir;
        CCoopRevive::ForceDeath lethal;
        ServerHit(hit);
        ++killed;
    }
    m_failRepairHud = true;
    CryLogAlways("[CrysisCoop] COOP team fail reason=%s killed=%d", reason, killed);
}

void CCoopRules::ReachCheckpoint(const string& name)
{
    if (!m_coop || !gEnv->bServer) return;
    // The save follows the player who walked into its trigger; the source saves where that player stands.
    ScriptHandle enteredId;
    IScriptTable* script = GetEntity()->GetScriptTable();
    CActor* leader = script && script->GetValue("coopLastEnter", enteredId) ? GetActorByEntityId(EntityId(enteredId.n)) : nullptr;
    if (leader && (leader->GetHealth() <= 0 || leader->GetSpectatorMode())) leader = nullptr;
    for (int channel : m_joinedChannels)
    {
        CActor* actor = GetActorByChannelId(channel);
        if (!leader && actor && actor->GetHealth() > 0 && !actor->GetSpectatorMode()) leader = actor;
    }
    if (!leader)
    {
        CryLogAlways("[CrysisCoop] COOP save ignored name=%s reason=no-living-player", name.c_str());
        return;
    }
    ++m_save.count;
    m_save.name = name;
    m_save.pos = leader->GetEntity()->GetWorldPos();
    m_save.angles = Ang3(leader->GetEntity()->GetWorldRotation());
    m_save.platform = 0;
    // On a kinematic platform (a sequence or graph moves it), the position on the platform.
    pe_status_living living;
    IPhysicalEntity* physics = leader->GetEntity()->GetPhysics();
    if (physics && physics->GetStatus(&living) && !living.bFlying && living.pGroundCollider &&
        living.pGroundCollider->GetType() == PE_STATIC)
        if (IEntity* platform = gEnv->pEntitySystem->GetEntityFromPhysics(living.pGroundCollider))
        {
            m_save.platform = platform->GetId();
            m_save.onPlatform = platform->GetWorldTM().GetInverted().TransformPoint(m_save.pos);
        }
    // A player in a vehicle stands up beside it.
    if (IVehicle* vehicle = leader->GetLinkedVehicle())
        m_save.pos = vehicle->GetEntity()->GetWorldPos() + vehicle->GetEntity()->GetWorldRotation().GetColumn0() * 3.0f;
    // What each living player carries now is what they respawn with; the dead keep the last save's.
    for (int channel : m_joinedChannels)
    {
        CActor* actor = GetActorByChannelId(channel);
        if (!actor || !actor->GetInventory() || actor->GetHealth() <= 0 || actor->GetSpectatorMode()) continue;
        // A level's opening save can come while the team's equipment waits for
        // everyone (empty hands): its pack or carried inventory is given later.
        if ((m_equipmentDeferred && !m_teamEquipped) || m_pendingEquipment.count(actor->GetEntityId())) continue;
        m_savedPlayers[channel] = SaveInventory(actor);
    }
    CryLogAlways("[CrysisCoop] COOP save name=%s count=%d channel=%u x=%.3f y=%.3f z=%.3f platform=%u",
        name.c_str(), m_save.count, leader->GetChannelId(), m_save.pos.x, m_save.pos.y, m_save.pos.z, m_save.platform);
    // What the source's HUD shows and plays after a flow graph's save.
    SendFlowEvent(eFlow_Message, "@game_saved");
}

Vec3 CCoopRules::SavedPosition() const
{
    IEntity* platform = m_save.platform ? gEnv->pEntitySystem->GetEntity(m_save.platform) : nullptr;
    return platform ? platform->GetWorldTM().TransformPoint(m_save.onPlatform) : m_save.pos;
}

Vec3 CCoopRules::RespawnPoint() const
{
    if (m_save.count) return SavedPosition();
    IEntity* spawn = gEnv->pEntitySystem->FindEntityByName("CoopSpawn1");
    return spawn ? SpawnOrigin(spawn) : Vec3(ZERO);
}

CCoopRules::SavedPlayer CCoopRules::SaveInventory(CActor* actor) const
{
    SavedPlayer saved;
    IInventory* inventory = actor->GetInventory();
    auto* classes = gEnv->pEntitySystem->GetClassRegistry();
    for (int slot = 0; slot < inventory->GetCount(); ++slot)
        if (IEntity* item = gEnv->pEntitySystem->GetEntity(inventory->GetItem(slot)))
            saved.items.push_back(item->GetClass()->GetName());
    for (const auto& ammo : PlayerAmmo)
        if (IEntityClass* type = classes->FindClass(ammo.name))
            saved.ammo[ammo.name] = inventory->GetAmmoCount(type);
    // In a vehicle or a scene the weapon is put away: the one that comes back into the hands afterwards.
    IEntity* hands = nullptr;
    if (IItem* current = actor->GetCurrentItem()) hands = current->GetEntity();
    if (!hands) hands = gEnv->pEntitySystem->GetEntity(inventory->GetHolsteredItem());
    if (!hands) hands = gEnv->pEntitySystem->GetEntity(inventory->GetLastItem());
    if (hands) saved.current = hands->GetClass()->GetName();
    return saved;
}

// One line per player, the same form when the weapons are stored, read again and given: they can be compared.
void CCoopRules::LogInventory(const char* what, const char* name, const SavedPlayer& saved)
{
    std::map<string, int> items;
    for (const string& item : saved.items) ++items[item];
    string text, part;
    for (const auto& item : items) { part.Format(" %sx%d", item.first.c_str(), item.second); text += part; }
    text += " |";
    for (const auto& ammo : saved.ammo)
        if (ammo.second > 0) { part.Format(" %s=%d", ammo.first.c_str(), ammo.second); text += part; }
    CryLogAlways("[SplitScreen] WEAPONS %s %s hands=%s items:%s", what, name, saved.current.c_str(), text.c_str());
}

void CCoopRules::StoreTeamInventory()
{
    if (!m_coop || !gEnv->bServer) return;
    s_carried.clear();
    for (int channel : m_joinedChannels)
    {
        CActor* actor = GetActorByChannelId(channel);
        if (!actor || !actor->GetInventory()) continue;
        if (actor->GetHealth() <= 0 || actor->GetSpectatorMode())
        {
            // Dead as the level ends: what they carried while still alive.
            auto alive = m_aliveInventory.find(channel);
            if (alive == m_aliveInventory.end()) continue;
            s_carried[channel] = alive->second;
            CryLogAlways("[CrysisCoop] COOP inventory stored channel=%d from last alive items=%u", channel, unsigned(alive->second.items.size()));
            continue;
        }
        SavedPlayer& saved = s_carried[channel] = SaveInventory(actor);
        saved.name = actor->GetEntity()->GetName();
        CryLogAlways("[CrysisCoop] COOP inventory stored channel=%d items=%u current=%s", channel, unsigned(saved.items.size()),
            saved.current.c_str());
    }
    for (const auto& carried : s_carried) LogInventory("stored", carried.second.name.c_str(), carried.second);
    CryLogAlways("[CrysisCoop] COOP inventory stored players=%u", unsigned(s_carried.size()));
}

void CCoopRules::KeepTeamInventory(const char* map) const
{
    if (SplitScreen::AutoStartPlayers() <= 0) return;
    string text, line;
    text.Format("level %s\n", map);
    for (const auto& carried : s_carried)
    {
        const SavedPlayer& saved = carried.second;
        if (saved.name.empty()) continue;
        text += "player " + saved.name + "\n";
        if (!saved.current.empty()) text += "current " + saved.current + "\n";
        for (const string& item : saved.items) text += "item " + item + "\n";
        for (const auto& ammo : saved.ammo)
            if (ammo.second > 0)
            {
                line.Format("ammo %s %d\n", ammo.first.c_str(), ammo.second);
                text += line;
            }
    }
    SplitScreen::WriteTeam(text);
}

// Once per server start: the weapons the team brought into this chapter, when it is the one they had reached.
void CCoopRules::LoadTeamInventory()
{
    static bool s_loaded = false;
    if (s_loaded || SplitScreen::AutoStartPlayers() <= 0) return;
    s_loaded = true;
    ILevel* level = g_pGame->GetIGameFramework()->GetILevelSystem()->GetCurrentLevel();
    const char* name = level && level->GetLevelInfo() ? level->GetLevelInfo()->GetName() : nullptr;
    if (!s_carried.empty() || !name) return;
    const string text = SplitScreen::ReadTeam();
    std::map<int, SavedPlayer> team;
    SavedPlayer* player = nullptr;
    bool here = false;
    for (int start = 0; start < int(text.length());)
    {
        int end = int(text.find('\n', start));
        if (end < 0) end = int(text.length());
        const string line = text.substr(start, end - start);
        start = end + 1;
        char key[16] = {}, value[64] = {};
        int count = 0;
        if (sscanf(line.c_str(), "%15s %63s %d", key, value, &count) < 2) continue;
        if (!strcmp(key, "level")) here = !stricmp(value, name);
        else if (!strcmp(key, "player")) { player = &team[-1 - int(team.size())]; player->name = value; }
        else if (!player) continue;
        else if (!strcmp(key, "current")) player->current = value;
        else if (!strcmp(key, "item")) player->items.push_back(value);
        else if (!strcmp(key, "ammo")) player->ammo[value] = count;
    }
    if (here) s_carried.swap(team);
    for (const auto& carried : s_carried) LogInventory("read", carried.second.name.c_str(), carried.second);
    CryLogAlways("[SplitScreen] team weapons of the last session: level=%s fits=%d players=%u", name, here ? 1 : 0, unsigned(s_carried.size()));
}

// Weapons from the file are found by the player's name, which can arrive a moment after the player.
bool CCoopRules::AwaitsName(CActor* actor)
{
    if (s_carried.empty() || s_carried.begin()->first >= 0) return false;
    const char* name = actor->GetEntity()->GetName();
    if (!strnicmp(name, "Player", 6) && name[6] >= '1' && name[6] <= '4' && !name[7]) return false;
    const float now = gEnv->pTimer->GetCurrTime();
    return now - m_nameWaits.insert(std::make_pair(actor->GetEntityId(), now)).first->second < 8;
}

// The source's level names and the co-op levels made from them.
void CCoopRules::EndLevel(const string& next)
{
    if (!m_coop || !gEnv->bServer || m_levelEnding) return;
    static const char* const Levels[][2] = { { "village", "CoopVillage" }, { "rescue", "CoopRescue" }, { "harbor", "CoopHarbor" }, { "tank", "CoopTank" }, { "mine", "CoopMine" }, { "core", "CoopCore" }, { "ice", "CoopIce" }, { "sphere", "CoopSphere" }, { "ascension", "CoopAscension" }, { "fleet", "CoopFleet" } };
    const char* map = nullptr;
    for (const auto& level : Levels)
        if (!stricmp(next.c_str(), level[0])) map = level[1];
    auto* framework = g_pGame->GetIGameFramework();
    if (map && framework->GetILevelSystem()->GetLevelInfo(map))
    {
        // The clients follow the server into the next level, as in a map rotation,
        // keeping the DX10 server's physics and destruction ("x").
        m_levelEnding = true;
        CryLogAlways("[CrysisCoop] COOP level end next=%s map=%s carried=%u", next.c_str(), map, unsigned(s_carried.size()));
        KeepTeamInventory(map);
        // The launcher ends this server; if it does not, the server ends itself and the launcher starts it again as after a fault.
        if (SplitScreen::FreshStart(map)) { framework->ExecuteCommandNextFrame("quit"); return; }
        SplitScreen::ServerLoads(map);
        string command;
        command.Format("map %s%s", map, framework->IsImmersiveMPEnabled() ? " x" : "");
        framework->ExecuteCommandNextFrame(command.c_str());
        return;
    }
    m_levelEnding = true;
    if (next.empty() && CoopMode::Fleet())
    {
        // Reckoning ends the campaign: the single-player game leaves the level here.
        CryLogAlways("[CrysisCoop] COOP campaign complete");
        SendFade(true, 3, Vec3(0, 0, 0), true);
        // The scene graphs have faded to black: the credits roll, then every player leaves.
        SendFlowEvent(eFlow_Credits, "");
        return;
    }
    // The level after this one is not ported yet. Its graph faded the screen out.
    CryLogAlways("[CrysisCoop] COOP level end next=%s ported=0", next.c_str());
    SendFade(false, 2, Vec3(0, 0, 0), true);
    SendFlowEvent(eFlow_Message, "@coop_level_complete");
}

bool CCoopRules::TeamInGame()
{
    if (!m_coop || !gEnv->bServer || m_lobby.Waiting() || StartHolding()) return false;
    int connected = 0, inGame = 0;
    for (int channel : ExpectedChannels())
    {
        ++connected;
        CActor* actor = GetActorByChannelId(channel);
        if (actor && actor->GetHealth() > 0 && !actor->GetSpectatorMode()) ++inGame;
    }
    const float now = gEnv->pTimer->GetCurrTime();
    if (!inGame)
    {
        m_teamSince = -1;
        return false;
    }
    if (m_teamSince < 0) m_teamSince = now;
    // A second for the last one to settle in; a player still loading holds the team at most 90 s.
    return (inGame == connected && now - m_teamSince >= 1.0f) || now - m_teamSince >= 90.0f;
}

bool CCoopRules::TeamComplete()
{
    if (!TeamInGame()) return false;
    const std::set<int> channels = ExpectedChannels();
    for (int channel : channels)
    {
        CActor* actor = GetActorByChannelId(channel);
        if (!actor || actor->GetHealth() <= 0 || actor->GetSpectatorMode()) return false;
    }
    return !channels.empty();
}

// Connected channels, with those still loading the level: a channel the last
// level carried keeps its net channel while it loads, before it has an actor.
std::set<int> CCoopRules::ExpectedChannels() const
{
    // The game rules learn of a channel only once it has loaded; the server
    // knows it from its connection. Channel ids are small and counted up.
    std::set<int> channels;
    auto* framework = g_pGame->GetIGameFramework();
    for (int channel = 1; channel <= 64; ++channel)
        if (framework->GetNetChannel(channel)) channels.insert(channel);
    for (int channel : m_channelIds)
        if (framework->GetNetChannel(channel)) channels.insert(channel);
    return channels;
}

bool CCoopRules::StartHolding() const
{
    if (!m_coop || !gEnv->bServer) return false;
    // The opening (Island) waits for its players with its own flow.
    if (m_startHold < 0) m_startHold = static_cast<CCoopGame*>(g_pGame)->Intro().Enabled() ? 0 : 1;
    return m_startHold == 1;
}

bool CCoopRules::OnClientConnect(int channelId, bool isReset)
{
    // Lua revives a channel the last level carried at once; the hold keeps
    // it a spectator until the whole team has loaded.
    // Split-screen players join without a name, which Lua announces as "Nomad"; each
    // window renames its player to PlayerN once spawned.
    if (SplitScreen::AutoStartPlayers() > 0)
        if (INetChannel* channel = m_pGameFramework->GetNetChannel(channelId))
            if (!channel->GetNickname() || !*channel->GetNickname() || !stricmp(channel->GetNickname(), "Nomad"))
                channel->SetNickname("Player");
    const bool result = CGameRules::OnClientConnect(channelId, isReset);
    if (StartHolding()) HoldSpectator(GetActorByChannelId(channelId), false);
    return result;
}

void CCoopRules::ChangeSpectatorMode(CActor* actor, uint8 mode, EntityId target, bool resetAll)
{
    if (actor && gEnv->bServer && actor->IsPlayer() && StartHolding())
    {
        if (mode == CActor::eASM_None && actor->GetSpectatorMode() != CActor::eASM_Fixed)
            CryLogAlways("[CrysisCoop] COOP start hold join waits channel=%u", actor->GetChannelId());
        HoldSpectator(actor, m_startHoldEntered.count(int(actor->GetChannelId())) != 0);
        return;
    }
    CGameRules::ChangeSpectatorMode(actor, mode, target, resetAll);
}

namespace
{
bool StandsLevel(const Vec3& pos);
std::vector<EntityId> AreasAt(const Vec3& pos);
}

// A fixed view behind and above the team's start, facing the way it faces.
void CCoopRules::HoldSpectator(CActor* actor, bool move)
{
    if (!actor || !actor->IsPlayer()) return;
    if (actor->GetSpectatorMode() != CActor::eASM_Fixed)
        CGameRules::ChangeSpectatorMode(actor, CActor::eASM_Fixed, 0, false);
    if (!move) return;
    if (!m_holdCameraSet)
    {
        IEntity* spawn = gEnv->pEntitySystem->FindEntityByName("CoopSpawn1");
        if (!spawn) return;
        m_holdCameraSet = true;
        Vec3 forward = spawn->GetRotation().GetColumn1();
        forward.z = 0;
        forward.NormalizeSafe(Vec3(0, 1, 0));
        const Vec3 eye = SpawnOrigin(spawn) + Vec3(0, 0, 1.7f);
        // Behind the start first, then round it: a point the start can see,
        // with ground below and room around, in the same areas as the start
        // (no hazard or kill trigger of its own). Else just above the start.
        const std::vector<EntityId> home = AreasAt(eye);
        const int Turns[] = { 4, 3, 5, 2, 6, 1, 7, 0 };
        m_holdCameraPos = eye + Vec3(0, 0, 2.5f);
        for (int turn : Turns)
        {
            const Vec3 side = Matrix33::CreateRotationZ(turn * gf_PI / 4) * forward;
            const Vec3 at = eye + side * 8 + Vec3(0, 0, 4);
            const int clear = rwi_stop_at_pierceable | rwi_colltype_any;
            ray_hit hit;
            if (gEnv->pPhysicalWorld->RayWorldIntersection(eye, at - eye, ent_all, clear, &hit, 1)) continue;
            if (!gEnv->pPhysicalWorld->RayWorldIntersection(at, Vec3(0, 0, -12), ent_static | ent_terrain, clear, &hit, 1)) continue;
            bool room = true;
            for (int i = 0; i < 6 && room; ++i)
            {
                static const Vec3 Dirs[] = { Vec3(1,0,0), Vec3(-1,0,0), Vec3(0,1,0), Vec3(0,-1,0), Vec3(0,0,1), Vec3(0,0,-1) };
                room = !gEnv->pPhysicalWorld->RayWorldIntersection(at, Dirs[i] * 1.5f, ent_all, clear, &hit, 1);
            }
            if (!room || AreasAt(at) != home) continue;
            m_holdCameraPos = at;
            break;
        }
        const Vec3 look = eye + forward * 15 - m_holdCameraPos;
        m_holdCameraAngles = Ang3(Quat::CreateRotationVDir(look.GetNormalizedSafe(forward)));
        CryLogAlways("[CrysisCoop] COOP start hold camera x=%.3f y=%.3f z=%.3f pitch=%.3f yaw=%.3f",
            m_holdCameraPos.x, m_holdCameraPos.y, m_holdCameraPos.z, m_holdCameraAngles.x, m_holdCameraAngles.z);
    }
    MovePlayer(actor, m_holdCameraPos, m_holdCameraAngles);
}

// Players wait as spectators until every connected one has loaded the level (at
// most 180 s: a single-core PC loads a level in over 100), then all are revived
// together; a later one joins on its own.
void CCoopRules::UpdateStartHold()
{
    if (!StartHolding() || m_lobby.Waiting()) return;
    const std::set<int> expected = ExpectedChannels();
    int ready = 0;
    for (int channel : expected)
        if (m_startHoldEntered.count(channel) && GetActorByChannelId(channel)) ++ready;
    if (!ready) return;
    const float now = gEnv->pTimer->GetCurrTime();
    if (m_startHoldSince < 0) m_startHoldSince = now;
    auto* storage = g_pGame->GetServerSynchedStorage();
    const int shown = ready * 16 + int(expected.size());
    if (shown != m_startHoldShown)
    {
        m_startHoldShown = shown;
        if (storage) storage->SetGlobalValue(StartHoldKey, shown);
        CryLogAlways("[CrysisCoop] COOP start hold ready=%d expected=%d", ready, int(expected.size()));
    }
    if (ready < int(expected.size()) && now - m_startHoldSince < 180) return;
    m_startHold = 0;
    if (storage) storage->SetGlobalValue(StartHoldKey, 0);
    CryLogAlways("[CrysisCoop] COOP start hold released ready=%d expected=%d waited=%.1f",
        ready, int(expected.size()), now - m_startHoldSince);
    for (int channel : m_startHoldEntered)
        if (CActor* actor = GetActorByChannelId(channel))
            if (g_pGame->GetIGameFramework()->GetNetChannel(channel) && actor->GetSpectatorMode())
                CGameRules::ChangeSpectatorMode(actor, CActor::eASM_None, 0, false);
}

void CCoopRules::DrawStartHold()
{
    if (!m_coop || !gEnv->bClient || !gEnv->pRenderer) return;
    auto* storage = g_pGame->GetSynchedStorage();
    int value = 0;
    if (!storage || !storage->GetGlobalValue(StartHoldKey, value) || value <= 0) return;
    auto* local = static_cast<CActor*>(g_pGame->GetIGameFramework()->GetClientActor());
    if (!local || !local->GetSpectatorMode()) return;
    string text;
    text.Format("Waiting for the other players %d/%d", value / 16, value % 16);
    static_cast<CCoopGame*>(g_pGame)->SplitMenu().DrawMiddle(432, text.c_str(), 18);
}

void CCoopRules::SendFade(bool out, float duration, const Vec3& color, bool useCurrent)
{
    string arg;
    arg.Format("%f,%f,%f,%f,%d", duration, color.x, color.y, color.z, useCurrent ? 1 : 0);
    SendFlowEvent(eFlow_Fade, out ? "out" : "in", arg);
}

// Camera:CameraShake is the engine's; the client runs it for its own view. A shake
// placed at the player is placed at this client's player.
void CCoopRules::ApplyCameraShake(const string& values)
{
    Vec3 position(ZERO);
    float radius = 0, strength = 0, duration = 0, frequency = 0;
    int atPlayer = 0;
    if (sscanf(values.c_str(), "%f,%f,%f,%f,%f,%f,%f,%d", &position.x, &position.y, &position.z, &radius, &strength, &duration,
            &frequency, &atPlayer) != 8)
        return;
    IActor* player = g_pGame->GetIGameFramework()->GetClientActor();
    if (atPlayer && player) position = player->GetEntity()->GetWorldPos();
    if (!m_cameraShake)
    {
        IFlowSystem* flow = g_pGame->GetIGameFramework()->GetIFlowSystem();
        m_cameraShake = flow ? flow->CreateFlowGraph() : nullptr;
        m_cameraShakeNode = m_cameraShake ? m_cameraShake->CreateNode("Camera:CameraShake", "CoopCameraShake") : InvalidFlowNodeId;
        if (m_cameraShakeNode == InvalidFlowNodeId)
        {
            CryLogAlways("[CrysisCoop] FLOW camera shake unavailable");
            m_cameraShake = nullptr;
            return;
        }
        m_cameraShake->SetEnabled(true);
        m_cameraShake->SetActive(true);
        m_cameraShake->InitializeValues();
    }
    SFlowNodeConfig config;
    m_cameraShake->GetNodeConfiguration(m_cameraShakeNode, config);
    TFlowPortId trigger = InvalidFlowPortId;
    for (TFlowPortId port = 0; config.pInputPorts && config.pInputPorts[port].name; ++port)
    {
        const char* name = config.pInputPorts[port].name;
        if (!strcmp(name, "Position")) m_cameraShake->SetInputValue(m_cameraShakeNode, port, TFlowInputData(position));
        else if (!strcmp(name, "Radius")) m_cameraShake->SetInputValue(m_cameraShakeNode, port, TFlowInputData(radius));
        else if (!strcmp(name, "Strength")) m_cameraShake->SetInputValue(m_cameraShakeNode, port, TFlowInputData(strength));
        else if (!strcmp(name, "Duration")) m_cameraShake->SetInputValue(m_cameraShakeNode, port, TFlowInputData(duration));
        else if (!strcmp(name, "Frequency")) m_cameraShake->SetInputValue(m_cameraShakeNode, port, TFlowInputData(frequency));
        else if (!strcmp(name, "t_Activate") || !strcmp(name, "Activate")) trigger = port;
    }
    if (trigger == InvalidFlowPortId) return;
    m_cameraShake->ActivatePort(SFlowAddress(m_cameraShakeNode, trigger, false), true);
    m_cameraShake->Update();
}

// Crysis:ItemAnimation on this client's selected item, as the original node does it.
namespace
{
struct CoopItemUnbusy { void execute(CItem* item) { item->SetBusy(false); } };
struct CoopItemAnimation
{
    string animation;
    bool busy;
    void execute(CItem* item)
    {
        item->PlayAnimation(animation.c_str());
        if (!busy) return;
        item->SetBusy(true);
        item->GetScheduler()->TimerAction(item->GetCurrentAnimationTime(CItem::eIGS_FirstPerson),
            CSchedulerAction<CoopItemUnbusy>::Create(), false);
    }
};
}

void CCoopRules::ApplyItemAnimation(const string& animation, bool busy)
{
    auto* player = static_cast<CActor*>(g_pGame->GetIGameFramework()->GetClientActor());
    CItem* item = player ? static_cast<CItem*>(player->GetCurrentItem()) : nullptr;
    if (!item) return;
    CoopItemAnimation action;
    action.animation = animation;
    action.busy = busy;
    item->GetScheduler()->ScheduleAction(CSchedulerAction<CoopItemAnimation>::Create(action));
}

ColorF CCoopRules::Fade::Current() const
{
    ColorF color;
    color.lerpFloat(from, to, duration > 0 ? clamp_tpl(time / duration, 0.0f, 1.0f) : 1.0f);
    return color;
}

// What CrysisFX:ScreenFader does to the local screen (Mod/Nodes/FlowFadeNode.cpp).
void CCoopRules::ApplyFade(const string& direction, const string& arg)
{
    float duration = 0, r = 0, g = 0, b = 0;
    int useCurrent = 1;
    sscanf(arg.c_str(), "%f,%f,%f,%f,%d", &duration, &r, &g, &b, &useCurrent);
    const bool out = direction == "out";
    const ColorF target(r, g, b, out ? 1.0f : 0.0f);
    if (!m_fade.used || !useCurrent) m_fade.from = ColorF(r, g, b, out ? 0.0f : 1.0f);
    else m_fade.from = m_fade.Current();
    m_fade.to = target;
    m_fade.duration = max(0.0f, duration);
    m_fade.time = 0;
    m_fade.active = m_fade.used = true;
    CryLogAlways("[CrysisCoop] FLOW fade %s duration=%.2f", direction.c_str(), duration);
}

void CCoopRules::DrawFade(float frameTime)
{
    if (!m_fade.active || !gEnv->pRenderer) return;
    m_fade.time += frameTime;
    const ColorF color = m_fade.Current();
    // A finished fade-in goes away; a fade-out stays drawn until the next fade.
    if (m_fade.time >= m_fade.duration && m_fade.to.a <= 0)
    {
        m_fade.active = false;
        return;
    }
    gEnv->pRenderer->SetState(GS_BLSRC_SRCALPHA | GS_BLDST_ONEMINUSSRCALPHA | GS_NODEPTHTEST);
    gEnv->pRenderer->Draw2dImage(0, 0, 800, 600, 0, 0, 1, 1, 0, 0, color.r, color.g, color.b, color.a);
}

void CCoopRules::SpawnPlacedItems()
{
    ILevel* level = g_pGame->GetIGameFramework()->GetILevelSystem()->GetCurrentLevel();
    if (m_itemsSpawned || !level) return;
    m_itemsSpawned = true;
    XmlNodeRef items = gEnv->pSystem->LoadXmlFile((string(level->GetLevelInfo()->GetPath()) + "/items.xml").c_str());
    if (!items) return;
    int spawned = 0;
    for (int i = 0; i < items->getChildCount(); ++i)
    {
        XmlNodeRef item = items->getChild(i);
        // A scene's prop weapon is each client's own (SpawnSceneItems).
        if (item->haveAttr("Scene")) continue;
        SEntitySpawnParams params;
        params.pClass = gEnv->pEntitySystem->GetClassRegistry()->FindClass(item->getAttr("Class"));
        if (!params.pClass) continue;
        params.sName = item->getAttr("Name");
        item->getAttr("Pos", params.vPosition);
        item->getAttr("Rotate", params.qRotation);
        params.nFlags = 0;
        // Its archetype's initialSetup attaches the scope or launcher the level placed it with;
        // the item sends its accessories to each client (InitClient).
        if (item->haveAttr("Archetype"))
            params.pArchetype = gEnv->pEntitySystem->LoadEntityArchetype(item->getAttr("Archetype"));
        if (gEnv->pEntitySystem->SpawnEntity(params)) ++spawned;
    }
    CryLogAlways("[CrysisCoop] COOP placed items spawned=%d listed=%d", spawned, items->getChildCount());
}

// The weapons a level's scene holds on a character's bone (Ascension's opening, where the
// player fires out of the VTOL). As net objects they would lose their parent and GUID, so
// each client spawns them alone, under the level's GUID: its movie shows, hides and fires them.
void CCoopRules::SpawnSceneItems()
{
    ILevel* level = g_pGame->GetIGameFramework()->GetILevelSystem()->GetCurrentLevel();
    if (m_sceneItemsSpawned || !level) return;
    m_sceneItemsSpawned = true;
    XmlNodeRef items = gEnv->pSystem->LoadXmlFile((string(level->GetLevelInfo()->GetPath()) + "/items.xml").c_str());
    if (!items) return;
    int spawned = 0, listed = 0;
    for (int i = 0; i < items->getChildCount(); ++i)
    {
        XmlNodeRef item = items->getChild(i);
        if (!item->haveAttr("Scene")) continue;
        ++listed;
        const EntityGUID guid = _strtoui64(item->getAttr("Guid"), nullptr, 16);
        IEntity* parent = gEnv->pEntitySystem->GetEntity(gEnv->pEntitySystem->FindEntityByGuid(_strtoui64(item->getAttr("Parent"), nullptr, 16)));
        SEntitySpawnParams params;
        params.pClass = gEnv->pEntitySystem->GetClassRegistry()->FindClass(item->getAttr("Class"));
        if (!params.pClass || !parent || gEnv->pEntitySystem->FindEntityByGuid(guid)) continue;
        params.sName = item->getAttr("Name");
        params.guid = guid;
        // The level's transform is the parent's space.
        item->getAttr("Pos", params.vPosition);
        item->getAttr("Rotate", params.qRotation);
        params.nFlags = ENTITY_FLAG_CLIENT_ONLY;
        IEntity* entity = gEnv->pEntitySystem->SpawnEntity(params);
        if (!entity) continue;
        parent->AttachChild(entity);
        int hidden = 0;
        item->getAttr("Hidden", hidden);
        entity->Hide(hidden != 0);
        ++spawned;
    }
    CryLogAlways("[CrysisCoop] COOP scene items spawned=%d listed=%d", spawned, listed);
}

static bool HasGun(const std::vector<string>& items)
{
    for (const string& item : items)
        for (const char* gun : { "SCAR", "SCARTutorial", "FY71", "SMG", "Shotgun", "GaussRifle", "DSG1", "Hurricane", "SOCOM", "AlienMount", "MOAR", "MOAC", "TACGun" })
            if (!stricmp(item.c_str(), gun)) return true;
    return false;
}

// The pack the source's start gives, or what the player brought from the last level.
void CCoopRules::Equip(CActor* actor)
{
    auto* items = g_pGame->GetIGameFramework()->GetIItemSystem();
    // Players keep their channels through the map change. Same-named players
    // get their "(n)" suffixes in join order, so a name is used only for a
    // player who rejoined between levels and only when it is unambiguous.
    auto carried = s_carried.find(int(actor->GetChannelId()));
    if (carried == s_carried.end())
    {
        int matches = 0;
        for (auto it = s_carried.begin(); it != s_carried.end(); ++it)
            if (it->second.name == actor->GetEntity()->GetName() && !GetActorByChannelId(it->first) && !matches++) carried = it;
        if (matches != 1) carried = s_carried.end();
    }
    // Back in the running level on a new channel (a crash, or left and joined again): what this
    // player carried a moment before leaving, not the level's opening pack.
    const int self = int(actor->GetChannelId());
    if (SplitScreen::AutoStartPlayers() > 0 && carried == s_carried.end() && !m_savedPlayers.count(self) && !m_aliveInventory.count(self))
    {
        int gone = 0;
        auto left = m_aliveInventory.end();
        bool named = false;
        for (auto it = m_aliveInventory.begin(); it != m_aliveInventory.end(); ++it)
        {
            if (GetActorByChannelId(it->first) || m_pGameFramework->GetNetChannel(it->first)) continue;
            ++gone;
            if (it->second.name == actor->GetEntity()->GetName()) { left = it; named = true; }
            else if (!named) left = it;
        }
        // The name may not have arrived yet; then only one missing player leaves no doubt. A name that has
        // arrived and is another one is a new player, who must not get what the missing one comes back for.
        int own = 0, theirs = 0;
        if (!named && gone && sscanf(actor->GetEntity()->GetName(), "Player%d", &own) == 1 && sscanf(left->second.name.c_str(), "Player%d", &theirs) == 1 && own != theirs)
        {
            CryLogAlways("[SplitScreen] join: channel=%d is %s, not %s who left", self, actor->GetEntity()->GetName(), left->second.name.c_str());
            gone = 0;
        }
        if (gone && (named || gone == 1))
        {
            m_savedPlayers[self] = left->second;
            CryLogAlways("[SplitScreen] rejoin: channel=%d gets the %u items of %s (channel %d)", self,
                unsigned(left->second.items.size()), left->second.name.c_str(), left->first);
            const float now = gEnv->pTimer->GetCurrTime();
            if (left->second.vehicle) m_seatReturns[actor->GetEntityId()] = { left->second.vehicle, left->second.seat, now + 2, now + 20 };
            m_aliveInventory.erase(left);
        }
    }
    // The level has taken or swapped the team's items (Awakening's capture, Reckoning's bridge) while this
    // player was away, dead or not yet in the game: they get what a teammate has now, not empty hands.
    const auto own = m_savedPlayers.find(self);
    if (SplitScreen::AutoStartPlayers() > 0 && m_disarmed && (own == m_savedPlayers.end() || own->second.items.empty()))
    {
        SavedPlayer copy;
        string from;
        for (int channel : m_joinedChannels)
        {
            CActor* mate = channel != self ? GetActorByChannelId(channel) : nullptr;
            if (!mate || !mate->GetInventory()) continue;
            const bool living = mate->GetHealth() > 0 && !mate->GetSpectatorMode();
            const auto last = m_savedPlayers.find(channel);
            if (!living && last == m_savedPlayers.end()) continue;
            SavedPlayer theirs = living ? SaveInventory(mate) : last->second;
            if (theirs.items.empty()) continue;
            if (!copy.items.empty() && !living) continue;
            copy = theirs;
            from = mate->GetEntity()->GetName();
            if (living) break;
        }
        if (!copy.items.empty())
        {
            copy.name = actor->GetEntity()->GetName();
            copy.vehicle = 0;
            m_savedPlayers[self] = copy;
            CryLogAlways("[SplitScreen] items: channel=%d gets the same %u items as %s", self, unsigned(copy.items.size()), from.c_str());
        }
    }
    // Awakening's capture takes every weapon, and only what is picked up after it goes on to Core. Whoever
    // brings no gun starts with the chapter's own pack instead of staying unarmed to the end of the campaign.
    if (SplitScreen::AutoStartPlayers() > 0 && carried != s_carried.end() && !CoopMode::Fleet() && !HasGun(carried->second.items))
    {
        CryLogAlways("[SplitScreen] channel=%d brought no gun (%u items): gets the chapter's pack", self, unsigned(carried->second.items.size()));
        s_carried.erase(carried);
        carried = s_carried.end();
    }
    const char* select = nullptr;
    // InstantAction's EquipPlayer gave the multiplayer loadout: cloak, offhand, fists and a
    // SOCOM. The packs hold the first three as well, and as unique items they stay; the
    // pistol is not, and made every pack's pistol a second one, a forced pair from the start.
    if (IInventory* inventory = actor->GetInventory())
        if (IEntityClass* pistol = gEnv->pEntitySystem->GetClassRegistry()->FindClass("SOCOM"))
            while (const EntityId id = inventory->GetItemByClass(pistol))
            {
                inventory->RemoveItem(id);
                gEnv->pEntitySystem->RemoveEntity(id);
            }
    // Reckoning's start takes everything and gives its own pack, whatever the
    // player brought from Ascension (the source's RemoveAllItems).
    if (carried != s_carried.end() && CoopMode::Fleet())
    {
        s_carried.erase(carried);
        items->GetIEquipmentManager()->GiveEquipmentPack(actor, "Player_Fleet", false, false);
        select = "AlienCloak";
    }
    else if (carried != s_carried.end())
    {
        // As Inventory:RestorePlayerInventory at the next level's start.
        if (IInventory* inventory = actor->GetInventory()) inventory->Destroy();
        if (!m_savedPlayers.count(actor->GetChannelId())) m_savedPlayers[actor->GetChannelId()] = carried->second;
        CryLogAlways("[CrysisCoop] COOP inventory carried channel=%u items=%u", actor->GetChannelId(), unsigned(carried->second.items.size()));
        s_carried.erase(carried);
    }
    else if (CoopMode::Village())
    {
        items->GetIEquipmentManager()->GiveEquipmentPack(actor, "Player_Village", false, false);
        select = "FY71";
    }
    else if (CoopMode::Rescue())
    {
        items->GetIEquipmentManager()->GiveEquipmentPack(actor, "Player_Rescue", false, false);
        select = "FY71";
    }
    else if (CoopMode::Harbor())
    {
        items->GetIEquipmentManager()->GiveEquipmentPack(actor, "Player_Harbor", false, false);
        select = "FY71";
    }
    else if (m_disarmed)
    {
        // Only what the level gave back since it took the team's items (saved below).
        if (IInventory* inventory = actor->GetInventory()) inventory->Destroy();
    }
    else if (CoopMode::Tank())
    {
        items->GetIEquipmentManager()->GiveEquipmentPack(actor, "Player_Tank", false, false);
        select = "FY71";
    }
    else if (CoopMode::Mine())
    {
        // The start graph's pack; its unique AddItem SOCOM adds nothing to the pack's
        // pistol. Its SelectItem names a SCAR the pack lacks, so the pack's primary
        // rifle stays in hand.
        items->GetIEquipmentManager()->GiveEquipmentPack(actor, "Player_Mine", false, false);
        select = "FY71";
    }
    else if (CoopMode::Fleet())
    {
        // Unarmed on the carrier's deck, as in the source.
        items->GetIEquipmentManager()->GiveEquipmentPack(actor, "Player_Fleet", false, false);
        select = "AlienCloak";
    }
    else if (CoopMode::Ascension())
    {
        items->GetIEquipmentManager()->GiveEquipmentPack(actor, "Player_Ascension", false, false);
        select = "SCAR";
    }
    else if (CoopMode::Sphere())
    {
        items->GetIEquipmentManager()->GiveEquipmentPack(actor, "Player_Sphere", false, false);
        select = "AlienMount";
    }
    else if (CoopMode::Ice())
    {
        items->GetIEquipmentManager()->GiveEquipmentPack(actor, "Player_Ice", false, false);
        select = "FY71";
    }
    else if (CoopMode::Core())
    {
        items->GetIEquipmentManager()->GiveEquipmentPack(actor, "Player_Core", false, false);
        select = "SMG";
    }
    else
    {
        items->GetIEquipmentManager()->GiveEquipmentPack(actor, "Player_Island_Full", false, false);
        items->GiveItem(actor, "Binoculars", false, false, false);
        items->GiveItem(actor, "NightVision", false, false, false);
        // The source's tutorial graph selects it; a server selection stays local.
        select = "SCAR";
    }
    if (select)
    {
        actor->SelectItemByName(select, false);
        actor->GetGameObject()->InvokeRMI(CActor::ClSelectItemByName(), CActor::SelectItemParams(select), eRMI_ToRemoteClients);
    }
    RestoreSavedInventory(actor);
}

void CCoopRules::EquipTeam()
{
    if (!gEnv->bServer || m_teamEquipped) return;
    m_teamEquipped = true;
    for (int channel : m_joinedChannels)
        if (CActor* actor = GetActorByChannelId(channel))
            m_pendingEquipment.insert(actor->GetEntityId());
    CryLogAlways("[CrysisCoop] COOP team equipped players=%u", unsigned(m_pendingEquipment.size()));
}

void CCoopRules::DisarmTeam()
{
    if (!m_coop || !gEnv->bServer) return;
    m_disarmed = true;
    m_savedPlayers.clear();
    // What somebody left with before this no longer counts when they come back.
    m_aliveInventory.clear();
    for (int channel : m_joinedChannels)
    {
        CActor* actor = GetActorByChannelId(channel);
        if (!actor || !actor->GetInventory()) continue;
        // As a respawn does (CGameRules::RevivePlayer): the windows forget the items too. Destroy alone left the
        // fists, hands and binoculars in every window's inventory, and those handed out later were refused there.
        IInventory* inventory = actor->GetInventory();
        std::vector<EntityId> taken;
        for (int i = 0; i < inventory->GetCount(); ++i) taken.push_back(inventory->GetItem(i));
        actor->GetGameObject()->InvokeRMI(CActor::ClClearInventory(), CActor::NoParams(), eRMI_ToAllClients | eRMI_NoLocalCalls);
        inventory->Destroy();
        inventory->Clear();
        for (EntityId id : taken)
            if (gEnv->pEntitySystem->GetEntity(id)) gEnv->pEntitySystem->RemoveEntity(id);
        m_savedPlayers[channel] = SaveInventory(actor);
    }
    CryLogAlways("[CrysisCoop] COOP team disarmed players=%u", unsigned(m_savedPlayers.size()));
}

void CCoopRules::KeepTeamInventory()
{
    if (!m_coop || !gEnv->bServer || !m_disarmed) return;
    for (int channel : m_joinedChannels)
    {
        CActor* actor = GetActorByChannelId(channel);
        if (!actor || !actor->GetInventory() || actor->GetHealth() <= 0 || actor->GetSpectatorMode()) continue;
        m_savedPlayers[channel] = SaveInventory(actor);
    }
}

void CCoopRules::ShareItem(const char* itemClass)
{
    IEntityClass* type = gEnv->pEntitySystem->GetClassRegistry()->FindClass(itemClass);
    if (!m_coop || !gEnv->bServer || !type) return;
    int given = 0;
    for (int channel : m_joinedChannels)
    {
        CActor* actor = GetActorByChannelId(channel);
        IInventory* inventory = actor ? actor->GetInventory() : nullptr;
        if (inventory && actor->GetHealth() > 0 && !actor->GetSpectatorMode() && !inventory->GetItemByClass(type))
        {
            g_pGame->GetIGameFramework()->GetIItemSystem()->GiveItem(actor, itemClass, false, false, true);
            ++given;
        }
        // The dead get it on respawn; the living keep it if they die before the next save.
        const auto saved = m_savedPlayers.find(channel);
        if (saved != m_savedPlayers.end() && std::find(saved->second.items.begin(), saved->second.items.end(), itemClass) == saved->second.items.end())
            saved->second.items.push_back(itemClass);
    }
    CryLogAlways("[CrysisCoop] COOP team item=%s given=%d", itemClass, given);
}

// After the equipment pack, what the player carried at the last save point.
void CCoopRules::RestoreSavedInventory(CActor* actor)
{
    const auto saved = m_savedPlayers.find(actor->GetChannelId());
    IInventory* inventory = actor->GetInventory();
    if (saved == m_savedPlayers.end() || !inventory) return;
    auto* items = g_pGame->GetIGameFramework()->GetIItemSystem();
    auto* classes = gEnv->pEntitySystem->GetClassRegistry();
    int given = 0;
    // As many of each class as were saved: a pair of pistols comes back as a pair.
    std::map<string, int> wanted;
    for (const string& item : saved->second.items) ++wanted[item];
    // What the level hands out at its start (Recovery: FY71 and shotgun) but the player did not
    // carry at the save goes first: the weapon slots are limited, and the saved SCAR would not fit.
    if (!wanted.empty())
    {
        std::vector<EntityId> extra;
        for (int i = 0; i < inventory->GetCount(); ++i)
            if (IEntity* item = gEnv->pEntitySystem->GetEntity(inventory->GetItem(i)))
                if (!wanted.count(item->GetClass()->GetName())) extra.push_back(item->GetId());
        for (EntityId id : extra)
        {
            inventory->RemoveItem(id);
            gEnv->pEntitySystem->RemoveEntity(id);
        }
        if (!extra.empty()) CryLogAlways("[CrysisCoop] COOP save inventory removed %u level items", unsigned(extra.size()));
    }
    for (const auto& item : wanted)
        if (classes->FindClass(item.first.c_str()))
            for (int count = inventory->GetCountOfClass(item.first.c_str()); count < item.second; ++count)
            {
                items->GiveItem(actor, item.first.c_str(), false, false, false);
                ++given;
            }
    for (const auto& ammo : PlayerAmmo)
        if (IEntityClass* type = classes->FindClass(ammo.name))
        {
            const auto count = saved->second.ammo.find(ammo.name);
            inventory->SetAmmoCount(type, count == saved->second.ammo.end() ? 0 : count->second);
        }
    auto has = [&](const char* name) { IEntityClass* type = classes->FindClass(name); return type && inventory->GetItemByClass(type) != 0; };
    string hands = saved->second.current;
    // Bare hands or binoculars at the end of a chapter are no choice for the next one: whoever owns a gun starts with it.
    const bool bare = hands == "Fists" || hands == "OffHand" || hands == "Binoculars";
    if (hands.empty() || bare || !has(hands.c_str()))
    {
        // Nothing known to have been in the hands: the first weapon they own, never empty hands beside a full inventory.
        hands = "";
        for (const char* weapon : { "SCAR", "FY71", "SMG", "Shotgun", "GaussRifle", "DSG1", "Hurricane", "SOCOM", "Fists" })
            if (hands.empty() && has(weapon)) hands = weapon;
    }
    if (!hands.empty())
    {
        actor->SelectItemByName(hands.c_str(), false);
        actor->GetGameObject()->InvokeRMI(CActor::ClSelectItemByName(),
            CActor::SelectItemParams(hands.c_str()), eRMI_ToRemoteClients);
    }
    CryLogAlways("[CrysisCoop] COOP save inventory restored channel=%u items=%u given=%d current=%s hands=%s",
        actor->GetChannelId(), unsigned(saved->second.items.size()), given, saved->second.current.c_str(), hands.c_str());
    LogInventory("given", actor->GetEntity()->GetName(), SaveInventory(actor));
}

namespace
{
// Level ground under the player and all around it, within a step below.
bool StandsLevel(const Vec3& pos)
{
    for (int i = 0; i < 9; ++i)
    {
        const float angle = i * gf_PI / 4;
        const Vec3 at = pos + (i ? Vec3(cosf(angle), sinf(angle), 0) * 0.8f : Vec3(0, 0, 0));
        ray_hit hit;
        if (!gEnv->pPhysicalWorld->RayWorldIntersection(at + Vec3(0, 0, 1), Vec3(0, 0, -2.2f), ent_static | ent_terrain,
            rwi_stop_at_pierceable | (geom_colltype_player << rwi_colltype_bit), &hit, 1) || hit.n.z < 0.8f) return false;
    }
    return true;
}

// A floor under the player within a step below, level or not.
bool HasFloor(const Vec3& pos)
{
    ray_hit hit;
    return gEnv->pPhysicalWorld->RayWorldIntersection(pos + Vec3(0, 0, 1), Vec3(0, 0, -2.2f), ent_static | ent_terrain,
        rwi_stop_at_pierceable | (geom_colltype_player << rwi_colltype_bit), &hit, 1) > 0;
}

// A standing player at one point sees one at the other: the same room or open deck.
bool InView(const Vec3& from, const Vec3& to)
{
    const Vec3 eye(0, 0, 1.6f);
    ray_hit hit;
    return !gEnv->pPhysicalWorld->RayWorldIntersection(from + eye, to - from, ent_static | ent_terrain,
        rwi_stop_at_pierceable | rwi_colltype_any, &hit, 1);
}

// The areas (triggers, hazards) a point lies in.
std::vector<EntityId> AreasAt(const Vec3& pos)
{
    std::vector<EntityId> areas;
    IEntityItPtr entities = gEnv->pEntitySystem->GetEntityIterator();
    while (IEntity* entity = entities->Next())
        if (auto* area = static_cast<IEntityAreaProxy*>(entity->GetProxy(ENTITY_PROXY_AREA)))
            if (area->IsPointWithin(pos)) areas.push_back(entity->GetId());
    return areas;
}
}

bool CCoopRules::PlaceSpawn(EntityId playerId, IEntity* spawn, const Vec3& home, SpawnSearch search) const
{
    switch (search)
    {
    case SpawnSearch::NearLevel: return PlaceSpawnAround(playerId, spawn, home, true, false, true);
    case SpawnSearch::FarLevel: return PlaceSpawnAround(playerId, spawn, home, true, true, true);
    case SpawnSearch::NearSlope: return PlaceSpawnAround(playerId, spawn, home, false, false, true);
    case SpawnSearch::FarSlope: return PlaceSpawnAround(playerId, spawn, home, false, true, true);
    case SpawnSearch::TeammateLevel:
    case SpawnSearch::TeammateSlope:
        // Nothing near the point is left to stand on: beside a teammate who stands.
        for (int channel : m_joinedChannels)
        {
            const CActor* mate = GetActorByChannelId(channel);
            if (!mate || mate->GetEntityId() == playerId || mate->GetHealth() <= 0 || mate->GetSpectatorMode() ||
                CCoopRevive::Downed(mate->GetEntityId()) || mate->GetLinkedVehicle()) continue;
            if (PlaceSpawnAround(playerId, spawn, mate->GetEntity()->GetWorldPos(), search == SpawnSearch::TeammateLevel, false, true))
            {
                CryLogAlways("[CrysisCoop] COOP spawn beside teammate=%u name=%s", mate->GetChannelId(), spawn->GetName());
                return true;
            }
        }
        spawn->SetPos(home);
        return false;
    default:
        // The last resort, as before: the point itself even with no floor found under it.
        return PlaceSpawnAround(playerId, spawn, home, false, false, false);
    }
}

bool CCoopRules::PlaceSpawnAround(EntityId playerId, IEntity* spawn, const Vec3& home, bool level, bool far, bool floor) const
{
    // Try the authored floor before the terrain surface: Tank starts in a
    // tunnel well below the heightmap. On open slopes the surface is a fallback.
    static const float NearRadii[] = { 0, 1.5f, 3.0f, 4.5f };
    // Farther out only where the point can see: not through a wall into the next room.
    static const float FarRadii[] = { 6.0f, 8.0f, 10.0f, 12.0f, 15.0f };
    const float* radii = far ? FarRadii : NearRadii;
    const int radiusCount = far ? int(sizeof(FarRadii) / sizeof(*FarRadii)) : int(sizeof(NearRadii) / sizeof(*NearRadii));
    // The way the start faces first (the level lies ahead of it), then round it.
    const Vec3 facing = spawn->GetRotation().GetColumn1();
    const float ahead = atan2f(facing.y, facing.x);
    static const int Turns[] = { 0, 1, -1, 2, -2, 3, -3, 4 };
    for (int ground = 0; ground < 2; ++ground)
    for (int r = 0; r < radiusCount; ++r)
        for (int step = 0; step < (radii[r] > 0 ? 8 : 1); ++step)
        {
            const float radius = radii[r];
            const float angle = ahead + Turns[step] * gf_PI / 4;
            Vec3 pos = home + Vec3(cosf(angle) * radius, sinf(angle) * radius, 0);
            if (gEnv->p3DEngine)
            {
                const float terrain = gEnv->p3DEngine->GetTerrainElevation(pos.x, pos.y);
                if (ground) pos.z = max(home.z, terrain);
                else if (home.z < terrain)
                {
                    // An underground point needs a real nearby floor. This
                    // also lifts slope offsets out of the ground instead of
                    // accepting a capsule already buried in the heightmap.
                    ray_hit floor;
                    if (!gEnv->pPhysicalWorld->RayWorldIntersection(pos + Vec3(0, 0, 1), Vec3(0, 0, -4),
                        ent_static | ent_terrain | ent_rigid | ent_sleeping_rigid,
                        rwi_stop_at_pierceable | (geom_colltype_player << rwi_colltype_bit), &floor, 1)) continue;
                    pos.z = max(home.z, floor.pt.z + 0.05f);
                }
            }
            // A player put on a slope or a ledge's edge slips off (Sphere's cliff top);
            // one put over a hole falls into it.
            if (level ? !StandsLevel(pos) : floor && !HasFloor(pos)) continue;
            if (far && !InView(home, pos)) continue;
            if (!pos.IsEquivalent(spawn->GetWorldPos())) spawn->SetPos(pos);
            if (IsSpawnLocationSafe(playerId, spawn->GetId(), 0.82f, true, 0) &&
                TestSpawnLocationWithEnvironment(spawn->GetId(), playerId, 0.15f, 2))
            {
                if (radius > 0 || pos.z != home.z || !floor)
                    CryLogAlways("[CrysisCoop] COOP spawn moved name=%s x=%.3f y=%.3f z=%.3f floor=%d",
                        spawn->GetName(), pos.x, pos.y, pos.z, floor ? 1 : 0);
                return true;
            }
        }
    spawn->SetPos(home);
    return false;
}

// -coop_wipetest: after the first save point, the team walks away from it and dies.
void CCoopRules::UpdateWipeTest(float frameTime)
{
    const ICmdLine* line = gEnv->pSystem->GetICmdLine();
    if (!m_save.count || m_wipeTestStep >= 2 || !(line->FindArg(eCLAT_Pre, "coop_wipetest") ||
        (line->FindArg(eCLAT_Pre, "coop_revivetest") && m_reviveTestStep >= 7))) return;
    m_wipeTestTimer += frameTime;
    if (m_wipeTestStep == 0 && m_wipeTestTimer >= 8)
    {
        m_wipeTestStep = 1;
        for (int channel : m_joinedChannels)
            if (CActor* actor = GetActorByChannelId(channel))
            {
                const Vec3 pos = m_save.pos + Vec3(60.0f + 3.0f * channel, 0, 0);
                MovePlayer(actor, Vec3(pos.x, pos.y, gEnv->p3DEngine->GetTerrainElevation(pos.x, pos.y) + 0.2f), m_save.angles);
                CryLogAlways("[CrysisCoop] COOP wipetest moved channel=%d x=%.3f y=%.3f", channel, pos.x, pos.y);
            }
    }
    else if (m_wipeTestStep == 1 && m_wipeTestTimer >= 14)
    {
        m_wipeTestStep = 2;
        for (int channel : m_joinedChannels)
            if (CActor* actor = GetActorByChannelId(channel))
            {
                const Vec3 pos = actor->GetEntity()->GetWorldPos();
                IEntity* shooter = gEnv->pEntitySystem->FindEntityByName("CoopEnemy1");
                // NPC kills exercise the death-camera path; an environmental
                // kill never enters third person and misses stale FP fists.
                CryLogAlways("[CrysisCoop] COOP wipetest kill channel=%d x=%.3f y=%.3f z=%.3f shooter=%u", channel, pos.x, pos.y, pos.z, shooter ? shooter->GetId() : 0);
                HitInfo hit(shooter ? shooter->GetId() : 0, actor->GetEntityId(), 0);
                hit.damage = 10000;
                hit.type = GetHitTypeId("normal");
                hit.pos = pos;
                CGameRules::ProcessServerHit(hit);
            }
    }
}

// -coop_revivetest: after the first save point the first player is downed by a real
// lethal hit beside the second, whose client holds the use key until they are up
// (CCoopRevive::UpdateClient); then downed again with nobody near, bleeds out and
// respawns; then the wipe test kills the team (downed first player: "no-team").
void CCoopRules::UpdateReviveTest(float frameTime)
{
    if (!m_save.count || m_reviveTestStep >= 7 || m_joinedChannels.size() < 2 ||
        !gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_revivetest")) return;
    m_reviveTestTimer += frameTime;
    const float t = m_reviveTestTimer;
    auto it = m_joinedChannels.begin();
    const int firstChannel = *it, secondChannel = *++it;
    CActor* first = GetActorByChannelId(firstChannel);
    CActor* second = GetActorByChannelId(secondChannel);
    if (!first || !second) return;
    auto place = [&](CActor* actor, int channel, float offset)
    {
        const Vec3 pos = m_save.pos + Vec3(60.0f + offset, 0, 0);
        MovePlayer(actor, Vec3(pos.x, pos.y, gEnv->p3DEngine->GetTerrainElevation(pos.x, pos.y) + 0.2f), m_save.angles);
        CryLogAlways("[CrysisCoop] COOP revivetest moved step=%d channel=%d x=%.3f y=%.3f", m_reviveTestStep, channel, pos.x, pos.y);
    };
    auto hit = [&](CActor* actor, int channel)
    {
        IEntity* shooter = gEnv->pEntitySystem->FindEntityByName("CoopEnemy1");
        CryLogAlways("[CrysisCoop] COOP revivetest hit step=%d channel=%d health=%d shooter=%u", m_reviveTestStep, channel,
            actor->GetHealth(), shooter ? shooter->GetId() : 0);
        HitInfo info(shooter ? shooter->GetId() : 0, actor->GetEntityId(), 0);
        info.damage = 10000;
        info.type = GetHitTypeId("normal");
        info.pos = actor->GetEntity()->GetWorldPos();
        CGameRules::ProcessServerHit(info);
    };
    const bool firstDowned = CCoopRevive::Downed(first->GetEntityId());
    switch (m_reviveTestStep)
    {
    case 0:
        if (t < 8) return;
        place(first, firstChannel, 0);
        place(second, secondChannel, 1.5f);
        m_reviveTestStep = 1;
        break;
    case 1:
        if (t < 12) return;
        hit(first, firstChannel);
        m_reviveTestStep = 2;
        m_reviveTestSince = t;
        break;
    case 2:
        // Revived by the second player's held key, or given up on.
        // Under the bleed time, so a failed revive does not run into the next step.
        if (firstDowned || t - m_reviveTestSince < 1) { if (t - m_reviveTestSince < 15) return; }
        CryLogAlways("[CrysisCoop] COOP revivetest revive result=%d health=%d", !firstDowned && first->GetHealth() > 0 ? 1 : 0, first->GetHealth());
        m_reviveTestStep = 3;
        m_reviveTestSince = t;
        break;
    case 3:
        if (t - m_reviveTestSince < 3) return;
        place(second, secondChannel, 12.0f);
        m_reviveTestStep = 4;
        m_reviveTestSince = t;
        break;
    case 4:
        if (t - m_reviveTestSince < 2) return;
        hit(first, firstChannel);
        m_reviveTestStep = 5;
        m_reviveTestSince = t;
        break;
    case 5:
        // Nobody near: the bleed-out kills them, then their fire button respawns them at the save.
        if (first->GetHealth() > 0) { if (t - m_reviveTestSince < 40) return; }
        else if (t - m_reviveTestSince < 4) return;
        if (first->GetHealth() <= 0)
        {
            CallScript(m_serverScript, "RequestRevive", ScriptHandle(first->GetEntityId()));
            if (first->GetHealth() <= 0) return;
        }
        CryLogAlways("[CrysisCoop] COOP revivetest bleedout respawned health=%d elapsed=%.3f", first->GetHealth(), t - m_reviveTestSince);
        m_reviveTestStep = 6;
        m_reviveTestSince = t;
        break;
    case 6:
        if (t - m_reviveTestSince < 4) return;
        m_reviveTestStep = 7;
        m_wipeTestStep = 0;
        m_wipeTestTimer = 0;
        CryLogAlways("[CrysisCoop] COOP revivetest wipe");
        break;
    }
}

void CCoopRules::UpdateSuitReplay()
{
    const float now = gEnv->pTimer->GetCurrTime();
    for (auto it = m_suitReplay.begin(); it != m_suitReplay.end();)
    {
        if (now < it->second) { ++it; continue; }
        if (m_pGameFramework->GetNetChannel(it->first))
        {
            for (const auto& entry : m_suitState)
            {
                FlowEventParams params;
                params.kind = eFlow_SuitMode;
                params.text = entry.second.first;
                params.arg = entry.second.second;
                GetGameObject()->InvokeRMI(ClFlowEvent(), params, eRMI_ToClientChannel, it->first);
            }
            CryLogAlways("[CrysisCoop] FLOW suit state replay channel=%d entries=%d", it->first, int(m_suitState.size()));
        }
        it = m_suitReplay.erase(it);
    }
}

void CCoopRules::UpdateAliveInventory()
{
    // Every few seconds, each living player's inventory, for one who is dead when the level ends.
    const float now = gEnv->pTimer->GetCurrTime();
    if (now < m_aliveInventoryNext) return;
    m_aliveInventoryNext = now + 3;
    for (int channel : m_joinedChannels)
    {
        CActor* actor = GetActorByChannelId(channel);
        if (!actor || !actor->GetInventory() || actor->GetHealth() <= 0 || actor->GetSpectatorMode() ||
            CCoopRevive::Downed(actor->GetEntityId())) continue;
        const SavedPlayer before = m_aliveInventory[channel];
        SavedPlayer& saved = m_aliveInventory[channel] = SaveInventory(actor);
        saved.name = actor->GetEntity()->GetName();
        if (IVehicle* vehicle = actor->GetLinkedVehicle())
            if (IVehicleSeat* seat = vehicle->GetSeatForPassenger(actor->GetEntityId()))
            {
                saved.vehicle = vehicle->GetEntityId();
                saved.seat = seat->GetSeatId();
                continue;
            }
        // Whoever leaves the game is taken out of the vehicle a moment before they are gone. A look just then forgot the seat they
        // come back for (test197: the driver of a tank came back 487 m from it). So the seat is kept for one more look.
        if (before.vehicle && !before.seatLeft)
        {
            saved.vehicle = before.vehicle;
            saved.seat = before.seat;
            saved.seatLeft = true;
        }
    }
}

void CCoopRules::UpdateZeroGRegroup()
{
    // Core: the ship's zero gravity, once switched on by the first player at its trigger,
    // floats the whole level. A teammate left outside would drift there for good: bring
    // the team to whoever went in, once.
    if (!CoopMode::Core() || m_zeroGRegrouped) return;
    std::vector<CActor*> players;
    CActor* inside = nullptr;
    IEntity* trigger = gEnv->pEntitySystem->FindEntityByName("AB2_Zero_G_Trigger");
    float nearest = 1e12f;
    IActorIteratorPtr actors = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
    while (IActor* next = actors->Next())
    {
        CActor* actor = static_cast<CActor*>(next);
        if (!actor->IsPlayer() || actor->GetHealth() <= 0 || actor->GetSpectatorMode()) continue;
        players.push_back(actor);
        const SActorStats* stats = actor->GetActorStats();
        if (!stats || !stats->inZeroG) continue;
        const float distance = trigger ? trigger->GetWorldPos().GetSquaredDistance(actor->GetEntity()->GetWorldPos()) : 0;
        if (!inside || distance < nearest) { inside = actor; nearest = distance; }
    }
    if (!inside) return;
    m_zeroGRegrouped = true;
    const Vec3 target = inside->GetEntity()->GetWorldPos();
    const Ang3 angles(inside->GetEntity()->GetWorldRotation());
    const Vec3 side = inside->GetEntity()->GetWorldRotation().GetColumn0();
    int step = 0;
    for (CActor* actor : players)
    {
        if (actor == inside || actor->GetLinkedVehicle() ||
            actor->GetEntity()->GetWorldPos().GetSquaredDistance(target) < 40.0f * 40.0f) continue;
        ++step;
        const Vec3 position = target + side * (1.5f * float((step + 1) / 2) * (step % 2 ? 1.0f : -1.0f));
        MovePlayer(actor, position, angles);
        CryLogAlways("[CrysisCoop] COOP zerog regroup %s -> %s", actor->GetEntity()->GetName(), inside->GetEntity()->GetName());
    }
}

// Triggers count who stands in them: a player whose game crashed there has left.
void CCoopRules::UpdateGonePlayers()
{
    bool gone = false;
    for (auto it = m_seenPlayers.begin(); it != m_seenPlayers.end();)
        if (gEnv->pEntitySystem->GetEntity(*it)) ++it;
        else
        {
            it = m_seenPlayers.erase(it);
            gone = true;
        }
    for (int channel : m_joinedChannels)
        if (CActor* actor = GetActorByChannelId(channel)) m_seenPlayers.insert(actor->GetEntityId());
    if (!gone) return;
    IEntityClass* triggerClass = gEnv->pEntitySystem->GetClassRegistry()->FindClass("AreaTrigger");
    IEntityItPtr entities = gEnv->pEntitySystem->GetEntityIterator();
    while (IEntity* entity = entities->Next())
        if (entity->GetClass() == triggerClass && entity->GetScriptTable())
            Script::CallMethod(entity->GetScriptTable(), "CoopForgetGone");
}

// Fire respawns a dead player after a few seconds. One who does not press it (did not see the
// prompt, put the pad down, plays alone) comes back by themselves instead of staying dead.
void CCoopRules::UpdateAutoRespawn()
{
    if (SplitScreen::AutoStartPlayers() <= 0 || !Campaign()) return;
    const float now = gEnv->pTimer->GetCurrTime();
    for (int channel : m_joinedChannels)
    {
        CActor* actor = GetActorByChannelId(channel);
        if (!actor || actor->GetHealth() > 0 || !g_pGame->GetIGameFramework()->GetNetChannel(channel))
        {
            m_deadSince.erase(channel);
            m_deadTries.erase(channel);
            continue;
        }
        const auto dead = m_deadSince.emplace(channel, now).first;
        // The first try after 15 s, then every second; a scene is watched to its end first.
        if (now - dead->second < 15.0f || m_sceneHoldCount > 0) continue;
        dead->second = now - 14.0f;
        // Refused a few times: what the team wipe does for its own dead. Someone who died in a
        // seat is still linked to the vehicle; health set to zero by a script skipped the death rules.
        const int tries = ++m_deadTries[channel];
        if (tries == 4 && actor->GetLinkedVehicle())
        {
            IVehicle* vehicle = actor->GetLinkedVehicle();
            CryLogAlways("[CrysisCoop] COOP auto respawn: channel=%d freed from vehicle %s", channel, vehicle->GetEntity()->GetName());
            if (IVehicleSeat* seat = vehicle->GetSeatForPassenger(actor->GetEntityId())) seat->Exit(false, true);
            if (actor->GetLinkedVehicle()) actor->LinkToVehicle(0);
        }
        if (tries == 8)
        {
            IScriptTable* rulesScript = GetEntity()->GetScriptTable();
            IScriptTable* playerScript = actor->GetEntity()->GetScriptTable();
            if (rulesScript && playerScript)
            {
                CryLogAlways("[CrysisCoop] COOP auto respawn: channel=%d runs the death rules once", channel);
                Script::CallMethod(rulesScript, "KillPlayer", playerScript);
            }
        }
        CallScript(m_serverScript, "RequestRevive", ScriptHandle(actor->GetEntityId()));
        CryLogAlways("[CrysisCoop] COOP auto respawn channel=%d health=%d", channel, actor->GetHealth());
    }
}

void CCoopRules::UpdateRespawn(float frameTime)
{
    UpdateReviveTest(frameTime);
    UpdateWipeTest(frameTime);
    if (m_checkpoint < 0 && gEnv->pEntitySystem->FindEntityByName("CoopSpawn1") &&
        gEnv->pEntitySystem->FindEntityByName("CoopSpawn2"))
    {
        m_checkpoint = 0;
        CryLogAlways("[CrysisCoop] COOP checkpoint server=1 id=0 killed=%d", m_progress);
        if (auto* storage = g_pGame->GetServerSynchedStorage()) storage->SetGlobalValue(CheckpointKey, 0);
    }
    if (m_checkpoint == 0 && m_progress == 3 && (!m_island || m_islandStage == 3) &&
        gEnv->pEntitySystem->FindEntityByName("CoopCheckpoint1") &&
        gEnv->pEntitySystem->FindEntityByName("CoopCheckpoint2"))
    {
        m_checkpoint = 1;
        CryLogAlways("[CrysisCoop] COOP checkpoint server=1 id=1 killed=3");
        if (auto* storage = g_pGame->GetServerSynchedStorage()) storage->SetGlobalValue(CheckpointKey, 1);
    }
    if (m_wipeTimer < 0)
    {
        int players = 0, dead = 0;
        for (int channel : m_joinedChannels)
            if (CActor* actor = GetActorByChannelId(channel))
            {
                ++players;
                if (actor->GetHealth() <= 0) ++dead;
            }
        UpdateAutoRespawn();
        // A single player respawns by pressing fire, except after a failed mission (FailTeam):
        // that has to go back to the checkpoint and repair what the failure scene left behind.
        if (!players || dead != players || (players < 2 && !m_failRepairHud)) return;
        m_retryChannels = m_joinedChannels;
        m_wipeTimer = 0;
        m_rollbackStarted = false;
        CryLogAlways("[CrysisCoop] COOP wipe begin checkpoint=%d killed=%d players=%d", m_checkpoint, m_progress, players);
        CryLogAlways("[CrysisCoop] COOP wipe saves=%d last=%s at %.1f,%.1f,%.1f", m_save.count, m_save.name.c_str(), m_save.pos.x, m_save.pos.y, m_save.pos.z);
    }
    m_wipeTimer += frameTime;
    const int retry = m_wipeTimer < 5 ? 5 - int(m_wipeTimer) : 1;
    if (retry != m_retry)
    {
        m_retry = retry;
        if (auto* storage = g_pGame->GetServerSynchedStorage()) storage->SetGlobalValue(RetryKey, m_retry);
    }
    if (m_wipeTimer < 5) return;
    if (!m_rollbackStarted)
    {
        m_rollbackStarted = true;
        if (!Campaign())
        {
            const int savedProgress = m_checkpoint == 1 ? 3 : 0;
            CryLogAlways("[CrysisCoop] COOP rollback checkpoint=%d from=%d killed=%d elapsed=%.3f",
                m_checkpoint, m_progress, savedProgress, m_wipeTimer);
        }
        // A campaign never restarts its level: that would replay it from the opening.
        // The team respawns at the last save point; the world stays as it is.
        if (m_checkpoint == 0 && !Campaign())
        {
            // The opening checkpoint is the complete initial CoopAI arena.
            // Use the normal round reset (including Lua NPC reset and dynamic
            // item cleanup); do not revive a corpse by only changing health.
            m_restorePending = true;
            m_progress = 0;
            if (m_island)
            {
                m_islandStage = -1;
                m_rallyPlayers = 0;
            }
            for (int i = 0; i < 3; ++i) { m_enemies[i] = 0; m_dead[i] = false; }
            m_pendingEquipment.clear();
            if (auto* storage = g_pGame->GetServerSynchedStorage()) storage->SetGlobalValue(MissionProgressKey, 0);
            CryLogAlways("[CrysisCoop] COOP mission server=1 killed=0 total=3 complete=0");
            Restart();
            // Reset may recreate actors. Resolve channels/entities next frame;
            // never use an actor pointer or iterator across the engine reset.
            return;
        }
    }
    if (m_restorePending) return;
    for (auto it = m_retryChannels.begin(); it != m_retryChannels.end(); )
    {
        CActor* actor = GetActorByChannelId(*it);
        if (actor && actor->GetHealth() <= 0)
        {
            const int before = actor->GetHealth();
            // Health set to zero without the death rules (a script, not a hit) leaves the revive refused:
            // run the normal death once so the respawn path accepts it.
            static std::set<EntityId> s_deathRun;
            if (m_wipeTimer < 3) s_deathRun.clear();
            if (m_wipeTimer > 14 && s_deathRun.insert(actor->GetEntityId()).second)
            {
                IScriptTable* rulesScript = GetEntity()->GetScriptTable();
                IScriptTable* playerScript = actor->GetEntity()->GetScriptTable();
                if (rulesScript && playerScript)
                {
                    CryLogAlways("[CrysisCoop] COOP wipe: still dead after %.0f s, running the death rules once", m_wipeTimer);
                    Script::CallMethod(rulesScript, "KillPlayer", playerScript);
                }
            }
            // A pilot who died in the seat cannot be revived while still linked to the aircraft.
            if (m_wipeTimer > 8 && actor->GetLinkedVehicle())
            {
                IVehicle* vehicle = actor->GetLinkedVehicle();
                CryLogAlways("[CrysisCoop] COOP wipe: dead player channel=%u freed from vehicle %s", actor->GetChannelId(), vehicle->GetEntity()->GetName());
                if (IVehicleSeat* seat = vehicle->GetSeatForPassenger(actor->GetEntityId())) seat->Exit(false, true);
                if (actor->GetLinkedVehicle()) actor->LinkToVehicle(0);
            }
            CallScript(m_serverScript, "RequestRevive", ScriptHandle(actor->GetEntityId()));
            if (actor->GetHealth() > 0)
                CryLogAlways("[CrysisCoop] COOP auto revive channel=%u checkpoint=%d killed=%d elapsed=%.3f before=%d after=%d",
                    actor->GetChannelId(), m_checkpoint, m_progress, m_wipeTimer, before, actor->GetHealth());
        }
        if ((!actor && !g_pGame->GetIGameFramework()->GetNetChannel(*it)) ||
            (actor && actor->GetHealth() > 0 && !actor->GetSpectatorMode())) it = m_retryChannels.erase(it);
        else ++it;
    }
    if (m_retryChannels.empty())
    {
        CryLogAlways("[CrysisCoop] COOP wipe complete checkpoint=%d killed=%d elapsed=%.3f", m_checkpoint, m_progress, m_wipeTimer);
        if (SplitScreen::CurrentTeam().online) SendFlowEvent(eFlow_Chat, "0");   // a line that is being typed closes
        if (m_failRepairHud)
        {
            m_failRepairHud = false;
            SendFlowEvent(eFlow_Hud, "Repair");
            // The fail's scene may have locked the team in place (Exodus' jeeps-lost dialog)
            // and its unlock never runs: single player reloaded instead.
            if (!m_staging.empty())
            {
                SendStaging(string("0,0,0,0,0,0,-1"), 0, false);
                CryLogAlways("[CrysisCoop] STAGE released after team fail");
            }
        }
        m_wipeTimer = -1;
        m_retry = 0;
        if (auto* storage = g_pGame->GetServerSynchedStorage()) storage->SetGlobalValue(RetryKey, 0);
    }
}

void CCoopRules::UpdateIsland()
{
    if (!m_island || !gEnv->bServer || m_restorePending) return;
    IEntity* entry = gEnv->pEntitySystem->FindEntityByName("CoopIslandEntry");
    IEntity* target = gEnv->pEntitySystem->FindEntityByName("CoopIslandEntryTarget");
    IEntity* rally = gEnv->pEntitySystem->FindEntityByName("CoopIslandRally");
    auto* area = entry ? static_cast<IEntityAreaProxy*>(entry->GetProxy(ENTITY_PROXY_AREA)) : nullptr;
    if (!area || !target || !rally) return;
    const int previous = m_islandStage;
    const int previousRally = m_rallyPlayers;
    if (m_islandStage < 0) m_islandStage = 0;
    int live = 0, atRally = 0;
    for (int channel : m_joinedChannels)
        if (CActor* actor = GetActorByChannelId(channel))
            if (actor->GetHealth() > 0 && !actor->GetSpectatorMode())
            {
                ++live;
                const Vec3 pos = actor->GetEntity()->GetWorldPos();
                if (m_islandStage == 0 && area->IsPointWithin(pos, true) &&
                    fabs_tpl(pos.z - target->GetWorldPos().z) < 3)
                {
                    m_islandStage = 1;
                    CryLogAlways("[CrysisCoop] ISLAND entry channel=%d x=%.3f y=%.3f z=%.3f", channel, pos.x, pos.y, pos.z);
                }
                if ((pos - rally->GetWorldPos()).GetLengthSquared() <= 64) ++atRally;
            }
    if (m_islandStage == 1 && m_progress == 3) m_islandStage = 2;
    m_rallyPlayers = atRally;
    if (m_islandStage == 2 && live >= 2 && atRally == live) m_islandStage = 3;
    if (auto* storage = g_pGame->GetServerSynchedStorage())
    {
        if (previous != m_islandStage) storage->SetGlobalValue(IslandStageKey, m_islandStage);
        if (previousRally != m_rallyPlayers || previous < 0) storage->SetGlobalValue(RallyPlayersKey, m_rallyPlayers);
    }
    if (previous != m_islandStage || previousRally != m_rallyPlayers)
        CryLogAlways("[CrysisCoop] ISLAND mission server=1 stage=%d killed=%d rally=%d live=%d",
            m_islandStage, m_progress, m_rallyPlayers, live);
}

void CCoopRules::ProcessServerHit(HitInfo& hit)
{
    // The opening waits for both clients before enabling the beach encounter.
    if (m_coop && static_cast<CCoopGame*>(g_pGame)->Intro().BlocksGameplay()) return;
    if (m_coop)
    {
        const float ratio = CoopCombat::DamageScale(hit.shooterId, hit.targetId);
        if (ratio == 0)
        {
            CryLogAlways("[CrysisCoop] COOP friendly hit blocked shooter=%u target=%u damage=%.2f",
                hit.shooterId, hit.targetId, hit.damage);
            return;
        }
        if (hit.type != GetHitTypeId("repair")) hit.damage *= ratio;
        SplitTest::CarHit(hit, GetHitType(hit.type));
        const char* kind = GetHitType(hit.type);
        if (hit.damage > 0 && SplitScreen::AutoStartPlayers() > 0 && kind && !strcmp(kind, "punish"))
            if (IActor* target = g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(hit.targetId))
                if (target->IsPlayer() && !EdgeHurts(hit.targetId)) return;
        if (hit.targetId && hit.damage > 0) CoopCombat::OnServerHit(hit.shooterId, hit.targetId, hit.pos);
        if (ratio < 1 && SplitScreen::AutoStartPlayers() > 1)
            if (IActor* target = g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(hit.targetId))
                if (!target->IsPlayer())
                {
                    const int before = target->GetHealth();
                    CGameRules::ProcessServerHit(hit);
                    CryLogAlways("[SplitScreen] enemy hit target=%s raw=%.1f scaled=%.1f health=%d->%d",
                        target->GetEntity()->GetName(), hit.damage / ratio, hit.damage, before, target->GetHealth());
                    return;
                }
    }
    CGameRules::ProcessServerHit(hit);
}

void CCoopRules::ClientHit(const HitInfo& hit)
{
    if (m_coop && CoopCombat::DamageScale(hit.shooterId, hit.targetId) == 0) return;
    CGameRules::ClientHit(hit);
}

void CCoopRules::RefreshCollisionScript()
{
    if (!m_script) return;
    if (m_onCollisionFunc)
    {
        gEnv->pScriptSystem->ReleaseFunc(m_onCollisionFunc);
        m_onCollisionFunc = nullptr;
    }
    m_script->GetValue("OnCollision", m_onCollisionFunc);
}

void CCoopRules::ServerSimpleHit(const SimpleHitInfo& hit)
{
    // Tranquilizers and freeze hits have no ordinary damage event.
    if (m_coop && CoopCombat::DamageScale(hit.shooterId, hit.targetId) == 0) return;
    // Binoculars tag: permanent as in the campaign (multiplayer keeps it 15 s), for the team.
    if (m_coop && hit.type == 0) { m_radar.Tag(*this, hit.targetId); return; }
    // A downed player takes no more hits (CCoopRevive); frozen, the next one would shatter them.
    const int freezeHit = 0xe;
    if (m_coop && hit.type == freezeHit && CCoopRevive::Downed(hit.targetId)) return;
    CGameRules::ServerSimpleHit(hit);
    // Player:OnFrost (CoopCombat's frost script) added the frost; the frozen amount
    // travels with the health aspect, which the frost alone does not mark.
    if (m_coop && hit.type == freezeHit)
        if (IActor* actor = g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(hit.targetId))
            if (actor->IsPlayer())
            {
                actor->GetGameObject()->ChangedNetworkState(CPlayer::ASPECT_HEALTH);
                // A beam hits every frame: once a second per player, and on each freeze.
                static std::map<EntityId, std::pair<float, bool>> logged;
                CActor* player = static_cast<CActor*>(actor);
                auto& last = logged[hit.targetId];
                const float now = gEnv->pTimer->GetCurrTime();
                const bool frozen = player->IsFrozen();
                if (!CoopMode::QuietLog() && (now - last.first >= 1 || frozen != last.second))
                {
                    last = std::make_pair(now, frozen);
                    IEntity* shooter = gEnv->pEntitySystem->GetEntity(hit.shooterId);
                    CryLogAlways("[CrysisCoop] FROST hit player=%s shooter=%s value=%.3f amount=%.2f health=%d frozen=%d",
                        player->GetEntity()->GetName(), shooter ? shooter->GetName() : "?", hit.value,
                        player->GetFrozenAmount(), player->GetHealth(), frozen ? 1 : 0);
                }
            }
}

bool CCoopRules::OnCollision(const SGameCollision& event)
{
    if (m_coop) SplitTest::CarKnock(event);
    if (m_coop && (CoopCombat::IsFriendlyNpc(event.pSrcEntity) || CoopCombat::IsFriendlyNpc(event.pTrgEntity)))
        return false;
    if (m_coop && event.pSrcEntity && event.pTrgEntity &&
        (CoopCombat::DamageScale(event.pSrcEntity->GetId(), event.pTrgEntity->GetId()) == 0 ||
         CoopCombat::DamageScale(event.pTrgEntity->GetId(), event.pSrcEntity->GetId()) == 0)) return false;
    // A nearly standing car hurts nobody. When a player is put right beside one (respawn, getting out), the physics
    // push the two bodies apart, and that counted as a lethal hit (test171: Player4, car at 0.1 m/s).
    if (m_coop && event.pCollision && event.pSrcEntity && event.pTrgEntity)
    {
        CActor* source = GetActorByEntityId(event.pSrcEntity->GetId());
        CActor* target = GetActorByEntityId(event.pTrgEntity->GetId());
        CActor* player = source ? source : target;
        IVehicle* vehicle = !source != !target && player->IsPlayer() ?
            g_pGame->GetIGameFramework()->GetIVehicleSystem()->GetVehicle((source ? event.pTrgEntity : event.pSrcEntity)->GetId()) : nullptr;
        // Just out of it and still in it or under it: UpdateGotOut puts them beside it, and until then it does not crush them.
        const auto out = vehicle ? m_justOut.find(player->GetEntityId()) : m_justOut.end();
        if (out != m_justOut.end() && out->second.vehicle == vehicle->GetEntityId() && vehicle->GetStatus().speed < 6) return false;
        // A boat that nobody steers: when its driver gets out, the physics push boat and body apart and toss the boat over whoever swims beside
        // it (test199: 725 damage, down at once). Nobody ran them over.
        if (vehicle && !vehicle->GetDriver() && Afloat(*vehicle)) return false;
        pe_status_dynamics car, body;
        // vloc = at the moment of contact: a car that has just been stopped by the hit still counts.
        const Vec3* contact = event.pCollision->vloc;
        if (vehicle && contact[0].GetLengthSquared() < 6.0f * 6.0f && contact[1].GetLengthSquared() < 6.0f * 6.0f && vehicle->GetEntity()->GetPhysics() && vehicle->GetEntity()->GetPhysics()->GetStatus(&car) && car.v.GetLengthSquared() < 1.5f * 1.5f &&
            car.w.GetLengthSquared() < 1 && player->GetEntity()->GetPhysics() && player->GetEntity()->GetPhysics()->GetStatus(&body) && body.v.GetLengthSquared() < 6.0f * 6.0f)
            return false;
    }
    return CGameRules::OnCollision(event);
}

// On a client with threaded physics (sys_physics_CPU > 0), CGameRules::Update
// drains explosions queued on frame N before frame N's physics step syncs back
// to entities. A dedicated server (or sys_physics_CPU <= 0) steps physics
// synchronously at the start of frame N+1 before CGameRules::Update, shifting
// newly unhidden vehicles' suspension before same-tick explosions land. Drain
// the queue in PostUpdate instead so explosions see frame N's pre-step state.
void CCoopRules::ProcessQueuedExplosions()
{
    if (m_coop && SyncServerPhysics()) return;
    CGameRules::ProcessQueuedExplosions();
}

// Multiplayer removes a destroyed vehicle's wreck a few seconds later. Ascension
// resets and reuses each pilot's aircraft instead, for the level's lifetime.
void CCoopRules::ScheduleEntityRemoval(EntityId entityId, float timer, bool visibility)
{
    if (m_coop && CoopMode::Ascension() && CCoopVTOL::IsAircraft(entityId)) return;
    CGameRules::ScheduleEntityRemoval(entityId, timer, visibility);
}

void CCoopRules::KillPlayer(CActor* actor, bool dropItem, bool ragdoll, EntityId shooterId, EntityId weaponId,
    float damage, int material, int hitType, const Vec3& impulse)
{
    if (m_coop && gEnv->bServer && actor && actor->IsPlayer()) m_revive.OnKilled(actor->GetEntityId());
    if (m_coop && gEnv->bServer && actor && actor->IsPlayer())
    {
        IEntity* shooter = gEnv->pEntitySystem->GetEntity(shooterId);
        IEntity* weapon = gEnv->pEntitySystem->GetEntity(weaponId);
        const Vec3 pos = actor->GetEntity()->GetWorldPos();
        CryLogAlways("[CrysisCoop] PLAYER death %s shooter=%s(%s) weapon=%s hitType=%d damage=%.1f pos=%.1f,%.1f,%.1f checkpoint=%d",
            actor->GetEntity()->GetName(), shooter ? shooter->GetName() : "none", shooter ? shooter->GetClass()->GetName() : "-",
            weapon ? weapon->GetClass()->GetName() : "none", hitType, damage, pos.x, pos.y, pos.z, m_checkpoint);
        // Killed by their own vehicle: did it crash, burn out or was it shot down?
        IVehicle* ride = actor->GetLinkedVehicle();
        if (!ride && weaponId) ride = g_pGame->GetIGameFramework()->GetIVehicleSystem()->GetVehicle(weaponId);
        if (ride)
        {
            const Vec3 at = ride->GetEntity()->GetWorldPos();
            CryLogAlways("[CrysisCoop] PLAYER death in vehicle=%s destroyed=%d damage=%.2f speed=%.1f overterrain=%.1f underwater=%.1f inside=%d", ride->GetEntity()->GetName(), ride->IsDestroyed() ? 1 : 0,
                ride->GetDamageRatio(), ride->GetStatus().speed, at.z - gEnv->p3DEngine->GetTerrainElevation(at.x, at.y), gEnv->p3DEngine->GetWaterLevel(&at) - at.z, actor->GetLinkedVehicle() ? 1 : 0);
        }
    }
    if (m_coop && actor && !actor->IsPlayer())
    {
        CItem* item = static_cast<CItem*>(actor->GetCurrentItem());
        CryLogAlways("[CrysisCoop] NPC death name=%s item=%s drop=%d canDrop=%d mounted=%d vehicle=%d",
            actor->GetEntity()->GetName(), item ? item->GetEntity()->GetClass()->GetName() : "none", dropItem ? 1 : 0,
            item && item->CanDrop() ? 1 : 0, item && item->IsMounted() ? 1 : 0, actor->GetLinkedVehicle() ? 1 : 0);
    }
    CGameRules::KillPlayer(actor, dropItem, ragdoll, shooterId, weaponId, damage, material, hitType, impulse);
}

// InstantAction removes every dropped item after 45 seconds; the campaign
// leaves a dead soldier's weapon, and anything a player puts down, where it
// fell. Only a dead player's weapon keeps the timer: the checkpoint gives the
// player their equipment back, and the old copy would pile up with each death.
void CCoopRules::OnItemDropped(EntityId itemId, EntityId actorId)
{
    if (m_coop)
    {
        IActor* actor = actorId ? g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(actorId) : nullptr;
        // The headless server never updates an NPC's character, so the weapon in
        // his hand stays where he was spawned. CItem::Drop leaves an AI's weapon
        // where it is, which would drop it there; drop it from his hand instead.
        IEntity* item = gEnv->bServer && actor && !actor->IsPlayer() ? gEnv->pEntitySystem->GetEntity(itemId) : nullptr;
        if (item)
        {
            IEntity* owner = actor->GetEntity();
            Vec3 hand = owner->GetWorldPos() + owner->GetWorldRotation() * Vec3(0.25f, 0.3f, 1.1f);
            ICharacterInstance* character = owner->GetCharacter(0);
            IAttachment* attachment = character ? character->GetIAttachmentManager()->GetInterfaceByName("right_item_attachment") : nullptr;
            if (attachment)
            {
                // Model space stays correct while the world transform is stale.
                const Vec3 local = attachment->GetAttModelRelative().t;
                if (local.GetLengthSquared() > 0.01f && local.GetLengthSquared() < 4.0f && local.z > 0.3f)
                    hand = owner->GetSlotWorldTM(0) * local;
            }
            Matrix34 tm(owner->GetWorldRotation());
            tm.SetTranslation(hand);
            item->SetWorldTM(tm);
            if (IPhysicalEntity* physics = item->GetPhysics())
            {
                pe_action_awake awake;
                physics->Action(&awake);
            }
            if (!CoopMode::QuietLog())
                CryLogAlways("[CrysisCoop] NPC item dropped name=%s item=%s x=%.3f y=%.3f z=%.3f distance=%.2f",
                    owner->GetName(), item->GetClass()->GetName(), hand.x, hand.y, hand.z, hand.GetDistance(owner->GetWorldPos()));
        }
        if (!actor || !actor->IsPlayer() || actor->GetHealth() > 0) return;
    }
    CGameRules::OnItemDropped(itemId, actorId);
}

void CCoopRules::OnRevive(CActor* actor, const Vec3& pos, const Quat& rot, int teamId)
{
    CGameRules::OnRevive(actor, pos, rot, teamId);
    if (actor) m_sceneAnchors.erase(actor->GetEntityId());
    if (m_coop && actor && actor->IsPlayer() && actor->GetInventory())
        for (const auto& ammo : PlayerAmmo)
            if (IEntityClass* type = gEnv->pEntitySystem->GetClassRegistry()->FindClass(ammo.name))
                actor->GetInventory()->SetAmmoCapacity(type, ammo.capacity);
    // Publish the current mission again after local spawn/revive.
    if (m_coop && actor && actor->IsClient()) { m_drawnProgress = -1; m_drawnCheckpoint = -1; m_drawnRetry = -1; }
}

// InstantAction waits in PreGame and, half a minute after the first player
// joins, restarts the game: every entity resets, a running intro and scene
// with them. Co-op goes in game at once, before anyone has spawned to be revived.
void CCoopRules::SkipPreGame()
{
    IEntityScriptProxy* script = static_cast<IEntityScriptProxy*>(GetEntity()->GetProxy(ENTITY_PROXY_SCRIPT));
    const char* state = script ? script->GetState() : nullptr;
    if (!state || stricmp(state, "PreGame") != 0) return;
    const int players = GetPlayerCount();
    script->GotoState("InGame");
    CryLogAlways("[CrysisCoop] COOP pregame skipped players=%d", players);
}

// InstantAction keeps a newly entered client as a spectator until it joins.
// Co-op has no spectators: a client whose join never came (one that loaded
// long after the team, for one) would watch from the map origin for good.
void CCoopRules::UpdateJoins()
{
    if (!m_coop || m_enteredChannels.empty() || m_lobby.Waiting() || StartHolding() ||
        static_cast<CCoopGame*>(g_pGame)->Intro().BlocksGameplay()) return;
    const float now = gEnv->pTimer->GetCurrTime();
    for (auto it = m_enteredChannels.begin(); it != m_enteredChannels.end(); )
    {
        CActor* actor = GetActorByChannelId(it->first);
        if (!actor || !g_pGame->GetIGameFramework()->GetNetChannel(it->first) || m_joinedChannels.count(it->first))
        {
            it = m_enteredChannels.erase(it);
            continue;
        }
        if (now - it->second >= 10.0f)
        {
            it->second = now;
            CryLogAlways("[CrysisCoop] COOP join forced channel=%d spectator=%d health=%d", it->first,
                int(actor->GetSpectatorMode()), actor->GetHealth());
            // The path of the HUD's join (join_game): spectator mode 0 revives.
            ChangeSpectatorMode(actor, CActor::eASM_None, 0, true);
        }
        ++it;
    }
}

void CCoopRules::UpdateCorpses()
{
    // Keep the actor's identity for mission graphs; retire only the body and
    // its physics, using the native network profile on every peer. Pickups
    // dropped by the death path remain available.
    const float now = gEnv->pTimer->GetFrameStartTime().GetSeconds();
    if (now < m_nextCorpseCheck) return;
    m_nextCorpseCheck = now + 0.5f;
    std::set<EntityId> dead;
    IActorIteratorPtr actors = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
    while (IActor* actor = actors->Next())
    {
        if (actor->IsPlayer() || actor->GetHealth() > 0) continue;
        auto* body = static_cast<CActor*>(actor);
        const EntityId id = actor->GetEntityId();
        // A hidden, not-yet-activated actor can start at zero health. Only a
        // genuine death ragdoll starts the timer (not a living knockdown).
        if (!m_corpses.count(id) && body->GetGameObject()->GetAspectProfile(eEA_Physics) != eAP_Ragdoll) continue;
        dead.insert(id);
        auto inserted = m_corpses.emplace(id, Corpse{now});
        Corpse& corpse = inserted.first->second;
        if (corpse.cleaned || now - corpse.diedAt < 60.0f || body->GetActorStats()->isGrabbed) continue;
        if (!body->GetGameObject()->SetAspectProfile(eEA_Physics, eAP_NotPhysicalized)) continue;
        actor->GetEntity()->Hide(true);
        // Spawned reinforcements have no level GUID, so the visibility
        // snapshot cannot address them. Their native network ID can.
        GetGameObject()->InvokeRMI(ClRetireCorpse(), EntityParams(id), eRMI_ToAllClients);
        corpse.cleaned = true;
        CryLogAlways("[CrysisCoop] CORPSE cleaned name=%s age=%.2f physics=%d", actor->GetEntity()->GetName(),
            now - corpse.diedAt, actor->GetEntity()->GetPhysics() ? 1 : 0);
    }
    for (auto it = m_corpses.begin(); it != m_corpses.end(); )
        if (!dead.count(it->first)) it = m_corpses.erase(it); else ++it;
}

void CCoopRules::ApplyRetiredCorpses()
{
    for (auto it = m_pendingCorpses.begin(); it != m_pendingCorpses.end(); )
    {
        CActor* actor = GetActorByEntityId(*it);
        // A late join's RMI can precede health/profile aspects. Never hide a
        // live physical actor; wait until the server's retirement has arrived.
        if (!actor || actor->GetHealth() > 0 || actor->GetEntity()->GetPhysics() ||
            actor->GetGameObject()->GetAspectProfile(eEA_Physics) != eAP_NotPhysicalized)
        { ++it; continue; }
        if (!actor->IsPlayer()) actor->GetEntity()->Hide(true);
        it = m_pendingCorpses.erase(it);
    }
}

void CCoopRules::PostUpdate(float frameTime)
{
    CGameRules::PostUpdate(frameTime);
    const SplitCost::Scope cost(SplitCost::P_Rules);
    // Every peer: the HUD's Update never runs on a headless server.
    UpdateSeatFreeze();
    UpdateVehicleLockFilter();
    UpdateVehicleUse();
    SplitTurret::Update();
    {
        const SplitCost::Scope test(SplitCost::P_Test);
        SplitTest::UpdateSpeed();
        SplitTest::UpdateCars();
        SplitTest::UpdateGun();
        SplitTest::UpdateLook();
        SplitTest::UpdateKeys();
        SplitTest::UpdateSync(*this);
    }
    SplitTest::UpdateFrames();   // writes the costs down: in none of them
    // Reapply after native actor/item updates, even while the HUD is hidden.
    // This also restores presentation after a normal end, abort or skip.
    UpdateSceneTeam();
    // A listen server hears its AI itself; only a headless one passes it on.
    if (gEnv->bServer && gEnv->pSystem->IsDedicated()) m_readability.UpdateServer(*this);
    if (gEnv->bClient) m_readability.UpdateClient();
    CoopEntityUpdate::Install(GetEntity()->GetScriptTable());
    CCoopGrunt::InstallVehicleScript(GetEntity()->GetScriptTable());
    CoopEntityUpdate::Sweep(GetEntityId());
    CoopEntityUpdate::Update();
    m_aliens.Update(*this);
    m_warrior.Update(*this, frameTime);
    if (gEnv->bServer) CCoopSceneEvents::UpdateUndrawn();
    if (gEnv->bClient)
    {
        UpdateHudBreak();
        UpdateSceneScreen();
    }
    if (!m_coop) return;
    if (gEnv->bClient && !gEnv->bServer) ApplyRetiredCorpses();
    if (gEnv->bServer) UpdateClientTokens();
    else UpdateRotations(frameTime);
    if (CoopMode::Ascension()) m_vtols.Update(*this);
    UpdateCinematicViews();
    CoopCombat::InstallFrostScript();
    if (gEnv->bServer) m_combat.UpdateServer(frameTime, *this);
    else
    {
        CoopCombat::UpdateRemoteShots();
        CoopCombat::UpdateLockProbe();
    }
    CoopCombat::UpdateItemPickups();
    CoopCombat::UpdateAiSuitProbe(*this);
    CoopCombat::UpdateReactorProbe(*this);
    CoopCombat::UpdateExodusLtvProbe(*this);
    CoopCombat::UpdateTodProbe(*this);
    CoopCombat::UpdateTransitionProbe(*this);
    CoopCombat::UpdateSprayProbe(*this);
    CoopCombat::UpdateTankGunProbe(*this);
    CoopCombat::UpdateTacProbe(*this);
    if (gEnv->bServer) m_aiActivation.UpdateServer(frameTime);
    UpdateSkipVote();
    if (gEnv->bServer) SkipPreGame();
    if (gEnv->bServer) m_lobby.UpdateServer(*this);
    m_lobby.UpdateClient(*this);
    UpdateTimeOfDay(frameTime);
    UpdateUse();
    if (m_coop) UpdateVehicleSweep();
    if (m_coop && gEnv->bServer) UpdateHealthSync();
    // Both were in Update until test192, which never runs on a headless server.
    if (m_coop && gEnv->bServer) UpdateGonePlayers();
    // Onslaught: a tank with a player at the wheel never goes to sleep (a resting tank whose physics sleeps
    // did not wake for the driver's input, on the server and the driver's client).
    if (m_coop && CoopMode::Tank())
    {
        static float s_wakeAt = 0;
        const float t = SplitScreen::Seconds();
        if (t - s_wakeAt > 0.5f)
        {
            s_wakeAt = t;
            IVehicleIteratorPtr vehicles = g_pGame->GetIGameFramework()->GetIVehicleSystem()->CreateVehicleIterator();
            while (IVehicle* vehicle = vehicles->Next())
            {
                IVehicleSeat* seat = vehicle->GetSeatById(1);
                IActor* driver = seat ? g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(seat->GetPassenger()) : nullptr;
                IPhysicalEntity* body = vehicle->GetEntity()->GetPhysics();
                if (!driver || !driver->IsPlayer() || !body) continue;
                pe_status_awake awake;
                if (body->GetStatus(&awake)) continue;   // awake already
                pe_action_awake wake;
                wake.bAwake = 1;
                body->Action(&wake);
                static int s_logged = 0;
                if (s_logged++ < 20)
                    CryLogAlways("[CrysisCoop] TANK physics woken for the driver of %s", vehicle->GetEntity()->GetName());
            }
        }
    }
    // Split windows draw their own teammate tags: the engine's name labels stay off.
    if (gEnv->bClient && SplitScreen::Enabled())
    {
        static float s_labels = 0;
        const float t = SplitScreen::Seconds();
        if (t - s_labels > 1)
        {
            s_labels = t;
            for (const char* name : { "hud_mpNamesFarDistance", "hud_mpNamesNearDistance" })
                if (ICVar* tags = gEnv->pConsole->GetCVar(name)) if (tags->GetIVal() != 0) tags->Set(0);
        }
    }
    UpdateReinforcementFlares();
    auto* framework = g_pGame->GetIGameFramework();
    if (gEnv->bClient && !m_hud && g_pGame->GetHUD())
    {
        m_hud = g_pGame->GetHUD();
        m_hud->RegisterHUDObject(this);
        CoopAirstrikeHud(m_hud);
    }
    if (gEnv->bClient && Campaign()) SpawnSceneItems();
    if (gEnv->bClient) m_objectives.UpdateClient(m_hud);
    if (gEnv->bClient) m_radar.UpdateClient(m_hud);
    if (gEnv->bClient) m_revive.UpdateClient(frameTime, *this, m_hud);
    if (gEnv->bServer)
    {
        UpdateCorpses();
        if (Campaign()) SpawnPlacedItems();
        UpdateFlowHold();
        UpdateSceneHold();
        UpdateStartHold();
        UpdateJoins();
        if (SyncServerPhysics()) CGameRules::ProcessQueuedExplosions();
        {
            const SplitCost::Scope seen(SplitCost::P_Seen);
            m_visibility.UpdateServer(*this);
        }
        m_radar.UpdateServer(*this);
        if (gEnv->pTimer->GetCurrTime() >= m_nextTransform)
        {
            m_nextTransform = gEnv->pTimer->GetCurrTime() + 0.1f;
            // An AdvancedDoor swings by the server's physics alone (use, breach, push); its
            // body's moves do not reach the clients' copies, which follow it from here.
            // A door at rest sends nothing; a joining client gets each as it stands.
            if (!m_doorsTracked)
            {
                m_doorsTracked = true;
                if (IEntityClass* door = gEnv->pEntitySystem->GetClassRegistry()->FindClass("AdvancedDoor"))
                {
                    IEntityItPtr entities = gEnv->pEntitySystem->GetEntityIterator();
                    while (IEntity* entity = entities->Next())
                        if (entity->GetClass() == door) TrackTransform(entity->GetId());
                }
            }
            UpdateTracked();
            UpdateEscorts();
            UpdateSeatTransfers();
            UpdateSeatReturns();
            SendSeatChecks();
            SendParkChecks();
            UpdateGotOut();
            SendStandChecks();
            SendPlaceChecks();
            UpdateEdge();
            SendPlayers();
        }
        // Lua equips the multiplayer loadout after RevivePlayer returns. Replace
        // it here, once per revive, with what the source's opening graph gives.
        for (auto it = m_pendingEquipment.begin(); it != m_pendingEquipment.end(); )
        {
            const EntityId id = *it;
            CActor* actor = GetActorByEntityId(id);
            if (!actor)
            {
                it = m_pendingEquipment.erase(it);
                continue;
            }
            if (actor->GetHealth() <= 0)
            {
                ++it;
                continue;
            }
            if (m_equipmentDeferred && !m_teamEquipped)
            {
                // Replace the multiplayer loadout with the source's empty hands.
                if (IInventory* inventory = actor->GetInventory()) inventory->Destroy();
                CryLogAlways("[CrysisCoop] COOP equipment deferred channel=%u", actor->GetChannelId());
                it = m_pendingEquipment.erase(it);
                continue;
            }
            LoadTeamInventory();
            if (AwaitsName(actor))
            {
                ++it;
                continue;
            }
            Equip(actor);
            if (!m_teamLink.empty()) SendPlayerLink(actor->GetChannelId());
            const bool restored = m_savedPlayers.count(actor->GetChannelId()) != 0;
            CryLogAlways("[CrysisCoop] Player equipped channel=%u name=%s",
                actor->GetChannelId(), actor->GetEntity()->GetName());
            CryLogAlways("[CrysisCoop] COOP revived channel=%u team=%d health=%d",
                actor->GetChannelId(), GetTeam(id), actor->GetHealth());
            IInventory* inventory = actor->GetInventory();
            auto* classes = gEnv->pEntitySystem ? gEnv->pEntitySystem->GetClassRegistry() : nullptr;
            if (inventory)
                for (const auto& ammo : PlayerAmmo)
                {
                    IEntityClass* type = classes ? classes->FindClass(ammo.name) : nullptr;
                    if (type && (restored || inventory->GetAmmoCount(type) > 0))
                        actor->GetGameObject()->InvokeRMI(CActor::ClSetAmmo(),
                            CActor::AmmoParams(ammo.name, inventory->GetAmmoCount(type)), eRMI_ToRemoteClients);
                }
            const bool hasRifle = inventory && classes && classes->FindClass("SCAR") && inventory->GetItemByClass(classes->FindClass("SCAR"));
            const int pistols = inventory ? inventory->GetCountOfClass("SOCOM") : 0;
            CryLogAlways("[CrysisCoop] COOP loadout channel=%u rifle=%d pistol=%d",
                actor->GetChannelId(), hasRifle ? 1 : 0, pistols);
            it = m_pendingEquipment.erase(it);
        }

        if (!m_enemies[0])
        {
            EntityId found[3] = {};
            for (int i = 0; i < 3; ++i)
            {
                string name;
                name.Format("CoopEnemy%d", i + 1);
                IEntity* entity = gEnv->pEntitySystem->FindEntityByName(name.c_str());
                if (entity && framework->GetIActorSystem()->GetActor(entity->GetId())) found[i] = entity->GetId();
            }
            if (found[0] && found[1] && found[2])
                for (int i = 0; i < 3; ++i) m_enemies[i] = found[i];
        }
        if (m_enemies[0])
        {
            if (m_restorePending)
            {
                bool restored = true;
                for (int i = 0; i < 3; ++i)
                {
                    IActor* enemy = framework->GetIActorSystem()->GetActor(m_enemies[i]);
                    restored = restored && enemy && enemy->GetHealth() > 0;
                }
                if (restored)
                {
                    m_restorePending = false;
                    CryLogAlways("[CrysisCoop] COOP rollback enemies restored count=3 killed=0");
                    for (int i = 0; i < 3; ++i)
                    {
                        IActor* enemy = framework->GetIActorSystem()->GetActor(m_enemies[i]);
                        const Vec3 pos = enemy->GetEntity()->GetWorldPos();
                        CryLogAlways("[CrysisCoop] COOP rollback enemy name=%s health=%d x=%.3f y=%.3f z=%.3f",
                            enemy->GetEntity()->GetName(), enemy->GetHealth(), pos.x, pos.y, pos.z);
                    }
                }
            }
            int killed = 0;
            for (int i = 0; i < 3; ++i)
            {
                IActor* enemy = framework->GetIActorSystem()->GetActor(m_enemies[i]);
                // Missing/despawned actors never count as confirmed kills.
                if (!m_restorePending && enemy && enemy->GetHealth() <= 0) m_dead[i] = true;
                if (m_dead[i]) ++killed;
            }
            if (killed > m_progress)
            {
                m_progress = killed;
                if (auto* storage = g_pGame->GetServerSynchedStorage())
                    storage->SetGlobalValue(MissionProgressKey, killed);
                CryLogAlways("[CrysisCoop] COOP mission server=1 killed=%d total=3 complete=%d", killed, killed == 3 ? 1 : 0);
            }
        }
        // Before the wipe check: the downed die once nobody is left to revive them.
        m_revive.UpdateServer(frameTime, *this);
        UpdateZeroGRegroup();
        UpdateAliveInventory();
        UpdateSuitReplay();
        if (!static_cast<CCoopGame*>(g_pGame)->Intro().BlocksGameplay())
        {
            UpdateIsland();
            UpdateRespawn(frameTime);
            const SplitCost::Scope test(SplitCost::P_Test);
            SplitTest::Update(*this);
        }
    }
    else
    {
        auto* storage = g_pGame->GetSynchedStorage();
        // Disconnect releases the channel storage before the rules entity.
        if (!storage) return;
        int killed = -1;
        if (storage->GetGlobalValue(MissionProgressKey, killed) && killed != m_progress)
        {
            m_progress = killed;
            CryLogAlways("[CrysisCoop] COOP mission server=0 killed=%d total=3 complete=%d", killed, killed == 3 ? 1 : 0);
        }
        int checkpoint = -1;
        if (storage->GetGlobalValue(CheckpointKey, checkpoint) && checkpoint != m_checkpoint)
        {
            m_checkpoint = checkpoint;
            CryLogAlways("[CrysisCoop] COOP checkpoint server=0 id=%d killed=%d", checkpoint, m_progress);
        }
        storage->GetGlobalValue(RetryKey, m_retry);
        if (m_island)
        {
            int stage = -1;
            if (storage->GetGlobalValue(IslandStageKey, stage) && stage != m_islandStage)
            {
                m_islandStage = stage;
                CryLogAlways("[CrysisCoop] ISLAND mission server=0 stage=%d killed=%d", stage, m_progress);
            }
            storage->GetGlobalValue(RallyPlayersKey, m_rallyPlayers);
        }
    }
    m_sampleTimer -= frameTime;
    if (!gEnv->bServer && m_sampleTimer <= 0 && !CoopMode::QuietLog())
    {
        m_sampleTimer = 1;
        IActorIteratorPtr actors = framework->GetIActorSystem()->CreateActorIterator();
        while (IActor* actor = actors->Next())
            if (actor->IsPlayer())
            {
                IInventory* inventory = actor->GetInventory();
                auto* classes = gEnv->pEntitySystem ? gEnv->pEntitySystem->GetClassRegistry() : nullptr;
                const bool hasRifle = inventory && classes && classes->FindClass("SCAR") && inventory->GetItemByClass(classes->FindClass("SCAR"));
                const bool hasPistol = inventory && classes && classes->FindClass("SOCOM") && inventory->GetItemByClass(classes->FindClass("SOCOM"));
                IEntityClass* rifleAmmo = classes ? classes->FindClass("bullet") : nullptr;
                IEntityClass* pistolAmmo = classes ? classes->FindClass("lightbullet") : nullptr;
                CryLogAlways("[CrysisCoop] COOP player channel=%u team=%d health=%d rifle=%d pistol=%d killed=%d rifleAmmo=%d pistolAmmo=%d",
                    actor->GetChannelId(), GetTeam(actor->GetEntityId()), actor->GetHealth(),
                    hasRifle ? 1 : 0, hasPistol ? 1 : 0, m_progress,
                    inventory && rifleAmmo ? inventory->GetAmmoCount(rifleAmmo) : -1,
                    inventory && pistolAmmo ? inventory->GetAmmoCount(pistolAmmo) : -1);
                const Vec3 pos = actor->GetEntity()->GetWorldPos();
                CryLogAlways("[CrysisCoop] COOP position channel=%u health=%d checkpoint=%d retry=%d x=%.3f y=%.3f z=%.3f",
                    actor->GetChannelId(), actor->GetHealth(), m_checkpoint, m_retry, pos.x, pos.y, pos.z);
            }
    }
}

namespace
{
// Scaled integers: synched floats round to 1/1024, which turns a stopped clock
// into a slow one.
constexpr float TimeOfDayHourScale = 10000.0f;
constexpr float TimeOfDaySpeedScale = 1000000.0f;
constexpr float MoonScale = 1000.0f;
// Synched integers arrive clamped to about 2^24; every value stays inside.
constexpr int MoonLevelDefault = 9999000;
constexpr float TimeOfDayHourLimit = 1600.0f;
constexpr float TimeOfDaySpeedLimit = 16.0f;
// Process-wide, so a new level's rules never repeat a previous level's number.
int g_timeOfDaySequence = 0;
int g_moonSequence = 0;

int ScaledHour(float hour)
{
    // Rescue sets 2000 to reach the range's end; the engine clamps it on its next tick.
    return int(floor_tpl(clamp_tpl(hour, -TimeOfDayHourLimit, TimeOfDayHourLimit) * TimeOfDayHourScale + 0.5f));
}

// ITimeOfDay::Tick's rule for an advancing clock: a range that covers the day,
// or an empty one, wraps; any other range holds the clock inside it.
float AdvanceClock(float hour, float step, const ITimeOfDay::SAdvancedInfo& info)
{
    if (step == 0) return hour;
    float next = hour + step;
    if (info.fStartTime <= 0.05f && info.fEndTime >= 23.5f)
    {
        if (next > info.fEndTime) next = info.fStartTime;
        if (next < info.fStartTime) next = info.fEndTime;
    }
    else if (fabs_tpl(info.fStartTime - info.fEndTime) <= 0.05f)
    {
        if (next > 24.0f) next -= 24.0f;
        else if (next < 0.0f) next += 24.0f;
    }
    else
        next = clamp_tpl(next, info.fStartTime, info.fEndTime);
    return next;
}

float HourDifference(float to, float from)
{
    float difference = to - from;
    // Within the day a wrap at midnight is the short way round.
    if (to >= 0 && to <= 24 && from >= 0 && from <= 24)
    {
        if (difference > 12) difference -= 24;
        else if (difference < -12) difference += 24;
    }
    return difference;
}
}

// The level's FlowGraph runs on the server only (Coop:TimeOfDay, the mission's
// Math:Less checks, Time:TimeOfDayTrigger), so the server's clock is the
// mission's. Its time, speed and range reach every client through synched
// storage. The sun follows the clock; the moon is set separately (SetMoon).
void CCoopRules::UpdateTimeOfDay(float frameTime)
{
    const auto& intro = static_cast<CCoopGame*>(g_pGame)->Intro();
    const int stage = intro.Stage();
    ITimeOfDay* time = gEnv->p3DEngine->GetTimeOfDay();
    // Island's cine_0_done is the end of the external plane sequence, before
    // the C17 interior. The standalone beach fixture starts after that event.
    int phase = m_island ? (intro.BlocksGameplay() && stage < 2 ? 0 : 1) : -1;
    if (m_island && !gEnv->bServer)
    {
        auto* storage = g_pGame->GetSynchedStorage();
        if (!storage || !storage->GetGlobalValue(TimeOfDayPhaseKey, phase) || (phase != 0 && phase != 1)) return;
    }
    if (m_island && phase != m_timeOfDayPhase)
    {
        ITimeOfDay::SAdvancedInfo info;
        time->GetAdvancedInfo(info);
        info.fAnimSpeed = 0;
        time->SetAdvancedInfo(info);
        time->SetTime(phase == 0 ? 5.49f : 5.5f, true);
        if (gEnv->bServer)
        {
            OnTimeOfDaySpeed(0);
            if (auto* storage = g_pGame->GetServerSynchedStorage())
                storage->SetGlobalValue(TimeOfDayPhaseKey, phase);
            CryLogAlways("[CrysisCoop] TOD set server=1 phase=%d time=%.5f speed=%.5f",
                phase, time->GetTime(), info.fAnimSpeed);
            OnTimeOfDaySet(true);
        }
        else
            CryLogAlways("[CrysisCoop] TOD apply server=0 phase=%d time=%.5f speed=%.5f",
                phase, time->GetTime(), info.fAnimSpeed);
        // The original MoonDirection node keeps SP's latitude / longitude
        // conversion. This visual property is outside TOD's clock.
        const float latitude = phase == 0 ? -45.0f : 40.0f, longitude = phase == 0 ? 12.0f : 40.0f;
        if (gEnv->bServer) SetMoon(latitude, longitude);
        else if (!ApplyIslandMoon(latitude, longitude)) CryLogAlways("[CrysisCoop] TOD moon failed phase=%d", phase);
        m_timeOfDayPhase = phase;
        m_timeOfDaySampleTimer = 0;
    }
    if (gEnv->bServer) UpdateServerTimeOfDay(frameTime);
    else UpdateClientTimeOfDay(frameTime);
    static const bool timeProbe = gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_todprobe") != nullptr;
    if (CoopMode::QuietLog() && !timeProbe) return;
    m_timeOfDaySampleTimer -= frameTime;
    if (m_timeOfDaySampleTimer > 0) return;
    auto* framework = g_pGame->GetIGameFramework();
    CActor* local = static_cast<CActor*>(framework->GetClientActor());
    if (!gEnv->bServer && (!local || !local->GetChannelId())) return;
    m_timeOfDaySampleTimer = 1;
    ITimeOfDay::SAdvancedInfo info;
    time->GetAdvancedInfo(info);
    const Vec3 sun = gEnv->p3DEngine->GetSunDirNormalized();
    CryLogAlways("[CrysisCoop] TOD sample server=%d channel=%u phase=%d stage=%d serverTime=%.3f time=%.5f speed=%.5f range=%.3f-%.3f seq=%d ticks=%d/%d sun=%.5f,%.5f,%.5f",
        gEnv->bServer ? 1 : 0, local ? local->GetChannelId() : 0, phase, stage,
        framework->GetServerTime().GetSeconds(), time->GetTime(), info.fAnimSpeed, info.fStartTime, info.fEndTime,
        gEnv->bServer ? g_timeOfDaySequence : m_timeOfDaySequence / 2, m_timeOfDayEngineTicks, m_timeOfDayOwnTicks,
        sun.x, sun.y, sun.z);
}

void CCoopRules::OnTimeOfDaySet(bool force)
{
    if (!gEnv->bServer) return;
    m_timeOfDayJump = true;
    m_timeOfDayForce = m_timeOfDayForce || force;
}

void CCoopRules::OnTimeOfDaySpeed(float speed)
{
    // Only the speed: within a frame the engine's range may still be CryAction's.
    if (!gEnv->bServer || !m_missionClockKnown) return;
    m_missionClock.fAnimSpeed = speed;
}

void CCoopRules::SetMoon(float latitude, float longitude)
{
    if (!ApplyIslandMoon(latitude, longitude))
        CryLogAlways("[CrysisCoop] TOD moon failed latitude=%.3f longitude=%.3f", latitude, longitude);
    if (!gEnv->bServer) return;
    if (auto* storage = g_pGame->GetServerSynchedStorage())
    {
        storage->SetGlobalValue(MoonLatitudeKey, int(floor_tpl(latitude * MoonScale + 0.5f)));
        storage->SetGlobalValue(MoonLongitudeKey, int(floor_tpl(longitude * MoonScale + 0.5f)));
        storage->SetGlobalValue(MoonSequenceKey, ++g_moonSequence);
    }
}

void CCoopRules::UpdateServerTimeOfDay(float frameTime)
{
    ITimeOfDay* time = gEnv->p3DEngine->GetTimeOfDay();
    ITimeOfDay::SAdvancedInfo info;
    time->GetAdvancedInfo(info);
    auto* storage = g_pGame->GetServerSynchedStorage();
    if (!storage) return;
    // e_time_of_day_speed reached the clients from here (local since test194, see CoopGame.cpp), and multiplayer's day cycle writes it
    // every frame: 0 while the cycle is off, so the clients' clock stood still (Relic's
    // sunset). The cycle runs at the mission clock's speed instead (sv_timeofdaylength hours
    // per day), and is off while the mission clock stands.
    // The day cycle ignores the clock's range (Relic ran past its 17:30), so it is
    // switched off once a range that does not wrap reaches its end.
    const bool holds = !(m_missionClock.fStartTime <= 0.05f && m_missionClock.fEndTime >= 23.5f) &&
        fabs_tpl(m_missionClock.fStartTime - m_missionClock.fEndTime) > 0.05f;
    const bool atEnd = m_missionClockKnown && holds && m_missionClock.fAnimSpeed > 0 &&
        time->GetTime() >= m_missionClock.fEndTime - 0.001f;
    if (atEnd && time->GetTime() > m_missionClock.fEndTime + 0.001f) time->SetTime(m_missionClock.fEndTime);
    const float missionSpeed = m_missionClockKnown && !atEnd ? m_missionClock.fAnimSpeed : 0.0f;
    if (fabs_tpl(missionSpeed - m_cycleSpeed) > 0.0000001f)
    {
        m_cycleSpeed = missionSpeed;
        ICVar* cycle = gEnv->pConsole->GetCVar("sv_timeofdayenable");
        ICVar* length = gEnv->pConsole->GetCVar("sv_timeofdaylength");
        if (cycle && length)
        {
            if (missionSpeed > 0.0000001f) length->Set(24.0f / (missionSpeed * 3600.0f));
            cycle->Set(missionSpeed > 0.0000001f ? 1 : 0);
            CryLogAlways("[CrysisCoop] TOD day cycle speed=%.6f length=%.4f on=%d", missionSpeed, length->GetFVal(), cycle->GetIVal());
        }
    }
    if (!m_timeOfDayStarted)
    {
        // A new level starts from its own moon; the last level's must not reach
        // a client that joins this one.
        m_timeOfDayStarted = true;
        storage->SetGlobalValue(MoonLatitudeKey, MoonLevelDefault);
        storage->SetGlobalValue(MoonLongitudeKey, MoonLevelDefault);
        storage->SetGlobalValue(MoonSequenceKey, ++g_moonSequence);
        m_timeOfDayJump = m_timeOfDayForce = true;
        m_timeOfDayLast = time->GetTime();
        // The level's own range and speed, before the game starts.
        // Once per level: a checkpoint's reset comes after CryAction has
        // overwritten the engine's values.
        ILevel* level = g_pGame->GetIGameFramework()->GetILevelSystem()->GetCurrentLevel();
        const string name = level && level->GetLevelInfo() ? level->GetLevelInfo()->GetName() : "";
        if (!m_missionClockKnown || name != m_missionClockLevel)
        {
            m_missionClock = info;
            m_missionClockKnown = true;
            m_missionClockLevel = name;
        }
    }
    // At game start CryAction replaces the clock's range and speed with
    // multiplayer's (0-0 and stopped, or its day cycle). Only the level and
    // its graph's Coop:TimeOfDay set them in the campaign.
    if (m_missionClockKnown && (info.fStartTime != m_missionClock.fStartTime || info.fEndTime != m_missionClock.fEndTime ||
        info.fAnimSpeed != m_missionClock.fAnimSpeed))
    {
        if (!m_missionClockRestored++)
            CryLogAlways("[CrysisCoop] TOD mission clock restored speed=%.5f range=%.3f-%.3f (was %.5f %.3f-%.3f)",
                m_missionClock.fAnimSpeed, m_missionClock.fStartTime, m_missionClock.fEndTime,
                info.fAnimSpeed, info.fStartTime, info.fEndTime);
        time->SetAdvancedInfo(m_missionClock);
        info = m_missionClock;
    }
    // Without a renderer the engine may not tick the clock. When it stood
    // still since the last frame, the engine's own Tick moves it, with its
    // range rules; advancing it twice ran Island's sunrise at double speed.
    if (!gEnv->bClient && info.fAnimSpeed != 0)
    {
        if (time->GetTime() == m_timeOfDayAdvanced)
        {
            time->Tick();
            if (time->GetTime() == m_timeOfDayAdvanced)
            {
                const float next = AdvanceClock(time->GetTime(), info.fAnimSpeed * frameTime, info);
                if (next != time->GetTime()) time->SetTime(next);
            }
            if (time->GetTime() != m_timeOfDayAdvanced) ++m_timeOfDayOwnTicks;
        }
        else ++m_timeOfDayEngineTicks;
    }
    m_timeOfDayAdvanced = time->GetTime();
    // Anything but the clock's own run is a jump: Coop:TimeOfDay, the range
    // clamp after a Set past the end (Rescue's 2000), any other caller.
    const float now = time->GetTime();
    const float expected = AdvanceClock(m_timeOfDayLast, info.fAnimSpeed * frameTime, info);
    if (fabs_tpl(HourDifference(now, expected)) > 0.002f + fabs_tpl(info.fAnimSpeed * frameTime)) m_timeOfDayJump = true;
    m_timeOfDayLast = now;
    const int value = ScaledHour(now);
    const int speed = int(floor_tpl(clamp_tpl(info.fAnimSpeed, -TimeOfDaySpeedLimit, TimeOfDaySpeedLimit) * TimeOfDaySpeedScale + 0.5f));
    const int start = ScaledHour(info.fStartTime), end = ScaledHour(info.fEndTime);
    const bool changed = speed != m_timeOfDaySentSpeed || start != m_timeOfDaySentStart || end != m_timeOfDaySentEnd;
    m_timeOfDayPublishTimer -= frameTime;
    // A graph that sets the clock every frame (Mine's Interpol) is passed on twice a second, and only
    // the value: the clients take up small steps smoothly. Every sending replaces the one before in the
    // storage's ordered line to a client; 20 a second were replaced before a guest over a VPN had
    // confirmed them. A forced set, a real jump and a change of speed or range go at once.
    const bool small = m_timeOfDayJump && !m_timeOfDayForce && !changed && fabs_tpl(HourDifference(now, m_timeOfDaySentHour)) < 0.09f;
    if (small)
    {
        if (m_timeOfDayPublishTimer > 0.5f) return;
        m_timeOfDayJump = false;
    }
    const bool jump = small || m_timeOfDayJump;
    if (!jump && !changed && m_timeOfDayPublishTimer > 0) return;
    storage->SetGlobalValue(TimeOfDayStartKey, start);
    storage->SetGlobalValue(TimeOfDayEndKey, end);
    storage->SetGlobalValue(TimeOfDaySpeedKey, speed);
    storage->SetGlobalValue(TimeOfDayValueKey, value);
    if (m_timeOfDayJump)
    {
        // Last, so a client that sees the new number has the value with it.
        storage->SetGlobalValue(TimeOfDaySequenceKey, ++g_timeOfDaySequence * 2 + (m_timeOfDayForce ? 1 : 0));
        CryLogAlways("[CrysisCoop] TOD publish seq=%d time=%.5f speed=%.5f range=%.3f-%.3f force=%d",
            g_timeOfDaySequence, now, info.fAnimSpeed, info.fStartTime, info.fEndTime, m_timeOfDayForce ? 1 : 0);
    }
    else if (changed)
        CryLogAlways("[CrysisCoop] TOD publish time=%.5f speed=%.5f range=%.3f-%.3f", now, info.fAnimSpeed, info.fStartTime, info.fEndTime);
    m_timeOfDaySentHour = now;
    m_timeOfDaySentSpeed = speed;
    m_timeOfDaySentStart = start;
    m_timeOfDaySentEnd = end;
    m_timeOfDayJump = m_timeOfDayForce = false;
    m_timeOfDayPublishTimer = 1;
}

void CCoopRules::UpdateClientTimeOfDay(float frameTime)
{
    auto* storage = g_pGame->GetSynchedStorage();
    if (!storage) return;
    ITimeOfDay* time = gEnv->p3DEngine->GetTimeOfDay();
    int moon = 0;
    if (storage->GetGlobalValue(MoonSequenceKey, moon) && moon != m_moonSequence)
    {
        int latitude = MoonLevelDefault, longitude = MoonLevelDefault;
        storage->GetGlobalValue(MoonLatitudeKey, latitude);
        storage->GetGlobalValue(MoonLongitudeKey, longitude);
        if (latitude == MoonLevelDefault || longitude == MoonLevelDefault) m_moonSequence = moon;
        else if (m_timeOfDaySequence >= 0)
        {
            // After the clock, which a joining client takes first.
            m_moonSequence = moon;
            SetMoon(latitude / MoonScale, longitude / MoonScale);
        }
    }
    int value = 0, speed = 0, start = 0, end = 0, sequence = 0;
    if (!storage->GetGlobalValue(TimeOfDayValueKey, value) || !storage->GetGlobalValue(TimeOfDaySpeedKey, speed) ||
        !storage->GetGlobalValue(TimeOfDayStartKey, start) || !storage->GetGlobalValue(TimeOfDayEndKey, end) ||
        !storage->GetGlobalValue(TimeOfDaySequenceKey, sequence)) return;
    ITimeOfDay::SAdvancedInfo info;
    time->GetAdvancedInfo(info);
    const float hour = value / TimeOfDayHourScale;
    const bool clockChanged = fabs_tpl(info.fAnimSpeed - speed / TimeOfDaySpeedScale) > 0.0000005f ||
        ScaledHour(info.fStartTime) != start || ScaledHour(info.fEndTime) != end;
    const float readSpeed = info.fAnimSpeed;
    const int readStart = ScaledHour(info.fStartTime), readEnd = ScaledHour(info.fEndTime);
    if (clockChanged)
    {
        info.fAnimSpeed = speed / TimeOfDaySpeedScale;
        info.fStartTime = start / TimeOfDayHourScale;
        info.fEndTime = end / TimeOfDayHourScale;
        time->SetAdvancedInfo(info);
        // Relic's clock reads back slightly off and is applied again every frame: log a change only.
        static int s_loggedSpeed = -1, s_loggedStart = -1, s_loggedEnd = -1;
        static float s_nextReadbackLog = 0;
        const float logNow = gEnv->pTimer->GetCurrTime();
        if (speed != s_loggedSpeed || start != s_loggedStart || end != s_loggedEnd || logNow >= s_nextReadbackLog)
        {
            s_nextReadbackLog = logNow + 30.0f;
            if (ICVar* override = gEnv->pConsole->GetCVar("e_time_of_day_speed"))
                CryLogAlways("[CrysisCoop] TOD readback e_time_of_day_speed=%.5f", override->GetFVal());
            s_loggedSpeed = speed; s_loggedStart = start; s_loggedEnd = end;
            CryLogAlways("[CrysisCoop] TOD apply speed=%.5f range=%.3f-%.3f (readback speed=%.7f start=%d end=%d)",
                info.fAnimSpeed, info.fStartTime, info.fEndTime, readSpeed, readStart, readEnd);
        }
    }
    const float now = gEnv->pTimer->GetCurrTime();
    if (sequence != m_timeOfDaySequence)
    {
        // The mission set the clock: taken at once, as the original node does.
        const bool force = m_timeOfDaySequence < 0 || (sequence & 1) != 0;
        m_timeOfDaySequence = sequence;
        time->SetTime(hour, force);
        m_timeOfDayTarget = time->GetTime();
        m_timeOfDayTargetValue = value;
        m_timeOfDayTargetAt = now;
        CryLogAlways("[CrysisCoop] TOD apply seq=%d time=%.5f force=%d", sequence / 2, time->GetTime(), force ? 1 : 0);
    }
    else if (clockChanged || value != m_timeOfDayTargetValue)
    {
        // Re-anchor when speed or range changes too; otherwise idle time since
        // the last sample extrapolates at the new speed and jumps the sky/fog
        // forward before the next value snaps it back.
        m_timeOfDayTarget = hour;
        m_timeOfDayTargetValue = value;
        m_timeOfDayTargetAt = now;
    }
    // Between samples the client's engine runs the same clock. What is left
    // is drift; it is taken up over about a second, without a step in the sky.
    const float expected = AdvanceClock(m_timeOfDayTarget, info.fAnimSpeed * (now - m_timeOfDayTargetAt), info);
    const float drift = HourDifference(expected, time->GetTime());
    if (fabs_tpl(drift) > 0.1f) time->SetTime(expected, true);
    else if (fabs_tpl(drift) > 0.0005f) time->SetTime(time->GetTime() + drift * min(1.0f, frameTime * 2));
}

// The chapter-start black_bars sequence only draws bars; the players can already move.
static bool OnlyBlackBarsPlaying()
{
    bool bars = false, scene = false;
    if (gEnv->pMovieSystem)
        if (ISequenceIt* sequences = gEnv->pMovieSystem->GetSequences(true, false))
        {
            for (IAnimSequence* sequence = sequences->first(); sequence; sequence = sequences->next())
                if (sequence->GetFlags() & IAnimSequence::CUT_SCENE)
                    (stricmp(sequence->GetName(), "black_bars") == 0 ? bars : scene) = true;
            sequences->Release();
        }
    return bars && !scene;
}

void CCoopRules::Update(float frameTime)
{
    const SplitCost::Scope cost(SplitCost::P_Draw);
    DrawFade(frameTime);
    SplitLook::Update();
    if (gEnv->bClient && m_creditsStart > 0)
    {
        const float since = SplitScreen::Seconds() - m_creditsStart;
        const bool padSkip = since > 3 && SplitScreen::PadButtonDown(0x1000);
        const bool kbmSkip = since > 3 && SplitScreen::KbmSkip();
        const bool finished = static_cast<CCoopGame*>(g_pGame)->SplitMenu().DrawCredits(since);
        if ((padSkip || kbmSkip) && !m_creditsSkipped && m_creditsLeaveAt <= 0 && !gEnv->bServer)
        {
            // One skip ends the credits for every player.
            FlowEventParams skip;
            skip.kind = eFlow_Credits;
            skip.text = "skip";
            GetGameObject()->InvokeRMI(SvAirstrike(), skip, eRMI_ToServer);
            m_creditsLeaveAt = SplitScreen::Seconds() + 0.8f;   // the request must go out before this window quits
            CryLogAlways("[CrysisCoop] CREDITS skip request sent after %.1f s", since);
        }
        const bool ownSkip = m_creditsLeaveAt > 0 && SplitScreen::Seconds() >= m_creditsLeaveAt;
        if (finished || ownSkip || m_creditsSkipped)
        {
            CryLogAlways("[CrysisCoop] CREDITS ended by %s after %.1f s", ownSkip ? "own skip" : m_creditsSkipped ? "another player's skip" : "finishing", since);
            // Split windows close (the launcher brings the menu back); a single window returns to the menu.
            CryLogAlways("[CrysisCoop] CREDITS end: leaving");
            m_creditsStart = 0;
            m_creditsSkipped = false;
            m_creditsLeaveAt = 0;
            // Not from here: disconnecting deletes these rules.
            g_pGame->GetIGameFramework()->ExecuteCommandNextFrame(SplitScreen::Enabled() ? "quit" : "disconnect");
        }
    }
    if (gEnv->bClient && m_creditsStart > 0) static_cast<CCoopGame*>(g_pGame)->SplitMenu().ClosePause();
    // Split-screen overlays: drawn here, as the fade, so they land in this frame's scene.
    if (gEnv->bClient && m_creditsStart <= 0) static_cast<CCoopGame*>(g_pGame)->SplitMenu().DrawInGame();
    if (gEnv->bClient && !gEnv->bServer && m_coop && CoopMode::Tank())
    {
        static float s_tankLogged = 0;
        const float t = SplitScreen::Seconds();
        if (t - s_tankLogged > 10) { s_tankLogged = t; LogTankState("client"); }
    }
    // Split-screen: while a scene has the player's control, one view per monitor shows it.
    if (gEnv->bClient && !gEnv->bServer && SplitScreen::Enabled())
    {
        IViewSystem* views = g_pGame->GetIGameFramework()->GetIViewSystem();
        const bool scene = !SplitScreen::LobbyWaiting() && !SplitScreen::MenuOpen() &&
            ((views && views->IsPlayingCutScene() && !OnlyBlackBarsPlaying()) || m_sceneFrozen || m_localStaged || m_creditsStart > 0 ||
             static_cast<CCoopGame*>(g_pGame)->Intro().BlocksGameplay());
        SplitScreen::SetCinema(scene);
    }
    if (!static_cast<CCoopGame*>(g_pGame)->Intro().BlocksGameplay()) DrawCutsceneVote();
    DrawStartHold();
    // The last word before the frame renders, after the scene graphs' updates.
    if (gEnv->bClient) UpdateSceneScreen();
    if (gEnv->bClient && gEnv->pMovieSystem)
    {
        UpdateSceneTeam();
        UpdateSceneClock();
        if (!gEnv->bServer) m_visibility.UpdateClient();
        UpdatePlatformRide();
        UpdateSceneFreeze();
    }
    if (gEnv->bClient && !gEnv->bServer && !m_teamLink.empty())
    {
        auto* local = static_cast<CActor*>(g_pGame->GetIGameFramework()->GetClientActor());
        IEntity* target = EntityByGuid(m_teamLink);
        if (local && local->GetHealth() > 0 && target && local->GetLinkedEntity() != target)
            ApplyPlayerLink(m_teamLink, m_teamLinkOptions);
    }
    if (gEnv->bClient && m_coop)
        if (IActor* local = g_pGame->GetIGameFramework()->GetClientActor())
        {
            // The client's own physics floats its player (gravity areas, Core).
            const bool zeroG = static_cast<CActor*>(local)->GetActorStats() && static_cast<CActor*>(local)->GetActorStats()->inZeroG;
            if (zeroG != m_localZeroG) CryLogAlways("[CrysisCoop] COOP zerog local=%d", zeroG);
            m_localZeroG = zeroG;
        }
    if (gEnv->bClient)
    {
        UpdateFlowDialogs();
        UpdateFlowLines();
    }
    if (!m_coop || (m_progress < 0 && !Campaign()) || !gEnv->bClient || !m_hud ||
        !g_pGame->GetIGameFramework()->GetClientActor()) return;
    if (static_cast<CCoopGame*>(g_pGame)->Intro().BlocksGameplay()) return;
    auto* local = static_cast<CActor*>(g_pGame->GetIGameFramework()->GetClientActor());
    if (!m_retry && (local->GetHealth() <= 0 || local->GetSpectatorMode()))
    {
        m_drawnProgress = -1;
        return;
    }
    if (m_drawnProgress != m_progress || m_drawnCheckpoint != m_checkpoint || m_drawnRetry != m_retry ||
        m_drawnIslandStage != m_islandStage || m_drawnRallyPlayers != m_rallyPlayers)
    {
        string text;
        if (m_retry) text.Format("CO-OP: Team down - returning to checkpoint in %d", m_retry);
        else if (Campaign())
        {
            // The campaign's own MissionObjective nodes tell the objectives; no counter of ours.
        }
        else if (m_island)
        {
            if (m_islandStage == 0) text = "ISLAND: Reach the coastal overlook (southwest)";
            else if (m_islandStage == 1) text.Format("ISLAND: Clear the beach patrol (%d/3)", m_progress);
            else if (m_islandStage == 2) text.Format("ISLAND: Regroup at the beach rendezvous (%d/2)", m_rallyPlayers);
            else text = "ISLAND: Beach secured - Checkpoint reached";
            if (CHUDRadar* radar = m_hud->GetRadar())
            {
                if (IEntity* marker = gEnv->pEntitySystem->FindEntityByName("CoopIslandEntryTarget"))
                    radar->UpdateMissionObjective(marker->GetId(), m_islandStage == 0, "Coastal overlook", false);
                if (IEntity* marker = gEnv->pEntitySystem->FindEntityByName("CoopIslandRally"))
                    radar->UpdateMissionObjective(marker->GetId(), m_islandStage == 2, "Beach rendezvous", false);
            }
        }
        else if (m_checkpoint == 1) text = "CO-OP: Area clear (3/3) - Checkpoint reached";
        else text.Format("CO-OP: Clear the area (%d/3)", m_progress);
        if (!text.empty()) m_hud->DisplayBigOverlayFlashMessage(text.c_str(), 0, 400, 35, ColorF(0.7f, 1, 0.7f, 1));
        // The campaign has no line of ours to replace the countdown with.
        else if (m_retryShown) m_hud->FadeOutBigOverlayFlashMessage();
        m_retryShown = m_retry != 0;
        m_drawnProgress = m_progress;
        m_drawnCheckpoint = m_checkpoint;
        m_drawnRetry = m_retry;
        m_drawnIslandStage = m_islandStage;
        m_drawnRallyPlayers = m_rallyPlayers;
        CryLogAlways("[CrysisCoop] COOP HUD killed=%d checkpoint=%d retry=%d", m_progress, m_checkpoint, m_retry);
        if (m_island) CryLogAlways("[CrysisCoop] ISLAND HUD stage=%d rally=%d", m_islandStage, m_rallyPlayers);
    }
}
