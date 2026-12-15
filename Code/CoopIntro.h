#pragma once
#include <ILevelSystem.h>
#include <IMovieSystem.h>
#include <TimeValue.h>
#include "HUD/HUDObject.h"
#include "CoopVisibility.h"
#include <chrono>
#include <cstdio>
#include <set>
#include <map>
#include <vector>

class CCoopGame;

// The original Island opening, played locally under one server timeline.
class CCoopIntro final : public ILevelSystemListener, public IMovieListener, public CHUDObject
{
public:
    void Init(CCoopGame& game);
    void Update(CCoopGame& game);
    void Update(float frameTime) override;
    void OnHUDToBeDestroyed() override { m_hud = nullptr; }
    void UpdateCamera();
    // Runs before the frame so view, body and hands all see one position.
    void UpdateFlightPath();
    // Runs right after the client player's update, which clears some of these
    // effects every frame, and before the frame renders.
    void UpdateScreenEffects();
    void OnInGame();
    void OnDisconnected();
    void Shutdown(CCoopGame& game);
    void OnAck(int channel, int stage, int status);
    void OnState(int stage, CTimeValue startsAt, bool catchUp, bool skipped = false);
    bool Enabled() const { return m_enabled; }
    bool BlocksGameplay() const { return m_enabled && m_stage != 3 && m_stage != -2; }
    int Stage() const { return m_stage; }
    // The team starts at a chosen point instead of the beach (-coop_start).
    bool HasStart() const { return m_hasStart; }
    void OnLoadingStart(ILevelInfo* level) override;
    void OnLoadingComplete(ILevel* level) override;
    void OnLoadingError(ILevelInfo*, const char* error) override;
    void OnLevelNotFound(const char* name) override;
    void OnLoadingProgress(ILevelInfo*, int) override {}
    void OnMovieEvent(EMovieEvent event, IAnimSequence* sequence) override;
private:
    void Prepare(int stage);
    void Schedule(int stage);
    void SendState(int stage, CTimeValue startsAt);
    void Fail(const char* reason, bool notify = true);
    void StopMovie();
    void FinishPreparation();
    void FinishStage();
    void Restore();
    void FinishScenes();
    void UpdateFlight();
    void SettleFlight(float frameTime);
    void UpdateLandingItem();
    void RememberFlightPlayers();
    void RestoreFlight();
    void LearnStart();
    void UpdateHud();
    void ResetScreenEffects();
    void Capture(int channel, float movieTime);
    void LogPresentation(int channel);
    bool m_enabled = false;
    class CHUD* m_hud = nullptr;
    int m_fadeLoggedStage = -1;
    bool m_loaded = false;
    bool m_inGame = false;
    bool m_ready = false;
    bool m_readyAcknowledged = false;
    bool m_controlsLocked = false;
    bool m_waitingSpawn = false;
    bool m_preparing = false;
    bool m_moviePaused = false;
    bool m_active = false;
    bool m_done = false;
    bool m_catchingUp = false;
    bool m_test = false;
    bool m_holdTest = false;
    bool m_landingProbe = false;
    bool m_shoreDone = false;
    float m_jesterProbeAt = -1;
    int m_jesterStep = 0;
    bool m_probeMoved = false;
    // -coop_chaseprobe: the next stop on the scout chase and when the team goes there.
    int m_chaseStep = -2;
    float m_nextChaseMove = 0;
    // -coop_dataprobe: the team stands at the outpost laptop and uses it.
    bool m_dataPlaced = false;
    float m_nextUseTry = 0;
    int m_useTries = 0;
    // -coop_suitprobe: each client cloaks and returns to armor after the swim.
    int m_suitProbeStep = 0;
    float m_nextSuitProbe = 0;
    // -coop_start x,y,z skips the opening and starts the team there.
    bool m_hasStart = false;
    bool m_startShared = false;
    Vec3 m_start = Vec3(ZERO);
    float m_nextSwimSample = 0;
    float m_nextProbeMove = 0;
    EntityId m_landingItem = 0;
    // The landing player has been in the water since, and when the landing was.
    bool m_landingWet = false;
    float m_landingAt = 0;
    int m_reconnectPort = 0;
    bool m_reconnectIssued = false;
    float m_reconnectAt = -1;
    bool m_movementStarted = false;
    bool m_movementDone = false;
    bool m_quit = false;
    int m_hudCue = 0;
    int m_effectStage = -1;
    int m_focusKey = -1;
    bool m_flybyCloudsGone = false;
    int m_stage = -1;
    int m_skipVoteId = 0;
    // Stage 3 remains the completed state used by reconnecting clients.
    IAnimSequence* m_sequences[6] = {};
    // The server keeps each scene's Hide and UnHide events on the shared clock,
    // and a scene it skipped ends as its last frame leaves the world.
    XmlNodeRef m_sceneData[6];
    bool m_sceneAdded[6] = {};
    CCoopSceneEvents m_sceneEvents;
    // The jump's camera, still playing after its stage ended to carry the view
    // straight into the freefall.
    IAnimSequence* m_handoff = nullptr;
    bool m_playOnStart = false;
    struct FlightKey { float time; Vec3 position; };
    std::vector<FlightKey> m_flightPath;
    struct FlightPlayer { Matrix34 transform; EntityId item; };
    std::map<EntityId, FlightPlayer> m_flightPlayers;
    std::set<EntityId> m_flightLinked;
    std::map<EntityId, Matrix34> m_flightSettling;
    float m_flightSettleTime = 0;
    std::set<int> m_readyChannels;
    std::set<int> m_catchUpChannels;
    std::set<int> m_doneChannels;
    std::set<int> m_preparedChannels;
    EntityId m_linkedCamera = 0;
    CTimeValue m_startsAt;
    CTimeValue m_flightChainAt;
    std::chrono::steady_clock::time_point m_started;
    float m_waited = 0;
    float m_completedAt = -1;
    float m_nextSample = 0;
    float m_nextFlightSample = 0;
    float m_movementHeld = 0;
    float m_flightPathTime = 0;
    float m_flightViewAt = -1;
    float m_presentAt = -1;
    float m_nextRestoreCapture = 1;
    float m_nextReadySend = 0;
    float m_lastMovieTime = 0;
    // Movie time given back this stage to a movie running ahead of the clock.
    float m_slowedTime = 0;
    bool m_leadTested = false;
    float m_movieHold = 0;
    int m_warmFrames = 0;
    Vec3 m_movementOrigin = Vec3(ZERO);
    string m_capturePath;
    FILE* m_captureLog = nullptr;
    unsigned m_captureFrame = 0;
};
