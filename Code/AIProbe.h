#pragma once
#include <ILevelSystem.h>
#include <IGameRulesSystem.h>
#include <IGameObject.h>
#include <chrono>
#include <cstdio>
#include <set>

class CCoopGame;

// Disposable AI bootstrap experiment, enabled only by -coop_aiprobe 0/1/2.
class CAIProbe final : public ILevelSystemListener, public IHitListener, public IGameObjectView
{
public:
    void Init(CCoopGame& game);
    void Update(CCoopGame& game);
    void Shutdown(CCoopGame& game);
    void OnLoadingStart(ILevelInfo* level) override;
    void OnLoadingComplete(ILevel* level) override;
    void OnLoadingError(ILevelInfo*, const char* error) override;
    void OnLevelNotFound(const char* name) override;
    void OnLoadingProgress(ILevelInfo*, int) override {}
    void OnHit(const HitInfo& hit) override;
    void OnExplosion(const ExplosionInfo&) override {}
    void OnServerExplosion(const ExplosionInfo&) override {}
    void UpdateView(SViewParams& params) override;
    void PostUpdateView(SViewParams& params) override;
private:
    void UpdateCinematicProbe(CCoopGame& game, float now);
    int m_cinematicProbePlayer = 0, m_cinematicProbePhase = 0;
    float m_cinematicProbeReady = -1, m_cinematicProbePlaced = -1, m_cinematicProbeTriggered = -1;
    float m_cinematicProbeNextLog = 0;
    void UpdateNavigation(CCoopGame& game, float now, bool sample);
    bool m_navigationProbe = false;
    EntityId m_navigationActor = 0;
    int m_navigationPhase = -1;
    float m_navigationStarted = 0, m_navigationMoved = 0;
    bool m_navigationValid = true;
    Vec3 m_navigationFrom[4], m_navigationTo[4];
    void UpdateUse(CCoopGame& game, float now, bool sample);
    string m_useProbe;
    int m_usePlayer = 1;
    float m_useReady = -1, m_usePlaced = -1;
    bool m_useEnabled = false, m_usePressed = false, m_useStale = false, m_useArmed = false;
    void UpdatePerception(CCoopGame& game, float now, bool sample);
    void UpdateCheckpoint(CCoopGame& game, float now);
    void UpdateIsland(CCoopGame& game, float now);
    void UpdateCampaign(CCoopGame& game, float now);
    void UpdateFriendly(CCoopGame& game, float now);
    void UpdateVehicles(CCoopGame& game, float now, bool sample);
    bool m_vehicleProbe = false;
    int m_vehiclePhase = -1;
    float m_vehicleStarted = -1;
    bool m_vehicleChecked = false;
    bool m_vehicleEntered = false;
    bool m_friendlyProbe = false;
    int m_friendlyPhase = -1;
    bool m_friendlyChecked = false;
    int m_friendlyAmmo = -1;
    int m_friendlyHealth = 0;
    int m_enemyHealth = 0;
    float m_friendlyCapture = 0;
    string m_campaignProbe;
    bool m_campaignEntered = false;
    bool m_islandProbe = false;
    int m_role = -1;
    bool m_manual = false;
    bool m_quietLog = false;
    std::set<EntityId> m_equipHandled;
    std::set<EntityId> m_weaponRefused;
    bool m_manualPlayersReady = false;
    bool m_sessionProbe = false;
    bool m_checkpointProbe = false;
    int m_checkpointPhase = 0;
    float m_checkpointChanged = 0;
    bool m_perceptionProbe = false;
    int m_perceptionPhase = -1;
    float m_phaseStarted = 0;
    float m_nextSuitAction = 0;
    float m_nextPerceptionPlacement = 0;
    bool m_friendlyTested = false;
    bool m_respawnTested = false;
    bool m_initialized = false;
    bool m_loaded = false;
    bool m_listening = false;
    bool m_spawned = false;
    bool m_fixturePlaced = false;
    bool m_validatorTested = false;
    bool m_speedModeSet = false;
    bool m_returnFireActive = false;
    bool m_returnFireDone = false;
    EntityId m_returnTarget = 0;
    float m_placedAt = 0;
    float m_sightPlacedAt = 0;
    float m_sightShownAt = 0;
    float m_observationStarted = -1;
    float m_aimStarted = 0;
    float m_nextSample = 0;
    string m_capturePath;
    FILE* m_captureLog = nullptr;
    float m_nextCapture = 0;
    unsigned m_captureFrame = 0;
    EntityId m_viewActor = 0;
    std::chrono::steady_clock::time_point m_started;
};
