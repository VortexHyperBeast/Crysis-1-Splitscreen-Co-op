#include "StdAfx.h"
#include "CoopMode.h"
#include "CoopIntro.h"
#include "CoopGame.h"
#include "CoopRules.h"
#include "SplitScreen.h"
#include "CoopPlayer.h"
#include "Item.h"
#include "Player.h"
#include "IPlayerInput.h"
#include "GameActions.h"
#include "HUD/HUD.h"
#include <IActionMapManager.h>
#include <IGameTokens.h>
#include <IViewSystem.h>
#include <IRenderAuxGeom.h>
#include <cmath>

namespace
{
constexpr TSynchedKey CoopStartKeys[3] = { 32020, 32021, 32022 };
const char* const SequenceNames[] = { "cine_0_blackAudioScreen", "cine_0_intro", "cine_1_c17intro", "", "cine_1_parachute_seqence", "cine_1_player_hitByScout" };
// The source graph cuts the descent where the Scout's hit has played out.
const float FlightHitTime = 38.1f;
const float FlightEndTime = 39.1f;
const float SequenceLengths[] = { 44, 52, 76, 0, FlightEndTime, 14 };
// How far a client's movie may run ahead of the shared clock before it is sought
// back. The server accepts a stage's end from one second before its length.
const float MovieLeadLimit = 0.8f;
// Below that a leading movie plays this much slower until it is back on the clock.
const float MovieSlowdown = 0.1f;

// Whether a track that acts on its keys (events, sounds, animations, camera cuts)
// has a key in (from, to]: going back over it would replay that moment.
bool DiscreteKeyBetween(IAnimSequence* sequence, float from, float to)
{
    for (int i = 0; i < sequence->GetNodeCount(); ++i)
    {
        IAnimBlock* block = sequence->GetAnimBlock(i);
        for (int t = 0; block && t < block->GetTrackCount(); ++t)
        {
            int param = 0;
            IAnimTrack* track = nullptr;
            if (!block->GetTrackInfo(t, param, &track) || !track) continue;
            const EAnimTrackType type = track->GetType();
            if (type == ATRACK_TCB_FLOAT || type == ATRACK_TCB_VECTOR || type == ATRACK_TCB_QUAT) continue;
            for (int key = 0; key < track->GetNumKeys(); ++key)
            {
                const float time = track->GetKeyTime(key);
                if (time > from && time <= to) return true;
            }
        }
    }
    return false;
}
// The jump's final camera pose is the freefall's first one. The clients agree
// on the handover during its last second, and the fall starts just before that
// camera stops; a client's movie can run up to 0.3 s ahead of the shared clock.
const float JumpHandoffTime = 75;
const float JumpFlightStart = 75.7f;
// The HUD beats of the source FG_cine_0 and FG_cine_1, on their sequences' clocks.
enum { CueBoot = 3, CueShow = 4, CueBreak = 5, CueCount = 6 };
struct HudCue { int stage; float time; const char* overlay; float duration; };
const HudCue HudCues[CueCount] = {
    { 0, 0.5f, "@island.intro", 4 }, { 1, 0.5f, "@island.sevendays", 4 }, { 1, 6.5f, "@island.setscene", 6 },
    { 2, 56.4f, nullptr, 0 },
    // The source sets this at 74.6 s, but its HUD stays out until the 16:9 bars leave.
    { 4, 1, nullptr, 0 },
    { 4, FlightHitTime, nullptr, 0 },
};
// The Image chains of the source FG_cine_0 and FG_cine_1 on their scenes' clocks.
// A curve holds its end values; a repeated time is a jump.
struct ScreenKey { float time, value; };
struct ScreenCurve { int stage; const char* param; int keys; ScreenKey key[6]; };
const ScreenCurve ScreenCurves[] = {
    { 0, "FilterGrain_Amount", 4, { { 0, 0 }, { 5, 0.03f }, { 39.5f, 0.03f }, { 40.5f, 0 } } },
    { 2, "FilterBlurring_Amount", 3, { { 0, 1 }, { 2, 1 }, { 4, 0 } } },
    // Between its two ramps nothing rewrites this, so a healthy player's update clears it.
    { 4, "FilterRadialBlurring_Amount", 6, { { 1, 0 }, { 2, 0.55f }, { 2, 0 }, { 36, 0 }, { 36, 0.55f }, { 40, 0 } } },
    { 4, "ScreenCondensation_Amount", 3, { { 3, 0 }, { 8, 0.2f }, { 18, 0 } } },
    { 4, "ScreenFrost_Amount", 3, { { 3, 0 }, { 11, 0.3f }, { 27, 0 } } },
    { 4, "RainDrops_Amount", 3, { { 6, 0 }, { 9, 0.1f }, { 25, 0 } } },
    // The hit's blur, then the water's, which outlasts the scene onto the beach.
    { 5, "FilterRadialBlurring_Amount", 4, { { 0, 1 }, { 10.4f, 0.2f }, { 10.4f, 2.5f }, { 18.4f, 0 } } },
};
const float ScreenTailEnd = 18.4f;
const ScreenCurve DoorGlow = { 0, "glow", 2, { { 27, 0 }, { 33, 2 } } };
const struct { const char* param; float value; } ScreenSettings[] = {
    { "FilterBlurring_Type", 0 }, { "FilterRadialBlurring_ScreenPosX", 0.5f }, { "FilterRadialBlurring_ScreenPosY", 0.5f },
    { "FilterRadialBlurring_Radius", 1 }, { "ScreenCondensation_CenterAmount", 0 }, { "ScreenFrost_CenterAmount", 1 },
    { "RainDrops_Size", 5 }, { "RainDrops_SizeVariation", 2.5f }, { "RainDrops_SpawnTimeDistance", 0 },
};
// No blur means off. FG_cine_0 wires a second, tighter set to the same events;
// this is the set its comments label.
struct FocusKey { int stage; float time, distance, range, blur; };
const FocusKey FocusKeys[] = {
    { 0, 5, 50, 150, 0.5f }, { 0, 22, 10, 250, 0.5f }, { 0, 32, 0, 0, 0 },
    { 1, 23, 10, 250, 0.5f }, { 1, 28, 50, 150, 0.5f },
    { 2, 1.6f, 1, 5, 0.8f }, { 2, 6.5f, 2, 20, 0.8f }, { 2, 62.4f, 5, 40, 0.8f }, { 2, 73.6f, 0, 0, 0 },
};
// One Interpol:Float feeding Camera:ViewShake: value * angle degrees, value / shift metres.
struct ShakeRamp { int stage; float start, length, from, to, angle, shift, frequency, randomness; };
const ShakeRamp ShakeRamps[] = {
    { 1, 19.4f, 4, 0, 0.1f, 1, 16, 20, 0.005f }, { 1, 24, 8.5f, 0.1f, 0.005f, 1, 16, 20, 0.005f }, { 1, 34, 1.6f, 0.005f, 0.075f, 1, 16, 20, 0.005f },
    { 2, 0, 7.5f, 0.025f, 0.02f, 5, 30, 12, 1 }, { 2, 2.6f, 4.5f, 0.014f, 0.02f, 5, 30, 12, 1 }, { 2, 8, 4.5f, 0.014f, 0.02f, 5, 30, 12, 1 },
    { 2, 13, 3.5f, 0.04f, 0.035f, 5, 30, 12, 1 }, { 2, 17, 7.5f, 0.025f, 0.02f, 5, 30, 12, 1 }, { 2, 25, 4.5f, 0.014f, 0.02f, 5, 30, 12, 1 },
    { 2, 30, 3.5f, 0.04f, 0.035f, 5, 30, 12, 1 }, { 2, 34, 7.5f, 0.025f, 0.02f, 5, 30, 12, 1 }, { 2, 42, 4.5f, 0.014f, 0.02f, 5, 30, 12, 1 },
    { 2, 47, 3.5f, 0.04f, 0.035f, 5, 30, 12, 1 }, { 2, 51, 7.5f, 0.025f, 0.02f, 5, 30, 12, 1 },
    { 2, 58.3f, 2, 0.01f, 0.03f, 1, 4, 20, 0.01f }, { 2, 60.3f, 15, 0.025f, 0.035f, 1, 8, 15, 0.01f },
    { 5, 0, 13.5f, 0.05f, 0.055f, 1, 4, 17.5f, 0.01f },
};
float CurveValue(const ScreenCurve& curve, float time)
{
    if (time <= curve.key[0].time) return curve.key[0].value;
    for (int i = 1; i < curve.keys; ++i)
        if (time < curve.key[i].time)
        {
            const ScreenKey& from = curve.key[i - 1];
            const ScreenKey& to = curve.key[i];
            return from.value + (to.value - from.value) * (time - from.time) / (to.time - from.time);
        }
    return curve.key[curve.keys - 1].value;
}
void SetDoorGlow(int subMaterial, float value)
{
    IEntity* door = gEnv->pEntitySystem->FindEntityByName("cine_1_caveDoor_aniObj");
    IEntityRenderProxy* render = door ? static_cast<IEntityRenderProxy*>(door->GetProxy(ENTITY_PROXY_RENDER)) : nullptr;
    if (IMaterial* material = render ? render->GetRenderMaterial(0) : nullptr)
        material->GetSafeSubMtl(subMaterial)->SetGetMaterialParamFloat(DoorGlow.param, value, false);
}
int BurningEffects(const char* format, int count)
{
    int burning = 0;
    for (int i = 1; i <= count; ++i)
    {
        string name;
        name.Format(format, i);
        IEntity* entity = gEnv->pEntitySystem->FindEntityByName(name.c_str());
        for (int slot = 0; entity && slot < entity->GetSlotCount(); ++slot)
            if (entity->GetParticleEmitter(slot)) { ++burning; break; }
    }
    return burning;
}
bool MovieStage(int stage) { return stage >= 0 && stage < 6 && stage != 3; }
int NextStage(int stage) { return stage == 2 ? 4 : stage == 5 ? 3 : stage + 1; }
int PreviousStage(int stage) { return stage == 4 ? 2 : stage - 1; }

CCoopRules* Rules()
{
    return g_pGame->GetGameRules() ? static_cast<CCoopRules*>(g_pGame->GetGameRules()) : nullptr;
}

// Comfortably more than the swim from the landing to the beach takes.
constexpr float ProbeSwimTime = 50;

bool ChaseProbe() { return gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_chaseprobe") != nullptr; }
bool SuitProbe() { return gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_suitprobe") != nullptr; }
bool DataProbe() { return gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_dataprobe") != nullptr; }
const char* const DataLaptop = "electronic_devices/computers.LaptopBig_Download2";

// After the boat scene the scout's trail crosses these areas: Last_scout, Scout_scream,
// Scout_scream2, Very_last_scout, then End_Trigger's shape.
const Vec2 ChaseStops[] = { Vec2(1287.0f, 3517.0f), Vec2(1206.5f, 3514.5f), Vec2(1155.0f, 3584.0f),
    Vec2(1164.0f, 3610.7f), Vec2(1170.0f, 3672.0f) };

// -coop_aztecprobe and -coop_boatprobe walk into the area that starts that campaign scene.
bool SceneProbe(Vec3* area = nullptr)
{
    ICmdLine* line = gEnv->pSystem->GetICmdLine();
    // Enter the source's narrow cine_6_shape, not the trigger entity's marker
    // outside it. Starting near the ground also avoids drifting past on landing.
    if (line->FindArg(eCLAT_Pre, "coop_chaseprobe") || line->FindArg(eCLAT_Pre, "coop_boatprobe"))
    { if (area) *area = Vec3(1342.06f, 3499.98f, 160.8f); return true; }
    if (line->FindArg(eCLAT_Pre, "coop_dataprobe")) { if (area) *area = Vec3(1000.6f, 3350.8f, 115.3f); return true; }
    if (line->FindArg(eCLAT_Pre, "coop_aztecprobe")) { if (area) *area = Vec3(1545.0f, 2370.2f, 107.2f); return true; }
    return false;
}

CPlayer* LocalPlayer()
{
    return static_cast<CPlayer*>(g_pGame->GetIGameFramework()->GetClientActor());
}

int EnabledFilters()
{
    return int(g_pGameActions->FilterCutscene()->Enabled()) +
        int(g_pGameActions->FilterCutsceneNoPlayer()->Enabled()) +
        int(g_pGameActions->FilterInVehicleSuitMenu()->Enabled()) +
        int(g_pGameActions->FilterNoGrenades()->Enabled()) +
        int(g_pGameActions->FilterNoMove()->Enabled());
}
}

void CCoopIntro::Init(CCoopGame& game)
{
    const ICmdLine* command = gEnv->pSystem->GetICmdLine();
    m_enabled = command->FindArg(eCLAT_Pre, "coop_intro") != nullptr;
    if (!m_enabled && CoopMode::MenuFlow()) game.GetIGameFramework()->GetILevelSystem()->AddListener(this);
    if (!m_enabled) return;
    m_test = command->FindArg(eCLAT_Pre, "coop_introtest") != nullptr;
    m_holdTest = m_test && command->FindArg(eCLAT_Pre, "coop_joinholdtest");
    m_landingProbe = command->FindArg(eCLAT_Pre, "coop_landingprobe") != nullptr;
    if (const ICmdLineArg* start = command->FindArg(eCLAT_Pre, "coop_start"))
        m_hasStart = sscanf(start->GetValue(), "%f,%f,%f", &m_start.x, &m_start.y, &m_start.z) == 3;
    if (m_holdTest)
        if (const ICmdLineArg* reconnect = command->FindArg(eCLAT_Pre, "coop_reconnecttest"))
            if (reconnect->GetIValue() >= 1024 && reconnect->GetIValue() <= 65535)
                m_reconnectPort = reconnect->GetIValue();
    if (const ICmdLineArg* capture = command->FindArg(eCLAT_Pre, "coop_introcapture"))
    {
        m_capturePath = capture->GetValue();
        m_captureLog = fopen((m_capturePath + "\\capture.log").c_str(), "w");
    }
    m_started = std::chrono::steady_clock::now();
    game.GetIGameFramework()->GetILevelSystem()->AddListener(this);
    CryLogAlways("[CrysisCoop] INTRO enabled test=%d", m_test ? 1 : 0);
}

void CCoopIntro::OnLoadingStart(ILevelInfo* level)
{
    CoopMode::SetLevel(level ? level->GetName() : nullptr);
    if (CoopMode::MenuFlow())
    {
        m_enabled = CoopMode::Intro();
        m_hasStart = false;
        if (!m_enabled) return;
    }
    // The server goes on from Island's opening to the next campaign level.
    else if (!CoopMode::Intro())
    {
        m_enabled = false;
        return;
    }
    // A reconnect creates another level context in the same game instance.
    // Movie objects belong to the old context; never retain their pointers.
    m_stage = -1;
    m_skipVoteId = 0;
    for (auto& sequence : m_sequences) sequence = nullptr;
    for (auto& scene : m_sceneData) scene = nullptr;
    for (bool& added : m_sceneAdded) added = false;
    m_sceneEvents.Clear();
    m_handoff = nullptr;
    m_playOnStart = false;
    m_flightPath.clear();
    m_flightViewAt = -1;
    m_nextFlightSample = 0;
    m_flightPlayers.clear();
    m_flightLinked.clear();
    m_ready = m_readyAcknowledged = m_controlsLocked = m_waitingSpawn = false;
    m_preparing = m_moviePaused = m_active = m_done = false;
    m_catchingUp = false;
    m_movementStarted = m_movementDone = m_quit = false;
    m_shoreDone = m_probeMoved = false;
    m_jesterProbeAt = -1;
    m_jesterStep = 0;
    m_chaseStep = -2;
    m_nextChaseMove = 0;
    m_dataPlaced = false;
    m_nextUseTry = 0;
    m_useTries = 0;
    m_suitProbeStep = 0;
    m_nextSuitProbe = 0;
    m_nextProbeMove = 0;
    m_landingItem = 0;
    m_nextSwimSample = 0;
    m_readyChannels.clear();
    m_catchUpChannels.clear();
    m_doneChannels.clear();
    m_preparedChannels.clear();
    m_completedAt = -1;
    m_nextSample = m_nextReadySend = m_lastMovieTime = m_movieHold = 0;
    m_presentAt = -1;
    m_linkedCamera = 0;
    m_fadeLoggedStage = -1;
    m_hudCue = 0;
    m_nextRestoreCapture = 1;
    m_flybyCloudsGone = false;
    m_started = std::chrono::steady_clock::now();
    m_waited = 0;
    m_startShared = false;
    m_loaded = false;
    m_inGame = false;
    if (!level || stricmp(level->GetName(), "CoopIntro") != 0)
        Fail("unexpected level");
}

void CCoopIntro::OnLoadingComplete(ILevel* level)
{
    if (!m_enabled || m_stage == -2 || !level || stricmp(level->GetLevelInfo()->GetName(), "CoopIntro") != 0) return;
    string flightFilename = level->GetLevelInfo()->GetPath();
    flightFilename += "/flight.xml";
    XmlNodeRef flight = gEnv->pSystem->LoadXmlFile(flightFilename.c_str());
    XmlNodeRef path = flight ? flight->findChild("Nodes") : XmlNodeRef();
    path = path ? path->getChild(0)->findChild("Track") : XmlNodeRef();
    if (!path || path->getChildCount() < 2) { Fail("freefall path missing"); return; }
    for (int i = 0; i < path->getChildCount(); ++i)
    {
        FlightKey key;
        if (!path->getChild(i)->getAttr("time", key.time) || !path->getChild(i)->getAttr("value", key.position) ||
            (i && key.time <= m_flightPath.back().time)) { Fail("invalid freefall path"); return; }
        m_flightPath.push_back(key);
    }
    string filename = level->GetLevelInfo()->GetPath();
    filename += "/intro.xml";
    XmlNodeRef data = gEnv->pSystem->LoadXmlFile(filename.c_str());
    if (!data) { Fail("intro.xml missing"); return; }
    for (int i = 0; i < 6; ++i)
    {
        if (!MovieStage(i)) continue;
        XmlNodeRef source;
        for (int child = 0; child < data->getChildCount(); ++child)
        {
            XmlNodeRef candidate = data->getChild(child);
            if (strcmp(candidate->getAttr("Name"), SequenceNames[i]) == 0) source = candidate;
        }
        if (!source) { Fail("opening sequence XML missing"); return; }
        m_sceneData[i] = source;
        if (!gEnv->bServer)
        {
            IAnimSequence* sequence = gEnv->pMovieSystem->LoadSequence(source);
            if (!sequence) { Fail("opening sequence failed to load"); return; }
            m_sequences[i] = sequence;
            static_cast<CCoopGame*>(g_pGame)->SceneSounds().Watch(sequence);
            const int remove = IAnimSequence::PLAY_ONRESET | IAnimSequence::ORT_CONSTANT |
                IAnimSequence::ORT_LOOP | IAnimSequence::NO_SEEK | IAnimSequence::NO_PHYSICS | IAnimSequence::NO_AI;
            sequence->SetFlags((sequence->GetFlags() & ~remove) | IAnimSequence::NO_ABORT);
            // Freefall keeps the actual player view and native fists animations.
            if (i == 4) sequence->SetFlags(IAnimSequence::NO_ABORT);
            if (!gEnv->pMovieSystem->AddMovieListener(sequence, this))
            { Fail("opening sequence listener failed"); return; }
        }
    }
    m_loaded = true;
}

void CCoopIntro::UpdateCamera()
{
    const bool warming = m_enabled && m_warmFrames > 0;
    // Campaign scenes play outside the opening's stages, on this same camera path; in
    // later levels too, where the opening is off.
    // A headless server has no MovieSystem, and before its map loads it is not yet bServer.
    if ((!m_enabled && !CoopMode::LaterLevel()) || gEnv->bServer || !gEnv->pMovieSystem ||
        (m_enabled && !warming && !m_handoff && m_active && m_stage == 4)) return;
    const SCameraParams& movie = gEnv->pMovieSystem->GetCameraParams();
    const EntityId cameraId = movie.cameraEntityId;
    IEntity* camera = warming ? gEnv->pEntitySystem->FindEntityByName("cine_1_player_ScoutHit_Camera") :
        gEnv->pEntitySystem->GetEntity(cameraId);
    auto* framework = g_pGame->GetIGameFramework();
    IView* view = framework->GetIViewSystem()->GetActiveView();
    if (!camera || !view || (!warming && view->GetLinkedId() != cameraId)) return;
    // TrackView selects and animates the camera. Its plain CameraSource entity
    // leaves this view at the origin in multiplayer; supply its transform only.
    SViewParams params = *view->GetCurrentParams();
    params.position = camera->GetWorldPos();
    params.rotation = camera->GetWorldRotation();
    params.fov = movie.fFOV;
    // The engine's own near plane (0.25 m), as a single-player scene camera gets. A
    // closer one shows the scene's first-person stand-in (Island's plane: cine_1_Fake_Player)
    // clipping into the view.
    params.nearplane = 0;
    params.blend = false;
    view->SetCurrentParams(params);
    if (!warming && m_linkedCamera != cameraId)
    {
        m_linkedCamera = cameraId;
        CryLogAlways("[CrysisCoop] INTRO camera adapter entity=%u", cameraId);
    }
}

void CCoopIntro::OnInGame()
{
    if (!m_enabled || gEnv->bServer) return;
    m_inGame = true;
    if (m_stage == -1)
    {
        m_readyAcknowledged = false;
        m_nextReadySend = 0;
    }
    CryLogAlways("[CrysisCoop] INTRO client in game stage=%d", m_stage);
}

void CCoopIntro::OnLoadingError(ILevelInfo*, const char* error)
{
    Fail(error ? error : "level loading error");
}

void CCoopIntro::OnDisconnected()
{
    if (!m_enabled || gEnv->bServer || !BlocksGameplay()) return;
    // The disconnected channel can no longer carry a failure acknowledgement.
    Fail("client disconnected", false);
    m_inGame = false;
}

void CCoopIntro::OnLevelNotFound(const char*)
{
    Fail("level not found");
}

void CCoopIntro::Prepare(int stage)
{
    if (stage == 4) RememberFlightPlayers();
    m_stage = stage;
    m_preparing = true;
    m_preparedChannels.clear();
    m_doneChannels.clear();
    m_flightChainAt = m_startsAt + CTimeValue(JumpFlightStart);
    m_startsAt = g_pGame->GetIGameFramework()->GetServerTime();
    CryLogAlways("[CrysisCoop] INTRO preparing stage=%d name=%s ready=%u",
        stage, SequenceNames[stage], unsigned(m_readyChannels.size()));
    SendState(10 + stage, CTimeValue());
}

void CCoopIntro::Schedule(int stage)
{
    m_stage = stage;
    m_preparing = false;
    m_doneChannels.clear();
    if (stage == 3)
    {
        FinishScenes();
        if (Rules()) Rules()->EndCutscene(m_skipVoteId);
        m_completedAt = std::chrono::duration<float>(std::chrono::steady_clock::now() - m_started).count();
        CryLogAlways("[CrysisCoop] INTRO complete server=1");
    }
    else
    {
        if (stage == 0 && Rules()) m_skipVoteId = Rules()->BeginCutscene("Island_opening");
        const CTimeValue now = g_pGame->GetIGameFramework()->GetServerTime();
        m_startsAt = now + CTimeValue(stage == 0 || stage == 5 ? 1.0f : 0.25f);
        if (stage == 4 && m_flightChainAt > m_startsAt) m_startsAt = m_flightChainAt;
        if (m_sceneData[stage] && !m_sceneAdded[stage])
        {
            m_sceneEvents.Add(m_sceneData[stage], m_startsAt.GetSeconds(), false);
            m_sceneAdded[stage] = true;
        }
        CryLogAlways("[CrysisCoop] INTRO scheduled stage=%d name=%s start=%.3f ready=%u",
            stage, SequenceNames[stage], m_startsAt.GetSeconds(), unsigned(m_readyChannels.size()));
    }
    SendState(stage, m_startsAt);
}

void CCoopIntro::SendState(int stage, CTimeValue startsAt)
{
    if (CCoopRules* rules = Rules())
    {
        // Unready clients may still be loading their movie bindings. Never
        // deliver a preparation/schedule before their ready handshake.
        for (int channel : m_readyChannels)
            rules->SendIntroState(stage, startsAt, channel);
        for (int channel : m_catchUpChannels)
            rules->SendIntroState(stage, startsAt, channel, true);
    }
}

void CCoopIntro::OnAck(int channel, int stage, int status)
{
    if (!m_enabled || !gEnv->bServer) return;
    if (channel <= 0 || !g_pGame->GetIGameFramework()->GetNetChannel(channel))
    {
        CryLogAlways("[CrysisCoop] INTRO ack rejected server=1 channel=%d stage=%d status=%d reason=channel-not-ready",
            channel, stage, status);
        return;
    }
    if (m_stage == -2 || m_stage == 3)
    {
        if (stage == -1 && status == 0)
        {
            CryLogAlways("[CrysisCoop] INTRO late join channel=%d stage=%d", channel, m_stage);
            if (CCoopRules* rules = Rules()) rules->SendIntroState(m_stage, CTimeValue(), channel, true);
        }
        return;
    }
    CActor* player = Rules() ? Rules()->GetActorByChannelId(channel) : nullptr;
    if (status == 2)
    {
        if (m_readyChannels.count(channel) || m_catchUpChannels.count(channel)) Fail("client presentation failed");
        return;
    }
    if (stage == -1 && status == 0 && MovieStage(m_stage) && !m_readyChannels.count(channel))
    {
        if (!player || !player->IsPlayer() || player->GetHealth() <= 0 || player->GetSpectatorMode()) return;
        if (m_catchUpChannels.insert(channel).second)
            CryLogAlways("[CrysisCoop] INTRO mid-join channel=%d stage=%d preparing=%d", channel, m_stage, m_preparing ? 1 : 0);
        if (CCoopRules* rules = Rules()) rules->SendIntroState(10 + m_stage, CTimeValue(), channel, true);
        return;
    }
    if (status == 3 && m_catchUpChannels.count(channel))
    {
        CryLogAlways("[CrysisCoop] INTRO catch-up prepared server=1 channel=%d stage=%d", channel, stage);
        if (CCoopRules* rules = Rules())
        {
            // Asset preparation may span a scene boundary. Re-prepare the
            // latest scene instead of sending an obsolete shared start.
            if (stage != m_stage) rules->SendIntroState(10 + m_stage, CTimeValue(), channel, true);
            else if (!m_preparing) rules->SendIntroState(m_stage, m_startsAt, channel, true);
        }
        return;
    }
    if (stage == -1 && status == 0 && m_stage == -1)
    {
        // Local movie readiness can arrive before server OnClientEnteredGame.
        // Retain the authenticated channel; wait for its live actor in Update.
        if (m_readyChannels.insert(channel).second)
        {
            CryLogAlways("[CrysisCoop] INTRO ack server=1 channel=%d stage=-1 status=0", channel);
            CryLogAlways("[CrysisCoop] INTRO ready accepted channel=%d actor=%d health=%d spectator=%d",
                channel, player ? 1 : 0, player ? player->GetHealth() : -999,
                player ? int(player->GetSpectatorMode()) : -1);
        }
        if (CCoopRules* rules = Rules()) rules->SendIntroState(-1, CTimeValue(), channel);
    }
    else if (status == 3 && m_preparing && stage == m_stage && m_readyChannels.count(channel))
    {
        if (m_preparedChannels.insert(channel).second)
        {
            CryLogAlways("[CrysisCoop] INTRO ack server=1 channel=%d stage=%d status=3", channel, stage);
            CryLogAlways("[CrysisCoop] INTRO prepared server=1 channel=%d stage=%d", channel, stage);
        }
        if (m_preparedChannels.size() == m_readyChannels.size()) Schedule(stage);
    }
    else if (status == 1 && !m_preparing && stage == m_stage && MovieStage(m_stage) && m_readyChannels.count(channel))
    {
        CryLogAlways("[CrysisCoop] INTRO ack server=1 channel=%d stage=%d status=%d", channel, stage, status);
        // Only an active stage can complete, and never before its normal end.
        const float elapsed = (g_pGame->GetIGameFramework()->GetServerTime() - m_startsAt).GetSeconds();
        if (elapsed < SequenceLengths[m_stage] - 1.0f) { Fail("client finished before sequence end"); return; }
        m_doneChannels.insert(channel);
        if (m_doneChannels.size() == m_readyChannels.size())
        {
            if (m_stage == 5) { RestoreFlight(); Schedule(3); }
            else Prepare(NextStage(m_stage));
        }
    }
}

void CCoopIntro::OnState(int stage, CTimeValue startsAt, bool catchUp, bool skipped)
{
    if (!m_enabled || gEnv->bServer || m_stage == -2 || m_stage == 3 || !(stage == -2 || stage == -1 || stage == 3 || MovieStage(stage) || MovieStage(stage - 10))) return;
    if (skipped && stage == 3)
    {
        CryLogAlways("[CrysisCoop] INTRO skipped server=0 stage=%d", m_stage);
        StopMovie();
        RememberFlightPlayers();
        // The hit in the fall breaks the HUD; a skip before it breaks it here,
        // shown or not (CCoopRules::BreakHud). Away from the beach nothing would reboot it.
        const bool broken = m_hudCue > CueBreak;
        m_hudCue = CueCount;
        LearnStart();
        if (!m_hasStart && !broken && Rules()) Rules()->BreakHud();
        CryLogAlways("[CrysisCoop] INTRO complete server=0");
        Restore();
        ResetScreenEffects();
        if (Rules()) Rules()->RestoreSceneScreen("Island_opening");
        m_stage = 3;
        m_effectStage = 3;
        m_completedAt = std::chrono::duration<float>(std::chrono::steady_clock::now() - m_started).count();
        return;
    }
    if (stage == -2) { Fail("server cancelled opening"); return; }
    m_readyAcknowledged = true;
    if (stage >= 10)
    {
        const int preparingStage = stage - 10;
        if (catchUp)
        {
            if (!m_loaded || !m_inGame || !m_ready) { Fail("invalid opening catch-up preparation"); return; }
            m_catchingUp = true;
            if (preparingStage == m_stage)
            {
                if (CCoopRules* rules = Rules()) rules->SendIntroAck(m_stage, 3);
                return;
            }
            if (preparingStage < m_stage) return;
            // Stop the previous movie before assigning its replacement stage.
            // Input remains locked throughout this scene transition.
            if (m_active || m_moviePaused || m_handoff) StopMovie();
            m_stage = PreviousStage(preparingStage);
            CPlayer* player = LocalPlayer();
            CryLogAlways("[CrysisCoop] INTRO catch-up preparing server=0 channel=%u stage=%d",
                player ? player->GetChannelId() : 0, preparingStage);
        }
        if (m_preparing && preparingStage == m_stage) return;
        if (preparingStage != NextStage(m_stage) || !m_loaded || !m_sequences[preparingStage])
        { Fail("unexpected preparation order"); return; }
        m_stage = preparingStage;
        m_preparing = true;
        m_done = false;
        m_nextSample = 0;
        m_lastMovieTime = 0;
        if (m_stage == 4) RememberFlightPlayers();
        // Pausing would also freeze the jump's camera; the freefall starts
        // alongside that movie instead, as it does in the source.
        m_playOnStart = m_handoff != nullptr;
        if (!m_playOnStart)
        {
            gEnv->pMovieSystem->PlaySequence(m_sequences[m_stage], true);
            if (!gEnv->pMovieSystem->IsPlaying(m_sequences[m_stage]))
            { Fail("movie preparation did not start"); return; }
            // This fixture has no other playing movies. Freeze its timeline while
            // the other client finishes the same synchronous asset preparation.
            gEnv->pMovieSystem->Pause();
            m_moviePaused = true;
            m_lastMovieTime = gEnv->pMovieSystem->GetPlayingTime(m_sequences[m_stage]);
        }
        CPlayer* player = LocalPlayer();
        // The HUD drops spectators to its MP screen; the source shows this scene
        // through the broken HUD.
        if (m_stage == 5 && player) static_cast<SPlayerStats*>(player->GetActorStats())->spectatorMode = CActor::eASM_None;
        // The loadout's pickup lines wait in the hidden HUD's log for its first
        // frame. The source player picks up nothing; only this reload clears them.
        if (m_stage == 2 && m_hud)
        {
            m_hud->GameRulesSet("");
            m_hud->GameRulesSet(Rules()->GetEntity()->GetClass()->GetName());
        }
        if (m_stage == 4 && player && player->GetInventory())
        {
            IEntityClass* fists = gEnv->pEntitySystem->GetClassRegistry()->FindClass("Fists");
            const EntityId id = fists ? player->GetInventory()->GetItemByClass(fists) : 0;
            if (id) g_pGame->GetIGameFramework()->GetIItemSystem()->SetActorItem(player, id);
        }
        // Reaching the distant impact camera stalls one frame for seconds. Take
        // that behind the black fade, or the shared start would pass without us.
        m_warmFrames = m_stage == 5 ? 5 : 0;
        if (!m_warmFrames) FinishPreparation();
        return;
    }
    if (stage == -1 || (!m_preparing && stage == m_stage && startsAt == m_startsAt)) return;
    if (stage == 3)
    {
        if (catchUp)
        {
            if ((m_stage != -1 && !m_catchingUp) || !m_loaded || !m_inGame || !m_ready)
            { Fail("invalid opening catch-up"); return; }
            CryLogAlways("[CrysisCoop] INTRO catch-up complete server=0");
        }
        else if (m_stage != 5 || !m_done) { Fail("opening completed before local movie end"); return; }
    }
    else if (!m_preparing || stage != m_stage || (!m_moviePaused && !m_playOnStart))
    { Fail("sequence scheduled before preparation"); return; }
    if (stage == 3)
    {
        CryLogAlways("[CrysisCoop] INTRO complete server=0");
        Restore();
        m_completedAt = std::chrono::duration<float>(std::chrono::steady_clock::now() - m_started).count();
    }
    m_stage = stage;
    m_preparing = false;
    m_startsAt = startsAt;
    m_done = false;
    m_nextSample = 0;
}

void CCoopIntro::FinishPreparation()
{
    CPlayer* player = LocalPlayer();
    CryLogAlways("[CrysisCoop] INTRO prepared server=0 channel=%u stage=%d name=%s movieTime=%.3f",
        player ? player->GetChannelId() : 0, m_stage, SequenceNames[m_stage], m_lastMovieTime);
    if (CCoopRules* rules = Rules()) rules->SendIntroAck(m_stage, 3);
}

void CCoopIntro::UpdateHud()
{
    if (!m_hud || m_handoff || !BlocksGameplay()) return;
    for (; m_hudCue < CueCount; ++m_hudCue)
    {
        const HudCue& cue = HudCues[m_hudCue];
        if (cue.stage > m_stage || (cue.stage == m_stage && (!m_active || m_lastMovieTime < cue.time))) return;
        // A client catching up keeps the HUD state, not the moments it missed.
        const bool missed = cue.stage < m_stage;
        if (cue.overlay && !missed)
            m_hud->DisplayBigOverlayFlashMessage(cue.overlay, cue.duration, 400, 400, ColorF(0.965f, 0.965f, 0.965f, 1));
        else if (m_hudCue == CueBoot && !missed && Rules()) Rules()->RebootHud();
        else if (m_hudCue == CueShow) m_hud->Show(true);
        else if (m_hudCue == CueBreak && Rules()) Rules()->BreakHud();
        CPlayer* player = LocalPlayer();
        CryLogAlways("[CrysisCoop] INTRO hud cue channel=%u index=%d stage=%d movieTime=%.3f missed=%d",
            player ? player->GetChannelId() : 0, m_hudCue, m_stage, m_lastMovieTime, missed ? 1 : 0);
    }
}

void CCoopIntro::OnMovieEvent(EMovieEvent event, IAnimSequence* sequence)
{
    if (!m_active || !MovieStage(m_stage) || sequence != m_sequences[m_stage]) return;
    if (event == MOVIE_EVENT_ABORTED) { Fail("opening sequence aborted"); return; }
    if (event == MOVIE_EVENT_STOP) FinishStage();
}

void CCoopIntro::FinishStage()
{
    m_active = false;
    m_done = true;
    // Detach locally before acknowledging the landing. This orders the owning
    // client's final position before the server releases normal physics.
    if (m_stage == 5) RestoreFlight();
    CPlayer* player = LocalPlayer();
    CryLogAlways("[CrysisCoop] INTRO end channel=%u stage=%d name=%s movieTime=%.3f slowed=%.3f",
        player ? player->GetChannelId() : 0, m_stage, SequenceNames[m_stage], m_lastMovieTime, m_slowedTime);
    m_slowedTime = 0;
    if (CCoopRules* rules = Rules()) rules->SendIntroAck(m_stage, 1);
}

void CCoopIntro::Capture(int channel, float movieTime)
{
    if (m_capturePath.empty() || !gEnv->pRenderer) return;
    string filename;
    filename.Format("%s\\frame-%04u.jpg", m_capturePath.c_str(), ++m_captureFrame);
    const bool saved = gEnv->pRenderer->ScreenShot(filename.c_str());
    CryLogAlways("[CrysisCoop] INTRO capture channel=%d stage=%d movieTime=%.3f frame=%u saved=%d file=%s",
        channel, m_stage, movieTime, m_captureFrame, saved ? 1 : 0, filename.c_str());
    if (m_captureLog)
    {
        fprintf(m_captureLog, "[CrysisCoop] INTRO capture channel=%d stage=%d movieTime=%.3f frame=%u saved=%d file=%s\n",
            channel, m_stage, movieTime, m_captureFrame, saved ? 1 : 0, filename.c_str());
        fflush(m_captureLog);
    }
}

void CCoopIntro::LogPresentation(int channel)
{
    const CCamera& systemCamera = gEnv->pSystem->GetViewCamera();
    const CCamera& renderCamera = gEnv->pRenderer->GetCamera();
    const SCameraParams& movie = gEnv->pMovieSystem->GetCameraParams();
    IEntity* cameraEntity = gEnv->pEntitySystem->GetEntity(movie.cameraEntityId);
    const Vec3 systemPos = systemCamera.GetPosition();
    const Vec3 renderPos = renderCamera.GetPosition();
    const Vec3 renderDir = renderCamera.GetViewdir();
    const Vec3 moviePos = cameraEntity ? cameraEntity->GetWorldPos() : Vec3(ZERO);
    const Vec3 movieDir = cameraEntity ? cameraEntity->GetWorldRotation().GetColumn1() : Vec3(ZERO);
    IView* view = g_pGame->GetIGameFramework()->GetIViewSystem()->GetActiveView();
    const SViewParams* params = view ? view->GetCurrentParams() : nullptr;
    const Vec3 viewPos = params ? params->position : Vec3(ZERO);
    CryLogAlways("[CrysisCoop] INTRO camera channel=%d stage=%d movieTime=%.3f system=%.3f,%.3f,%.3f render=%.3f,%.3f,%.3f renderDir=%.3f,%.3f,%.3f renderFov=%.3f near=%.3f far=%.3f movieId=%u movie=%.3f,%.3f,%.3f movieDir=%.3f,%.3f,%.3f movieFov=%.3f view=%.3f,%.3f,%.3f viewFov=%.3f linked=%u",
        channel, m_stage, m_lastMovieTime, systemPos.x, systemPos.y, systemPos.z,
        renderPos.x, renderPos.y, renderPos.z, renderDir.x, renderDir.y, renderDir.z,
        RAD2DEG(renderCamera.GetFov()), renderCamera.GetNearPlane(), renderCamera.GetFarPlane(), movie.cameraEntityId,
        moviePos.x, moviePos.y, moviePos.z, movieDir.x, movieDir.y, movieDir.z, RAD2DEG(movie.fFOV),
        viewPos.x, viewPos.y, viewPos.z, params ? RAD2DEG(params->fov) : 0, view ? view->GetLinkedId() : 0);
    float color = 0, colorC = 0, brightness = 0, dof = 0, dofActive = 0;
    gEnv->p3DEngine->GetPostEffectParam("Global_User_ColorK", color);
    gEnv->p3DEngine->GetPostEffectParam("Global_User_ColorC", colorC);
    gEnv->p3DEngine->GetPostEffectParam("Global_User_Brightness", brightness);
    gEnv->p3DEngine->GetPostEffectParam("Dof_User_Active", dof);
    gEnv->p3DEngine->GetPostEffectParam("Dof_Active", dofActive);
    CryLogAlways("[CrysisCoop] INTRO effects channel=%d stage=%d colorK=%.3f colorC=%.3f brightness=%.3f dof=%.3f dofActive=%.3f timeOfDay=%.3f",
        channel, m_stage, color, colorC, brightness, dof, dofActive, gEnv->p3DEngine->GetTimeOfDay()->GetTime());
    float radial = 0, frost = 0, condensation = 0, rain = 0, blur = 0, grain = 0, focus = 0;
    gEnv->p3DEngine->GetPostEffectParam("FilterRadialBlurring_Amount", radial);
    gEnv->p3DEngine->GetPostEffectParam("ScreenFrost_Amount", frost);
    gEnv->p3DEngine->GetPostEffectParam("ScreenCondensation_Amount", condensation);
    gEnv->p3DEngine->GetPostEffectParam("RainDrops_Amount", rain);
    gEnv->p3DEngine->GetPostEffectParam("FilterBlurring_Amount", blur);
    gEnv->p3DEngine->GetPostEffectParam("FilterGrain_Amount", grain);
    gEnv->p3DEngine->GetPostEffectParam("Dof_User_FocusDistance", focus);
    const float shake = params ? RAD2DEG(2 * acos_tpl(min(1.0f, fabs_tpl(params->currentShakeQuat.w)))) : 0;
    CryLogAlways("[CrysisCoop] INTRO screen channel=%d stage=%d movieTime=%.3f radial=%.3f frost=%.3f condensation=%.3f rain=%.3f blur=%.3f grain=%.3f focus=%.3f shake=%.4f lights=%d planes=%d",
        channel, m_stage, m_lastMovieTime, radial, frost, condensation, rain, blur, grain, focus, shake,
        BurningEffects("citylights%d", 8), BurningEffects("Plane%d", 6));
    const char* const models[] = { "cine_1_caveDoor_aniObj", "cine_0_c17_aniObj", "C17_geom",
        "cine_1_aztec", "cine_1_prophet", "cine_1_jester", "cine_1_psycho", "cine_1_psycho_helmet", "cine_1_Fake_Player" };
    for (const char* name : models)
    {
        IEntity* entity = gEnv->pEntitySystem->FindEntityByName(name);
        if (!entity) { CryLogAlways("[CrysisCoop] INTRO model channel=%d stage=%d name=%s missing=1", channel, m_stage, name); continue; }
        int geometry = 0, drawing = 0;
        for (int slot = 0; slot < entity->GetSlotCount(); ++slot)
            if (entity->GetStatObj(slot) || entity->GetCharacter(slot))
            {
                ++geometry;
                if (entity->GetSlotFlags(slot) & ENTITY_SLOT_RENDER) ++drawing;
            }
        const Vec3 position = entity->GetWorldPos();
        AABB bounds;
        entity->GetWorldBounds(bounds);
        CryLogAlways("[CrysisCoop] INTRO model channel=%d stage=%d name=%s missing=0 hidden=%d geometry=%d drawing=%d frustum=%d pos=%.3f,%.3f,%.3f bounds=%.3f,%.3f,%.3f:%.3f,%.3f,%.3f parent=%u",
            channel, m_stage, name, entity->IsHidden() ? 1 : 0, geometry, drawing,
            renderCamera.IsAABBVisible_F(bounds) ? 1 : 0, position.x, position.y, position.z,
            bounds.min.x, bounds.min.y, bounds.min.z, bounds.max.x, bounds.max.y, bounds.max.z,
            entity->GetParent() ? entity->GetParent()->GetId() : 0);
    }
}

void CCoopIntro::ResetScreenEffects()
{
    for (const ScreenCurve& curve : ScreenCurves) gEnv->p3DEngine->SetPostEffectParam(curve.param, 0);
    for (const auto& setting : ScreenSettings) gEnv->p3DEngine->SetPostEffectParam(setting.param, setting.value);
    gEnv->p3DEngine->SetPostEffectParam("Dof_User_Active", 0);
    m_focusKey = -1;
}

void CCoopIntro::UpdateScreenEffects()
{
    if (!m_enabled || gEnv->bServer) return;
    // The source deletes the flyby's cloud banks once that scene is over.
    if (!m_flybyCloudsGone && m_loaded && (m_stage >= 2 || m_stage == -2))
    {
        m_flybyCloudsGone = true;
        IEntityClass* volumeClass = gEnv->pEntitySystem->GetClassRegistry()->FindClass("VolumeObject");
        IEntityClass* cloudClass = gEnv->pEntitySystem->GetClassRegistry()->FindClass("Cloud");
        int volumes = 0, clouds = 0;
        IEntityItPtr entities = gEnv->pEntitySystem->GetEntityIterator();
        while (!entities->IsEnd())
            if (IEntity* entity = entities->Next())
            {
                if (entity->GetClass() == cloudClass) ++clouds;
                if (entity->GetClass() != volumeClass) continue;
                entity->FreeSlot(0);
                ++volumes;
            }
        CryLogAlways("[CrysisCoop] INTRO sky stage=%d flybyVolumes=%d clouds=%d", m_stage, volumes, clouds);
    }
    const bool tail = m_stage == 3 && m_effectStage == 5;
    const int stage = tail ? 5 : m_stage;
    if (stage != m_effectStage)
    {
        ResetScreenEffects();
        m_effectStage = stage;
    }
    if (!MovieStage(stage)) return;
    const float clock = std::chrono::duration<float>(std::chrono::steady_clock::now() - m_started).count();
    const float time = tail ? SequenceLengths[5] + clock - m_completedAt :
        m_done ? SequenceLengths[stage] : m_active ? m_lastMovieTime : 0;
    if (tail && time >= ScreenTailEnd)
    {
        ResetScreenEffects();
        m_effectStage = 3;
        return;
    }
    for (const ScreenCurve& curve : ScreenCurves)
        if (curve.stage == stage) gEnv->p3DEngine->SetPostEffectParam(curve.param, CurveValue(curve, time));
    if (stage == 0)
    {
        SetDoorGlow(1, CurveValue(DoorGlow, time));
        SetDoorGlow(2, 0);
    }
    int focusKey = -1;
    for (const FocusKey& key : FocusKeys)
        if (key.stage == stage && time >= key.time) focusKey = int(&key - FocusKeys);
    if (focusKey != m_focusKey)
    {
        m_focusKey = focusKey;
        const bool focused = focusKey >= 0 && FocusKeys[focusKey].blur > 0;
        gEnv->p3DEngine->SetPostEffectParam("Dof_User_Active", focused ? 1.0f : 0.0f);
        if (focused)
        {
            gEnv->p3DEngine->SetPostEffectParam("Dof_User_FocusDistance", FocusKeys[focusKey].distance);
            gEnv->p3DEngine->SetPostEffectParam("Dof_User_FocusRange", FocusKeys[focusKey].range);
            gEnv->p3DEngine->SetPostEffectParam("Dof_User_BlurAmount", FocusKeys[focusKey].blur);
        }
    }
    const ShakeRamp* ramp = nullptr;
    for (const ShakeRamp& candidate : ShakeRamps)
        if (candidate.stage == stage && time >= candidate.start && time <= candidate.start + candidate.length) ramp = &candidate;
    IView* view = g_pGame->GetIGameFramework()->GetIViewSystem()->GetActiveView();
    if (ramp && m_active && view)
    {
        const float value = ramp->from + (ramp->to - ramp->from) * (time - ramp->start) / ramp->length;
        const float angle = DEG2RAD(value * ramp->angle);
        const float shift = value / ramp->shift;
        view->SetViewShake(Ang3(angle, angle, angle), Vec3(shift, shift, shift), 1, 1 / ramp->frequency, ramp->randomness, 24);
    }
}

void CCoopIntro::StopMovie()
{
    const bool wasActive = m_active || m_moviePaused;
    m_active = false;
    if (m_moviePaused)
    {
        gEnv->pMovieSystem->Resume();
        m_moviePaused = false;
    }
    m_preparing = false;
    m_warmFrames = 0;
    if (wasActive && MovieStage(m_stage) && m_sequences[m_stage])
        gEnv->pMovieSystem->StopSequence(m_sequences[m_stage]);
    if (m_handoff) gEnv->pMovieSystem->StopSequence(m_handoff);
    m_handoff = nullptr;
    m_playOnStart = false;
}

void CCoopIntro::UpdateFlightPath()
{
    if (!m_enabled || (m_stage != 4 && m_stage != 5) || m_flightPath.empty() || (m_stage == 4 && m_preparing)) return;
    float time = m_stage == 5 ? FlightEndTime : max(0.0f,
        (g_pGame->GetIGameFramework()->GetServerTime() - m_startsAt).GetSeconds());
    const float frame = gEnv->pTimer->GetFrameTime();
    // A client's estimate of the server clock wanders by tens of milliseconds
    // each frame; at falling speed that shakes everyone on the path. Run the
    // fall on the local clock and ease it onto the shared one.
    if (!gEnv->bServer && m_stage == 4 && fabsf(time - m_flightPathTime) < 0.25f)
    {
        const float local = m_flightPathTime + frame;
        time = local + (time - local) * min(1.0f, frame);
    }
    m_flightPathTime = time;
    Vec3 position = m_flightPath.back().position;
    for (size_t i = 1; i < m_flightPath.size(); ++i)
        if (time < m_flightPath[i].time)
        {
            const auto& from = m_flightPath[i - 1];
            const auto& to = m_flightPath[i];
            position = from.position + (to.position - from.position) *
                clamp_tpl((time - from.time) / (to.time - from.time), 0.0f, 1.0f);
            break;
        }
    if (IEntity* anchor = gEnv->pEntitySystem->FindEntityByName("cine_1_player_pos"))
    {
        Matrix34 transform = anchor->GetWorldTM();
        const Vec3 delta = position - transform.GetTranslation();
        transform.SetTranslation(position);
        anchor->SetWorldTM(transform);
        // Hands take their world position from the previous view update, a
        // full frame behind this fall; keep them in front of the moved view.
        CPlayer* player = gEnv->bServer ? nullptr : LocalPlayer();
        if (IItem* item = player && player->GetLinkedEntity() == anchor ? player->GetCurrentItem() : nullptr)
            item->GetEntity()->SetPos(item->GetEntity()->GetWorldPos() + delta);
        // The source graph aims the Scout at the local player the same way.
        IEntity* scout = gEnv->pEntitySystem->FindEntityByName("cine_1_scout_parent");
        if (scout && player && m_stage == 4) scout->SetPos(player->GetEntity()->GetWorldPos());
    }
}

void CCoopIntro::RememberFlightPlayers()
{
    IActorIteratorPtr actors = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
    while (IActor* actor = actors->Next())
    {
        if (!actor->IsPlayer() || actor->GetHealth() <= 0 || m_flightPlayers.count(actor->GetEntityId())) continue;
        CPlayer* player = static_cast<CPlayer*>(actor);
        // The cutscene before the jump leaves the weapon in the holster.
        IItem* holstered = player->GetHolsteredItem();
        m_flightPlayers[player->GetEntityId()] = { player->GetEntity()->GetWorldTM(),
            holstered ? holstered->GetEntityId() : player->GetCurrentItemId() };
        const Vec3 home = player->GetEntity()->GetWorldPos();
        CryLogAlways("[CrysisCoop] INTRO flight remembered server=%d channel=%u home=%.3f,%.3f,%.3f",
            gEnv->bServer ? 1 : 0, player->GetChannelId(), home.x, home.y, home.z);
    }
}

void CCoopIntro::UpdateFlight()
{
    if (m_stage != 4 || m_preparing) return;
    const float time = (g_pGame->GetIGameFramework()->GetServerTime() - m_startsAt).GetSeconds();
    if (time < 0 || (!gEnv->bServer && !m_active)) return;
    IEntity* anchor = gEnv->pEntitySystem->FindEntityByName("cine_1_player_pos");
    if (!anchor) { Fail("freefall anchor missing"); return; }
    RememberFlightPlayers();
    IActorIteratorPtr actors = g_pGame->GetIGameFramework()->GetIActorSystem()->CreateActorIterator();
    while (IActor* actor = actors->Next())
    {
        if (!actor->IsPlayer() || actor->GetHealth() <= 0) continue;
        CPlayer* player = static_cast<CPlayer*>(actor);
        if (m_flightLinked.insert(player->GetEntityId()).second)
        {
            player->LinkToEntity(anchor->GetId(), false);
            const float offset = (int(player->GetChannelId()) - 1) * 12.0f;
            static_cast<CCoopPlayer*>(player)->SetIntroFlightView();
            player->HolsterItem(false);
            IEntityClass* fists = gEnv->pEntitySystem->GetClassRegistry()->FindClass("Fists");
            const EntityId fistsId = player->GetInventory() && fists ? player->GetInventory()->GetItemByClass(fists) : 0;
            if (fistsId) g_pGame->GetIGameFramework()->GetIItemSystem()->SetActorItem(player, fistsId);
            CryLogAlways("[CrysisCoop] INTRO flight linked server=%d channel=%u anchor=%u offset=%.3f",
                gEnv->bServer ? 1 : 0, player->GetChannelId(), anchor->GetId(), offset);
        }
        // Network position updates for remote players still land on this child
        // entity and would throw it far from the shared path.
        player->GetEntity()->SetLocalTM(Matrix34::Create(Vec3(1, 1, 1), IDENTITY,
            Vec3((int(player->GetChannelId()) - 1) * 12.0f, 0, 0)));
        // Linking disables the native body offset; the rest of the body would
        // hang below the view. Other players keep their full falling model.
        player->Draw(!player->IsClient());
        // The slot flag leaves the character's master mesh, the legs, on screen.
        if (ICharacterInstance* body = player->GetEntity()->GetCharacter(0)) body->HideMaster(player->IsClient() ? 1 : 0);
        // The opening's source trigger forces the chute at 38 seconds.
        static_cast<CCoopPlayer*>(player)->SetIntroFreefall(time < 38 ? 1 : 2);
        if (m_test && player->IsClient() && time >= 10 && time < 12)
            if (IPlayerInput* input = player->GetPlayerInput())
                input->OnAction(g_pGame->Actions().rotateyaw, eAAM_OnHold, 0.3f);
        // Captures must show what the player sees looking straight down.
        if (m_test && player->IsClient() && time >= 20 && time < 30)
            static_cast<CCoopPlayer*>(player)->SetIntroFlightView(-85.0f);
        IEntity* scout = player->IsClient() ? gEnv->pEntitySystem->FindEntityByName("cine_1_Scout") : nullptr;
        // Captures must show the Scout's approach; the view stays free in play.
        if (m_test && scout && time >= 30)
            static_cast<CCoopPlayer*>(player)->SetIntroFlightLook(scout->GetWorldPos() - player->GetEntity()->GetWorldPos());
        if (time >= m_nextFlightSample && !CoopMode::QuietLog())
        {
            if (scout)
            {
                ICharacterInstance* model = scout->GetCharacter(0);
                ISkeletonAnim* skeleton = model ? model->GetISkeletonAnim() : nullptr;
                const bool animated = skeleton && skeleton->GetNumAnimsInFIFO(0) > 0;
                CAnimation* motion = animated ? &skeleton->GetAnimFromFIFO(0, 0) : nullptr;
                const char* anim = motion ? model->GetIAnimationSet()->GetNameByAnimID(motion->m_LMG0.m_nAnimID[0]) : "";
                CryLogAlways("[CrysisCoop] INTRO flight scout channel=%u time=%.3f hidden=%d distance=%.3f anim=%s animTime=%.3f",
                    player->GetChannelId(), time, scout->IsHidden() ? 1 : 0, scout->GetWorldPos().GetDistance(player->GetEntity()->GetWorldPos()),
                    anim ? anim : "", motion ? motion->m_fAnimTime : -1.0f);
            }
            const Vec3 pos = player->GetEntity()->GetWorldPos();
            const Vec3 path = anchor->GetWorldPos();
            const Vec3 view = player->GetViewRotation().GetColumn1();
            const Vec3 eye = player->IsClient() ? gEnv->pSystem->GetViewCamera().GetPosition() :
                pos + player->GetBaseQuat() * player->GetStanceViewOffset(player->GetStance());
            IItem* item = player->GetCurrentItem();
            if (CItem* hands = player->IsClient() ? static_cast<CItem*>(item) : nullptr)
            {
                const Vec3 handPos = hands->GetEntity()->GetWorldPos();
                ICharacterInstance* handModel = hands->GetEntity()->GetCharacter(CItem::eIGS_FirstPerson);
                const float handGap = handPos.GetDistance(gEnv->pSystem->GetViewCamera().GetPosition());
                CryLogAlways("[CrysisCoop] INTRO flight hands channel=%u fp=%d viewmode=%d hidden=%d slot=%u model=%d third=%d pos=%.3f,%.3f,%.3f cameraGap=%.3f",
                    player->GetChannelId(), hands->GetStats().fp ? 1 : 0, hands->GetStats().viewmode, hands->GetEntity()->IsHidden() ? 1 : 0,
                    hands->GetEntity()->GetSlotFlags(CItem::eIGS_FirstPerson), handModel ? 1 : 0,
                    player->IsThirdPerson() ? 1 : 0, handPos.x, handPos.y, handPos.z, handGap);
                IAttachment* arms = handModel ? handModel->GetIAttachmentManager()->GetInterfaceByName(ITEM_ARMS_ATTACHMENT_NAME) : nullptr;
                const int anims = handModel ? handModel->GetISkeletonAnim()->GetNumAnimsInFIFO(0) : 0;
                const char* anim = anims > 0 ? handModel->GetIAnimationSet()->GetNameByAnimID(handModel->GetISkeletonAnim()->GetAnimFromFIFO(0, 0).m_LMG0.m_nAnimID[0]) : "";
                const Vec3 slotPos = hands->GetEntity()->GetSlotWorldTM(CItem::eIGS_FirstPerson).GetTranslation();
                const AABB box = handModel ? handModel->GetAABB() : AABB(Vec3(ZERO), Vec3(ZERO));
                CryLogAlways("[CrysisCoop] INTRO flight armsdiag channel=%u selected=%d file=%s arms=%d bound=%d attHidden=%d fpArms=%d flags=%u anims=%d anim=%s slotGap=%.3f renderGap=%.3f box=%.2f,%.2f,%.2f:%.2f,%.2f,%.2f",
                    player->GetChannelId(), hands->IsSelected() ? 1 : 0, handModel ? handModel->GetFilePath() : "", arms ? 1 : 0,
                    arms && arms->GetIAttachmentObject() ? 1 : 0, arms ? int(arms->IsAttachmentHidden()) : -1, player->GetFPArms(0) ? 1 : 0,
                    handModel ? handModel->GetFlags() : 0, anims, anim ? anim : "", slotPos.GetDistance(gEnv->pSystem->GetViewCamera().GetPosition()),
                    slotPos.GetDistance(gEnv->pRenderer->GetCamera().GetPosition()), box.min.x, box.min.y, box.min.z, box.max.x, box.max.y, box.max.z);
            }
            CryLogAlways("[CrysisCoop] INTRO flight sample server=%d channel=%u time=%.3f freefall=%d linked=%u pos=%.3f,%.3f,%.3f path=%.3f,%.3f,%.3f view=%.3f,%.3f,%.3f health=%d fists=%d eye=%.3f,%.3f,%.3f",
                gEnv->bServer ? 1 : 0, player->GetChannelId(), m_flightPathTime, int(player->GetActorStats()->inFreefall.Value()),
                player->GetLinkedEntity() ? player->GetLinkedEntity()->GetId() : 0,
                pos.x, pos.y, pos.z, path.x, path.y, path.z, view.x, view.y, view.z, player->GetHealth(),
                item && strcmp(item->GetEntity()->GetClass()->GetName(), "Fists") == 0 ? 1 : 0, eye.x, eye.y, eye.z);
        }
    }
    if (time >= m_nextFlightSample) m_nextFlightSample = time + 1;
}

void CCoopIntro::LearnStart()
{
    // A menu client learns the chosen start from the server.
    if (!gEnv->bServer && !m_hasStart && g_pGame->GetSynchedStorage())
    {
        auto* storage = g_pGame->GetSynchedStorage();
        m_hasStart = storage->GetGlobalValue(CoopStartKeys[0], m_start.x) &&
            storage->GetGlobalValue(CoopStartKeys[1], m_start.y) && storage->GetGlobalValue(CoopStartKeys[2], m_start.z);
    }
}

void CCoopIntro::RestoreFlight()
{
    LearnStart();
    // The source beams the player under the water the last scene ended in, and
    // play goes on from there.
    IEntity* landing = gEnv->pEntitySystem->FindEntityByName("cine_1_Player_endPoint_beach");
    for (const auto& entry : m_flightPlayers)
    {
        CPlayer* player = static_cast<CPlayer*>(g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(entry.first));
        if (!player) continue;
        Matrix34 transform = entry.second.transform;
        if (m_hasStart)
            transform = Matrix34::Create(Vec3(1, 1, 1), Quat(IDENTITY),
                m_start + Vec3((int(player->GetChannelId()) - 1) * 3.0f, 0, 0.5f));
        else if (landing)
            transform = Matrix34::Create(Vec3(1, 1, 1), Quat::CreateRotationZ(Ang3(landing->GetWorldRotation()).z),
                landing->GetWorldPos() + Vec3((int(player->GetChannelId()) - 1) * 3.0f, 0, 0));
        player->LinkToEntity(0, true);
        player->Draw(true);
        if (ICharacterInstance* body = player->GetEntity()->GetCharacter(0)) body->HideMaster(0);
        static_cast<CCoopPlayer*>(player)->SetIntroFreefall(0);
        SPlayerStats* stats = static_cast<SPlayerStats*>(player->GetActorStats());
        stats->fallSpeed = stats->inAir = 0;
        stats->velocity = stats->velocityUnconstrained = Vec3(ZERO);
        if (IPhysicalEntity* physics = player->GetEntity()->GetPhysics())
        {
            pe_action_set_velocity stop;
            stop.v = Vec3(ZERO);
            physics->Action(&stop);
        }
        if (gEnv->bServer || player->IsClient())
        {
            player->GetEntity()->SetWorldTM(transform);
            player->SetViewRotation(Quat(transform));
            m_flightSettling[entry.first] = transform;
            m_flightSettleTime = 2;
        }
        // The player comes down empty-handed into the water, as in the source; the
        // weapon the fall put away comes back on land (UpdateLandingItem). A chosen
        // start is on land already.
        IEntityClass* fists = gEnv->pEntitySystem->GetClassRegistry()->FindClass("Fists");
        const EntityId bare = fists && player->GetInventory() ? player->GetInventory()->GetItemByClass(fists) : 0;
        const EntityId held = m_hasStart || !bare ? entry.second.item : bare;
        if (held) g_pGame->GetIGameFramework()->GetIItemSystem()->SetActorItem(player, held);
        if (entry.second.item && player->IsClient())
        {
            m_landingItem = entry.second.item;
            m_landingWet = false;
            m_landingAt = gEnv->pTimer->GetCurrTime();
        }
        if (gEnv->bServer && Rules())
            Rules()->MovePlayer(player, transform.GetTranslation(), Ang3(Quat(transform)));
        IItem* item = g_pGame->GetIGameFramework()->GetIItemSystem()->GetItem(entry.second.item);
        CryLogAlways("[CrysisCoop] INTRO flight restored server=%d channel=%u linked=%u freefall=%d health=%d landing=%.3f,%.3f,%.3f item=%s",
            gEnv->bServer ? 1 : 0, player->GetChannelId(), player->GetLinkedEntity() ? player->GetLinkedEntity()->GetId() : 0,
            int(player->GetActorStats()->inFreefall.Value()), player->GetHealth(),
            transform.m03, transform.m13, transform.m23, item ? item->GetEntity()->GetClass()->GetName() : "");
    }
    m_flightPlayers.clear();
    m_flightLinked.clear();
}

void CCoopIntro::SettleFlight(float frameTime)
{
    if (m_flightSettling.empty()) return;
    // The collider returns a few frames after detaching, and its physics step
    // can restore the mid-air position over the single beach transform above.
    for (const auto& entry : m_flightSettling)
    {
        CPlayer* player = static_cast<CPlayer*>(g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(entry.first));
        if (!player) continue;
        SPlayerStats* stats = static_cast<SPlayerStats*>(player->GetActorStats());
        stats->fallSpeed = stats->inAir = stats->downwardsImpactVelocity = 0;
        const Vec3 home = entry.second.GetTranslation();
        if (player->GetEntity()->GetWorldPos().GetDistance(home) < 20) continue;
        player->GetEntity()->SetWorldTM(entry.second);
        if (IPhysicalEntity* physics = player->GetEntity()->GetPhysics())
        {
            pe_params_pos position;
            position.pos = home;
            physics->SetParams(&position);
            pe_action_set_velocity stop;
            stop.v = Vec3(ZERO);
            physics->Action(&stop);
        }
        if (gEnv->bServer && Rules())
            Rules()->MovePlayer(player, home, Ang3(Quat(entry.second)));
        CryLogAlways("[CrysisCoop] INTRO flight settled server=%d channel=%u home=%.3f,%.3f,%.3f",
            gEnv->bServer ? 1 : 0, player->GetChannelId(), home.x, home.y, home.z);
    }
    m_flightSettleTime -= frameTime;
    if (m_flightSettleTime <= 0) m_flightSettling.clear();
}

void CCoopIntro::UpdateLandingItem()
{
    CPlayer* player = LocalPlayer();
    if (!m_landingItem || !player || player->GetHealth() <= 0) return;
    // As on the source's beach: the weapon the fall put away comes back once the
    // player has swum out of the water, or after a while to one who never was in it.
    const SPlayerStats* stats = static_cast<const SPlayerStats*>(player->GetActorStats());
    if (stats->inWaterTimer > 0) m_landingWet = true;
    const bool ashore = m_landingWet ? stats->inWaterTimer < -1.0f && player->GetStance() != STANCE_SWIM :
        m_hasStart || gEnv->pTimer->GetCurrTime() - m_landingAt > 10;
    if (!ashore) return;
    if (player->GetCurrentItemId() == m_landingItem)
    {
        CryLogAlways("[CrysisCoop] INTRO landing armed channel=%u item=%s", player->GetChannelId(),
            player->GetCurrentItem()->GetEntity()->GetClass()->GetName());
        m_landingItem = 0;
    }
    else player->SelectItem(m_landingItem, false);
}

void CCoopIntro::Restore()
{
    StopMovie();
    RestoreFlight();
    if (gEnv->bServer) return;
    static_cast<CCoopGame*>(g_pGame)->SceneSounds().StopAll("opening-restored");
    // The movie user's normal EndCutScene restores the view and HUD. Explicit
    // filter cleanup also covers a failed load before a scene could start.
    g_pGameActions->FilterCutscene()->Enable(false);
    g_pGameActions->FilterCutsceneNoPlayer()->Enable(false);
    g_pGameActions->FilterInVehicleSuitMenu()->Enable(false);
    g_pGameActions->FilterNoGrenades()->Enable(false);
    g_pGameActions->FilterNoMove()->Enable(false);
    m_controlsLocked = false;
    if (m_hud)
    {
        // The hit left the HUD broken. It stays dark until Prophet's remote reboot on
        // the beach, which the source graph plays through Coop:HudControl. A chosen
        // start skips the beach, and the server skips the splash that breaks the suit.
        LearnStart();
        m_hud->Show(m_hasStart || m_hudCue <= CueBreak);
        m_hudCue = 0;
    }
    CPlayer* player = LocalPlayer();
    if (player && player->GetSpectatorMode() == CActor::eASM_Cutscene)
    {
        static_cast<SPlayerStats*>(player->GetActorStats())->spectatorMode = CActor::eASM_None;
        player->Draw(true);
        player->HolsterItem(false);
    }
    auto* views = g_pGame->GetIGameFramework()->GetIViewSystem();
    IView* playerView = player ? views->GetViewByEntityId(player->GetEntityId()) : nullptr;
    CryLogAlways("[CrysisCoop] INTRO restored channel=%u cutscene=%d spectator=%d filters=%d health=%d view=%u playerView=%u",
        player ? player->GetChannelId() : 0, views->IsPlayingCutScene() ? 1 : 0,
        player ? int(player->GetSpectatorMode()) : -1, EnabledFilters(), player ? player->GetHealth() : 0,
        views->GetActiveViewId(), playerView ? views->GetViewId(playerView) : 0);
}

// What the opening's scenes hide and show, the server does too, for the team
// and for anyone who joins later. A scene skipped, cut short or never reached
// leaves the world as its last frame does: the plane gone, the squad landed.
void CCoopIntro::FinishScenes()
{
    m_sceneEvents.Finish();
    for (int stage : { 0, 1, 2, 4, 5 })
    {
        if (!m_sceneData[stage] || m_sceneAdded[stage]) continue;
        m_sceneAdded[stage] = true;
        m_sceneEvents.Add(m_sceneData[stage], 0, false);
        m_sceneEvents.Finish();
    }
}

void CCoopIntro::Fail(const char* reason, bool notify)
{
    if (m_stage == -2 || m_stage == 3) return;
    if (gEnv->bServer && Rules()) Rules()->EndCutscene(m_skipVoteId);
    if (gEnv->bServer) FinishScenes();
    CryLogAlways("[CrysisCoop] INTRO failed server=%d stage=%d reason=%s", gEnv->bServer ? 1 : 0, m_stage, reason);
    const int failedStage = m_stage;
    Restore();
    if (!gEnv->bServer) ResetScreenEffects();
    m_stage = -2;
    m_completedAt = std::chrono::duration<float>(std::chrono::steady_clock::now() - m_started).count();
    if (notify)
    {
        if (gEnv->bServer) SendState(-2, CTimeValue());
        else if (CCoopRules* rules = Rules()) rules->SendIntroAck(failedStage, 2);
    }
}

void CCoopIntro::Update(CCoopGame& game)
{
    if (!m_enabled || m_quit) return;
    if (gEnv->bClient && m_loaded && game.GetHUD())
    {
        if (m_hud != game.GetHUD())
        {
            CryLogAlways("[CrysisCoop] INTRO fade registered hud=%p", game.GetHUD());
            // Every launch has a fresh profile, whose default leaves subtitles off.
            ICVar* subtitles = gEnv->pConsole->GetCVar("hud_subtitles");
            if (subtitles && !subtitles->GetIVal()) subtitles->Set(1);
            // The source graphs hide the HUD from their Start nodes.
            if (BlocksGameplay()) game.GetHUD()->Show(false);
        }
        m_hud = game.GetHUD();
        m_hud->RegisterHUDObject(this);
    }
    auto* framework = game.GetIGameFramework();
    const float now = std::chrono::duration<float>(std::chrono::steady_clock::now() - m_started).count();
    // A real player may wait for the other one for as long as they like.
    if (m_stage == -1 && !m_test) m_waited = now;
    if (m_reconnectAt >= 0 && now >= m_reconnectAt)
    {
        string command;
        command.Format("connect 127.0.0.1 %d", m_reconnectPort);
        CryLogAlways("[CrysisCoop] INTRO test reconnect requested");
        framework->ExecuteCommandNextFrame(command.c_str());
        m_reconnectAt = -1;
    }
    CPlayer* player = LocalPlayer();
    if (m_handoff && !gEnv->pMovieSystem->IsPlaying(m_handoff)) m_handoff = nullptr;
    if (BlocksGameplay() && m_loaded && Rules())
    {
        if (gEnv->bServer)
        {
            m_sceneEvents.Update(framework->GetServerTime().GetSeconds());
            for (int channel : m_readyChannels)
                if (!framework->GetNetChannel(channel)) { Fail("ready player disconnected"); break; }
            for (int channel : m_catchUpChannels)
                if (!framework->GetNetChannel(channel)) { Fail("ready player disconnected"); break; }
            if (!BlocksGameplay()) return;
            if (m_hasStart && !m_startShared && g_pGame->GetServerSynchedStorage())
            {
                for (int axis = 0; axis < 3; ++axis)
                    g_pGame->GetServerSynchedStorage()->SetGlobalValue(CoopStartKeys[axis], m_start[axis]);
                m_startShared = true;
            }
            if (Rules()->CutsceneSkipped(m_skipVoteId) || (m_hasStart && m_skipVoteId))
            {
                CryLogAlways("[CrysisCoop] INTRO skipped server=1 stage=%d", m_stage);
                RememberFlightPlayers();
                RestoreFlight();
                // Only the server's successful vote may bypass normal movie-end ACKs.
                for (int channel : m_readyChannels) Rules()->SendIntroState(3, CTimeValue(), channel, false, true);
                for (int channel : m_catchUpChannels) Rules()->SendIntroState(3, CTimeValue(), channel, true, true);
                Schedule(3);
                return;
            }
            // The opening starts with every connected player, once each is ready
            // and has spawned. The lobby lets one to four players start it; scripted
            // runs without a lobby wait for two.
            const size_t minimum = Rules()->Lobby().Started() ? 1 : 2;
            bool everyoneReady = !m_readyChannels.empty() && m_readyChannels.size() >= minimum;
            for (int channel : Rules()->Channels())
                if (framework->GetNetChannel(channel) && !m_readyChannels.count(channel)) everyoneReady = false;
            if (m_stage == -1 && everyoneReady && !Rules()->Lobby().Waiting())
            {
                bool spawned = true;
                for (int channel : m_readyChannels)
                {
                    CActor* actor = Rules()->GetActorByChannelId(channel);
                    spawned = spawned && actor && actor->IsPlayer() && actor->GetHealth() > 0 && !actor->GetSpectatorMode();
                }
                if (spawned) Prepare(0);
                else if (!m_waitingSpawn)
                {
                    m_waitingSpawn = true;
                    CryLogAlways("[CrysisCoop] INTRO waiting for server player spawn ready=%u", unsigned(m_readyChannels.size()));
                }
            }
            if (m_stage == -1 && now - m_waited > 120) Fail("waiting for two ready clients timed out");
            if (m_preparing && (framework->GetServerTime() - m_startsAt).GetSeconds() > 30)
                Fail("sequence preparation timed out");
            if (!m_preparing && MovieStage(m_stage) &&
                (framework->GetServerTime() - m_startsAt).GetSeconds() > SequenceLengths[m_stage] + 30)
                Fail("sequence completion timed out");
        }
        else if (m_inGame && !m_ready && player && player->GetHealth() > 0 && !player->GetSpectatorMode())
        {
            bool bound = true;
            for (IAnimSequence* sequence : m_sequences)
                for (int i = 0; sequence && i < sequence->GetNodeCount(); ++i)
                {
                    IAnimNode* node = sequence->GetNode(i);
                    EntityGUID* guid = node->GetEntityGuid();
                    if (guid && *guid && (!gEnv->pEntitySystem->FindEntityByGuid(*guid) || !node->GetEntity()))
                    {
                        CryLogAlways("[CrysisCoop] INTRO missing binding node=%s", node->GetName());
                        bound = false;
                    }
                }
            if (!bound) { Fail("opening entity GUID not loaded"); return; }
            m_ready = true;
            CryLogAlways("[CrysisCoop] INTRO ready server=0 channel=%u sequences=5", player->GetChannelId());
        }
        if (!gEnv->bServer && m_inGame && m_ready && player)
        {
            // The HUD releases this filter between sequences. Keep ordinary
            // input locked throughout the opening, including the ready wait.
            const bool falling = m_stage == 4 && m_active;
            g_pGameActions->FilterCutsceneNoPlayer()->Enable(!falling);
            g_pGameActions->FilterNoMove()->Enable(falling);
            g_pGameActions->FilterCutscene()->Enable(falling);
            if (!m_controlsLocked)
            {
                if (IPlayerInput* input = player->GetPlayerInput()) input->Reset();
                m_controlsLocked = true;
            }
            if (!m_readyAcknowledged && now >= m_nextReadySend)
            {
                m_nextReadySend = now + 1;
                Rules()->SendIntroAck(-1, 0);
                CryLogAlways("[CrysisCoop] INTRO ready sent channel=%u", player->GetChannelId());
            }
        }
        if (!gEnv->bServer && m_warmFrames > 0 && --m_warmFrames == 0) FinishPreparation();
        if (!gEnv->bServer && m_ready && !m_preparing && MovieStage(m_stage) && !m_done)
        {
            float expected = (framework->GetServerTime() - m_startsAt).GetSeconds() - m_movieHold;
            bool clockCorrected = false;
            if (!m_active && expected >= 0)
            {
                m_active = true;
                m_movieHold = 0;
                if (m_playOnStart)
                {
                    m_playOnStart = false;
                    gEnv->pMovieSystem->PlaySequence(m_sequences[m_stage], true);
                    // The view is already on screen; nothing here fades in.
                    if (m_handoff) m_flightViewAt = 0;
                }
                else
                {
                    if (!m_moviePaused) { Fail("prepared movie is no longer playing"); return; }
                    gEnv->pMovieSystem->Resume();
                    m_moviePaused = false;
                }
                if (!gEnv->pMovieSystem->IsPlaying(m_sequences[m_stage]))
                { Fail("prepared movie is no longer playing"); return; }
                // PlaySequence and its time-zero setup already ran during
                // preparation; this step only releases the shared start.
                if (expected > 0.25f)
                {
                    gEnv->pMovieSystem->SetPlayingTime(m_sequences[m_stage], min(expected, m_sequences[m_stage]->GetTimeRange().end - 0.01f));
                    // TrackView updates the entity, active view and rendered
                    // camera on successive ticks. Cover the join transition
                    // until the renderer has consumed the sought camera.
                    m_presentAt = now + 0.25f;
                    m_nextSample = m_presentAt;
                    // As with later corrections, the sought camera/entities
                    // are evaluated on TrackView's next tick.
                    clockCorrected = true;
                }
                m_lastMovieTime = gEnv->pMovieSystem->GetPlayingTime(m_sequences[m_stage]);
                CryLogAlways("[CrysisCoop] INTRO begin channel=%u stage=%d name=%s start=%.3f serverTime=%.3f movieTime=%.3f",
                    player->GetChannelId(), m_stage, SequenceNames[m_stage], m_startsAt.GetSeconds(),
                    framework->GetServerTime().GetSeconds(), m_lastMovieTime);
                if (m_stage == 0) Rules()->SaveSceneScreen("Island_opening");
            }
            if (m_active)
            {
                m_lastMovieTime = gEnv->pMovieSystem->GetPlayingTime(m_sequences[m_stage]);
                // -coop_introleadtest: the jump scene runs ahead of the clock as Psycho starts to run.
                if (m_stage == 2 && !m_leadTested && m_lastMovieTime >= 50 &&
                    gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_introleadtest"))
                {
                    m_leadTested = true;
                    gEnv->pMovieSystem->SetPlayingTime(m_sequences[2], m_lastMovieTime + 0.6f);
                    CryLogAlways("[CrysisCoop] INTRO lead test channel=%u stage=2 movieTime=%.3f lead=0.6", player->GetChannelId(), m_lastMovieTime);
                    m_lastMovieTime += 0.6f;
                }
                if (m_stage == 2 && min(m_lastMovieTime, expected) >= JumpHandoffTime && gEnv->pMovieSystem->IsPlaying(m_sequences[2]))
                {
                    m_handoff = m_sequences[2];
                    FinishStage();
                    return;
                }
                // Both clients freeze for seconds as this scene opens. Hold its
                // timeline: a seek would skip the impact it exists to show. The
                // shared end barrier keeps the clients together.
                if (m_stage == 5 && fabs_tpl(expected - m_lastMovieTime) > 0.30f)
                {
                    m_movieHold += expected - m_lastMovieTime;
                    CryLogAlways("[CrysisCoop] INTRO clock hold channel=%u stage=%d movieTime=%.3f held=%.3f",
                        player->GetChannelId(), m_stage, m_lastMovieTime, expected - m_lastMovieTime);
                    expected = m_lastMovieTime;
                }
                // Ride out server clock jitter: every seek is a visible jump of the
                // camera and the squad. A movie that falls behind (a stall) rejoins
                // the shared clock. One that runs a little ahead (the client's clock
                // drifts from the server's by up to about 1%) is left to run: a seek
                // back would replay its last moments, and the next stage starts on
                // the shared clock again.
                const float lead = m_lastMovieTime - expected;
                if (lead < -0.30f || lead > MovieLeadLimit)
                {
                    // GPU/material warmup can stall wall time while movie time
                    // advances by a clamped frame. Rejoin the server timeline.
                    const float measured = m_lastMovieTime;
                    const float target = clamp_tpl(expected, 0.0f, m_sequences[m_stage]->GetTimeRange().end - 0.01f);
                    const bool applied = gEnv->pMovieSystem->SetPlayingTime(m_sequences[m_stage], target);
                    m_lastMovieTime = gEnv->pMovieSystem->GetPlayingTime(m_sequences[m_stage]);
                    const bool verified = std::isfinite(m_lastMovieTime) && fabs_tpl(m_lastMovieTime - target) <= 0.05f;
                    CryLogAlways("[CrysisCoop] INTRO clock correction channel=%u stage=%d measured=%.3f expected=%.3f target=%.3f applied=%d actual=%.3f verified=%d",
                        player->GetChannelId(), m_stage, measured, expected, target, applied ? 1 : 0, m_lastMovieTime, verified ? 1 : 0);
                    if (!verified) { Fail("movie clock correction failed"); return; }
                    // Native TrackView evaluates the sought transforms on its
                    // next tick; do not capture the old pose as the new time.
                    clockCorrected = true;
                }
                else if (lead > 0.05f && m_stage != 5)
                {
                    // A seek back by the whole lead moves the whole squad back at once.
                    // Each frame gives back a little of it instead, between the keys.
                    const float target = m_lastMovieTime - min(lead, gEnv->pTimer->GetFrameTime() * MovieSlowdown);
                    // SetPlayingTime reports false even when it applied the time.
                    if (!DiscreteKeyBetween(m_sequences[m_stage], target, m_lastMovieTime))
                    {
                        gEnv->pMovieSystem->SetPlayingTime(m_sequences[m_stage], target);
                        m_slowedTime += m_lastMovieTime - target;
                        m_lastMovieTime = target;
                    }
                }
            }
            if (m_active && !clockCorrected && !m_handoff && now >= m_nextSample)
            {
                m_nextSample = now + (m_stage == 5 || (m_leadTested && m_stage == 2 && m_lastMovieTime < 58) ? 0.25f : 1.0f);
                if (!CoopMode::QuietLog())
                {
                    CryLogAlways("[CrysisCoop] INTRO sample channel=%u stage=%d movieTime=%.3f expected=%.3f cutscene=%d camera=%u",
                        player->GetChannelId(), m_stage, m_lastMovieTime, expected,
                        framework->GetIViewSystem()->IsPlayingCutScene() ? 1 : 0,
                        gEnv->pMovieSystem->GetCameraParams().cameraEntityId);
                    LogPresentation(player->GetChannelId());
                }
                Capture(player->GetChannelId(), m_lastMovieTime);
            }
        }
    }
    UpdateHud();
    // A cutscene's spectator gets no player update of its own to run these from.
    UpdateScreenEffects();
    UpdateFlight();
    SettleFlight(gEnv->pTimer->GetFrameTime());
    UpdateLandingItem();
    if (BlocksGameplay() && now - m_waited > 424) Fail("opening watchdog timed out");
    if ((m_stage == 3 || m_stage == -2) && !gEnv->bServer && player && m_nextRestoreCapture > 0 && now - m_completedAt >= m_nextRestoreCapture)
    {
        const bool scene = SceneProbe();
        if (m_nextRestoreCapture == 1 || scene) LogPresentation(player->GetChannelId());
        Capture(player->GetChannelId(), 0);
        // Later frames show the HUD's reboot.
        m_nextRestoreCapture = m_nextRestoreCapture < (m_landingProbe ? ProbeSwimTime + (ChaseProbe() ? 260 : scene ? 150 : gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_jesterprobe") ? 90 : 20) : m_hasStart ? (gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_revivetest") ? 130 : gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_wipetest") ? 75 : 40) : 7) ? m_nextRestoreCapture + (scene || m_hasStart ? 1 : 2) : 0;
    }
    // -coop_chaseprobe: once the boat scene has played, the team follows the scout stop by stop.
    if (gEnv->bServer && m_stage == 3 && ChaseProbe() && now >= m_nextChaseMove &&
        m_chaseStep < int(sizeof(ChaseStops) / sizeof(ChaseStops[0])) - 1)
    {
        IGameTokenSystem* tokens = framework->GetIGameTokenSystem();
        IGameToken* played = tokens ? tokens->FindToken("Cinematics.Island.cine_6_done") : nullptr;
        m_nextChaseMove = now + 1;
        if (played && !strcmp(played->GetValueAsString(), "true"))
        {
            // The team leaves after the scene's own dialog; each trigger's graph then gets its time.
            ++m_chaseStep;
            m_nextChaseMove = now + (m_chaseStep < 0 ? 10 : 15);
            IActorIteratorPtr chasers = framework->GetIActorSystem()->CreateActorIterator();
            while (IActor* actor = m_chaseStep >= 0 ? chasers->Next() : nullptr)
                if (actor->IsPlayer() && actor->GetHealth() > 0)
                {
                    const Vec2 stop = ChaseStops[m_chaseStep];
                    const float x = stop.x + (int(actor->GetChannelId()) - 1) * 3.0f;
                    const Vec3 position(x, stop.y, gEnv->p3DEngine->GetTerrainElevation(x, stop.y) + 0.3f);
                    Rules()->MovePlayer(static_cast<CActor*>(actor), position, Ang3(0, 0, gf_PI / 2));
                    CryLogAlways("[CrysisCoop] INTRO probe chase step=%d channel=%u pos=%.3f,%.3f,%.3f health=%d",
                        m_chaseStep, actor->GetChannelId(), position.x, position.y, position.z, actor->GetHealth());
                }
        }
    }
    // -coop_dataprobe: the outpost's soldiers fall, then each player stands at one side of the
    // laptop, so that one of them faces its screen, and uses it like a player does.
    if (DataProbe() && m_stage == 3 && m_completedAt >= 0 && now - m_completedAt >= ProbeSwimTime + 6)
    {
        IEntity* laptop = gEnv->pEntitySystem->FindEntityByName(DataLaptop);
        if (gEnv->bServer && laptop && !m_dataPlaced)
        {
            m_dataPlaced = true;
            IActorIteratorPtr actors = framework->GetIActorSystem()->CreateActorIterator();
            while (IActor* actor = actors->Next())
            {
                if (actor->GetHealth() <= 0) continue;
                if (!actor->IsPlayer())
                {
                    if (strncmp(actor->GetEntity()->GetName(), "Outpost", 7)) continue;
                    HitInfo hit;
                    hit.targetId = actor->GetEntityId();
                    hit.damage = 10000;
                    hit.type = Rules()->GetHitTypeId("bullet");
                    hit.dir = Vec3(0, 0, -1);
                    hit.pos = actor->GetEntity()->GetWorldPos();
                    Rules()->ServerHit(hit);
                    continue;
                }
                const float side = actor->GetChannelId() == 1 ? 1.0f : -1.0f;
                const Vec3 position = laptop->GetWorldPos() + laptop->GetWorldRotation() * Vec3(0, side * 1.1f, 0) + Vec3(0, 0, -0.8f);
                Rules()->MovePlayer(static_cast<CActor*>(actor), position, Ang3(0, 0, 0));
                CryLogAlways("[CrysisCoop] INTRO probe data channel=%u pos=%.3f,%.3f,%.3f", actor->GetChannelId(), position.x, position.y, position.z);
            }
        }
        // The client looks at the screen and presses use while its interactor offers the laptop.
        IPlayerInput* input = player ? player->GetPlayerInput() : nullptr;
        if (!gEnv->bServer && input && laptop && now >= m_nextUseTry && m_useTries < 8 &&
            player->GetEntity()->GetWorldPos().GetDistance(laptop->GetWorldPos()) < 3)
        {
            m_nextUseTry = now + 3;
            AABB bounds;
            laptop->GetWorldBounds(bounds);
            const Vec3 eye = player->GetEntity()->GetWorldPos() + Vec3(0, 0, 1.6f);
            player->SetViewRotation(Quat::CreateRotationVDir((bounds.GetCenter() - eye).GetNormalized()));
            ScriptHandle offered;
            IScriptTable* script = player->GetEntity()->GetScriptTable();
            const bool over = script && script->GetValue("OnUseEntityId", offered) && EntityId(offered.n) == laptop->GetId();
            ++m_useTries;
            CryLogAlways("[CrysisCoop] INTRO test use channel=%u try=%d offered=%d", player->GetChannelId(), m_useTries, over ? 1 : 0);
            if (over)
            {
                input->OnAction(game.Actions().use, eAAM_OnPress, 1);
                input->OnAction(game.Actions().use, eAAM_OnRelease, 0);
            }
        }
    }
    // -coop_suitprobe: after the swim each client cloaks, then returns to armor, and every
    // process logs both suits, so the owner's choice can be compared with the copies.
    if (SuitProbe() && m_stage == 3 && m_completedAt >= 0 && now - m_completedAt >= ProbeSwimTime + 6 &&
        m_suitProbeStep < 8 && now >= m_nextSuitProbe)
    {
        CPlayer* local = gEnv->bServer ? nullptr : LocalPlayer();
        IPlayerInput* input = local && local->GetHealth() > 0 ? local->GetPlayerInput() : nullptr;
        if (input && (m_suitProbeStep == 0 || m_suitProbeStep == 4))
        {
            input->OnAction(m_suitProbeStep ? game.Actions().defensemode : game.Actions().suitcloak, eAAM_OnPress, 1);
            input->OnAction(m_suitProbeStep ? game.Actions().defensemode : game.Actions().suitcloak, eAAM_OnRelease, 0);
        }
        IActorIteratorPtr suits = framework->GetIActorSystem()->CreateActorIterator();
        while (IActor* actor = suits->Next())
            if (actor->IsPlayer())
                if (CNanoSuit* suit = static_cast<CPlayer*>(actor)->GetNanoSuit())
                    CryLogAlways("[CrysisCoop] INTRO probe suit step=%d channel=%u local=%d mode=%d cloak=%d energy=%.1f",
                        m_suitProbeStep, actor->GetChannelId(), actor->IsClient() ? 1 : 0, int(suit->GetMode()),
                        suit->GetCloak()->IsActive() ? 1 : 0, suit->GetSuitEnergy());
        ++m_suitProbeStep;
        m_nextSuitProbe = now + 1.5f;
    }
    // -coop_jesterprobe: the shore, the rendezvous, then the Jester_joins area, as the route goes.
    if (m_jesterProbeAt >= 0 && m_jesterStep < 2 && now - m_jesterProbeAt > (m_jesterStep ? 35 : 10)) { ++m_jesterStep; m_probeMoved = false; }
    // Past the swim the test goes to the patrol, where the NPC checks apply.
    if (m_landingProbe && gEnv->bServer && m_stage == 3 && !m_probeMoved && now >= m_nextProbeMove &&
        now - m_completedAt >= (m_test ? ProbeSwimTime + 2 : 5))
    {
        // The owning client drops a move it is not ready for; repeat until it lands.
        m_probeMoved = true;
        m_nextProbeMove = now + 2;
        IEntity* approach = gEnv->pEntitySystem->FindEntityByName("CoopEncounterApproach");
        // -coop_jesterprobe walks the source route's end: the rendezvous, then the Jester_joins area.
        const bool jester = gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_jesterprobe") != nullptr;
        Vec3 sceneArea;
        const bool scene = SceneProbe(&sceneArea);
        if (jester)
        {
            approach = gEnv->pEntitySystem->FindEntityByName(m_jesterStep ? "CoopIslandRally" : "CoopIslandEntryTarget");
            if (m_jesterProbeAt < 0) m_jesterProbeAt = now;
        }
        IActorIteratorPtr actors = framework->GetIActorSystem()->CreateActorIterator();
        while (IActor* actor = actors->Next())
            if (approach && actor->IsPlayer() && actor->GetHealth() > 0)
            {
                // -coop_jesterfall drops both players to their death: a follower must survive that.
                const float top = gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_jesterfall") ? 114.5f : 103.5f;
                const Vec3 position = scene ? sceneArea + Vec3((int(actor->GetChannelId()) - 1) * 3.0f, 0, 0)
                    : jester && m_jesterStep == 2 ? Vec3(1650.1f, 2174.7f + (int(actor->GetChannelId()) - 1) * 4.0f, top)
                    : approach->GetWorldPos() + Vec3(0, (int(actor->GetChannelId()) - 1) * 4.0f, 0.15f);
                if (actor->GetEntity()->GetWorldPos().GetDistance(position) < 8) continue;
                m_probeMoved = false;
                Rules()->MovePlayer(static_cast<CActor*>(actor), position, Ang3(0, 0, jester && m_jesterStep == 2 ? 0 : -gf_PI / 2));
                CryLogAlways("[CrysisCoop] INTRO probe encounter channel=%u pos=%.3f,%.3f,%.3f", actor->GetChannelId(), position.x, position.y, position.z);
            }
    }
    if (!m_test) return;
    if ((m_stage == 3 || m_stage == -2) && !gEnv->bServer && player && m_completedAt >= 0)
    {
        const float after = now - m_completedAt;
        IPlayerInput* input = player->GetPlayerInput();
        // Timed from the first live frame: the beach can stall loading for
        // longer than a fixed window after the long camera jump.
        if (input && after >= 1 && !m_movementStarted)
        {
            m_movementOrigin = player->GetEntity()->GetWorldPos();
            m_movementStarted = true;
            m_movementHeld = 0;
        }
        // Later stalls must not use up the walk either.
        if (input && m_movementStarted && m_movementHeld < 2)
        {
            input->OnAction(game.Actions().xi_movey, eAAM_OnHold, 1);
            m_movementHeld += min(gEnv->pTimer->GetFrameTime(), 0.1f);
        }
        else if (input && m_movementStarted && !m_movementDone)
        {
            input->OnAction(game.Actions().xi_movey, eAAM_OnHold, 0);
            m_movementDone = true;
            const Vec3 movement = player->GetEntity()->GetWorldPos() - m_movementOrigin;
            CryLogAlways("[CrysisCoop] INTRO test movement channel=%u distance=%.3f vertical=%.3f health=%d",
                player->GetChannelId(), sqrt_tpl(movement.x * movement.x + movement.y * movement.y), movement.z, player->GetHealth());
        }
        // The way out of the water, under real input.
        IEntity* shore = gEnv->pEntitySystem->FindEntityByName("CoopIslandEntryTarget");
        if (m_landingProbe && input && shore && m_movementDone && !m_shoreDone)
        {
            const Vec3 pos = player->GetEntity()->GetWorldPos();
            Vec3 way = shore->GetWorldPos() - pos;
            way.z = 0;
            const float distance = way.GetLength();
            if (after >= m_nextSwimSample)
            {
                m_nextSwimSample = after + 1;
                IItem* item = player->GetCurrentItem();
                CryLogAlways("[CrysisCoop] INTRO test swim channel=%u after=%.3f pos=%.3f,%.3f,%.3f distance=%.3f stance=%d health=%d item=%s",
                    player->GetChannelId(), after, pos.x, pos.y, pos.z, distance, int(player->GetStance()), player->GetHealth(),
                    item ? item->GetEntity()->GetClass()->GetName() : "");
                game.SceneSounds().Audit("after-landing");
                CryLogAlways("[CrysisCoop] INTRO sound sample channel=%u after=%.3f freefall=%d",
                    player->GetChannelId(), after, player->GetNanoSuit() && player->GetNanoSuit()->GetSoundIsPlaying(ESound_FreeFall) ? 1 : 0);
            }
            m_shoreDone = distance < 10 || after >= ProbeSwimTime;
            if (!m_shoreDone)
            {
                player->SetViewRotation(Quat::CreateRotationVDir(way / distance));
                input->OnAction(game.Actions().xi_movey, eAAM_OnHold, 1);
            }
            else
            {
                input->Reset();
                CryLogAlways("[CrysisCoop] INTRO test shore channel=%u after=%.3f distance=%.3f z=%.3f health=%d",
                    player->GetChannelId(), after, distance, pos.z, player->GetHealth());
            }
        }
    }
    if (m_holdTest)
    {
        if (!gEnv->bServer && m_reconnectPort && !m_reconnectIssued && m_stage == 3 &&
            m_movementDone && now - m_completedAt >= 4)
        {
            m_reconnectIssued = true;
            m_reconnectAt = now + 2;
            CryLogAlways("[CrysisCoop] INTRO test disconnect requested");
            framework->ExecuteCommandNextFrame("disconnect");
        }
        return;
    }
    // The landing probe also gives the two players time at the patrol.
    const float observed = m_landingProbe ? ProbeSwimTime + (ChaseProbe() ? 260 : SceneProbe() ? 150 :
        gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_lootpistol") ? 90 : 20) : 0;
    if ((m_completedAt >= 0 && now - m_completedAt >= observed + (gEnv->bServer ? 24 : 8) &&
        (gEnv->bServer || (m_movementDone && (m_shoreDone || !m_landingProbe)))) || now > (m_landingProbe ? (ChaseProbe() ? 640 : 520) : 434))
    {
        m_quit = true;
        CryLogAlways("[CrysisCoop] INTRO test quit server=%d", gEnv->bServer ? 1 : 0);
        gEnv->pSystem->Quit();
    }
}

void CCoopIntro::Update(float)
{
    if (!m_enabled || !m_inGame || m_stage < -1 || m_stage == 3 || !gEnv->pRenderer) return;
    // Drawn after our own screens: the black before the opening would hide the waiting screen and the join code on it.
    if (SplitScreen::Enabled() && SplitScreen::LobbyWaiting()) return;
    // These fades come from Island's single-player FlowGraphs, and only those
    // stay black. The shared scene boundaries are covered while the next part
    // is queued only where the source is black there too.
    const float time = m_active ? m_lastMovieTime : 0;
    float alpha = 0, white = 0;
    if (m_stage == -1) alpha = 1;
    else if (m_stage == 0)
    {
        if (m_done || time >= 39.5f)
        {
            white = 1;
            alpha = m_done ? 1 : min(1.0f, time - 39.5f);
        }
        else alpha = clamp_tpl((11 - time) / 6, 0.0f, 1.0f);
    }
    else if (m_stage == 1)
    {
        if (!m_done && time < 12.5f)
        {
            white = 1;
            alpha = clamp_tpl((12.5f - time) / 6, 0.0f, 1.0f);
        }
        else alpha = m_done ? 1 : clamp_tpl((time - 48.5f) / 1.5f, 0.0f, 1.0f);
    }
    else if (m_stage == 4)
    {
        // The first frames can stall for seconds and still show the previous
        // scene's camera; hold black until the view has reached the player.
        const float clock = std::chrono::duration<float>(std::chrono::steady_clock::now() - m_started).count();
        CPlayer* player = LocalPlayer();
        if (m_flightViewAt < 0 && m_active && player &&
            gEnv->pSystem->GetViewCamera().GetPosition().GetDistance(player->GetEntity()->GetWorldPos()) < 5)
            m_flightViewAt = clock;
        const float fadeIn = m_flightViewAt < 0 ? 1 : clamp_tpl(1 - (clock - m_flightViewAt), 0.0f, 1.0f);
        // The Scout's hit cuts straight to black, as in the source graph.
        alpha = m_handoff ? 0 : (m_done || !m_active || time >= FlightHitTime) ? 1 : fadeIn;
    }
    // The source fades this scene in from the hit's black, but never out: it
    // ends straight on the player in the water.
    else if (m_stage == 5) alpha = m_done ? 0 : m_active ? clamp_tpl(1 - time, 0.0f, 1.0f) : 1;
    else if (m_handoff) alpha = 0;
    else if (m_done) alpha = 1;
    else if (time < 6) alpha = 1 - time / 6;
    else if (time >= 54.7f && time < 56.4f) alpha = min(1.0f, (time - 54.7f) / 0.5f);
    else if (time >= 56.4f && time < 56.9f) alpha = (56.9f - time) / 0.5f;
    if (std::chrono::duration<float>(std::chrono::steady_clock::now() - m_started).count() < m_presentAt)
    {
        alpha = 1;
        white = 0;
    }
    if (alpha > 0)
    {
        if (m_fadeLoggedStage != m_stage)
        {
            m_fadeLoggedStage = m_stage;
            CryLogAlways("[CrysisCoop] INTRO fade draw stage=%d time=%.3f alpha=%.3f white=%.0f", m_stage, time, alpha, white);
        }
        auto* draw = gEnv->pRenderer->GetIRenderAuxGeom();
        const SAuxGeomRenderFlags previous = draw->GetRenderFlags();
        draw->SetRenderFlags(e_Mode2D | e_AlphaBlended | e_DrawInFrontOn |
            e_FillModeSolid | e_CullModeNone | e_DepthWriteOff | e_DepthTestOff);
        const Vec3 corners[] = { Vec3(0, 0, 0), Vec3(1, 0, 0), Vec3(0, 1, 0),
            Vec3(0, 1, 0), Vec3(1, 0, 0), Vec3(1, 1, 0) };
        const uint8 color = white ? 255 : 0;
        draw->DrawTriangles(corners, 6, ColorB(color, color, color, uint8(alpha * 255)));
        // Now, in the HUD's pass: the source fader's subtitles and overlay text
        // draw over it, but queued geometry would land on top of them at frame end.
        draw->Flush();
        draw->SetRenderFlags(previous);
    }
    if (Rules()) Rules()->DrawCutsceneVote();
}

void CCoopIntro::Shutdown(CCoopGame& game)
{
    if (!m_enabled)
    {
        if (CoopMode::MenuFlow()) game.GetIGameFramework()->GetILevelSystem()->RemoveListener(this);
        return;
    }
    if (m_hud) { m_hud->DeregisterHUDObject(this); m_hud = nullptr; }
    for (IAnimSequence* sequence : m_sequences)
        if (sequence) gEnv->pMovieSystem->RemoveMovieListener(sequence, this);
    if (BlocksGameplay() || m_active) Restore();
    game.GetIGameFramework()->GetILevelSystem()->RemoveListener(this);
    if (m_captureLog) { fclose(m_captureLog); m_captureLog = nullptr; }
    m_enabled = false;
}
