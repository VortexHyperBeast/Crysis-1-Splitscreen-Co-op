#pragma once
#include <IGameRulesSystem.h>
#include <chrono>

class CCoopGame;

// Explicitly enabled diagnostics for disposable local multiplayer sessions.
class CNetworkProbe : public IHitListener
{
public:
    void Init();
    void Update(CCoopGame& game);
    void Shutdown(CCoopGame& game);
    void OnHit(const HitInfo& hit) override;
    void OnExplosion(const ExplosionInfo&) override {}
    void OnServerExplosion(const ExplosionInfo&) override {}

private:
    int m_role = -1; // 0: server, 1/2: clients; absent in normal play
    std::chrono::steady_clock::time_point m_started;
    float m_nextSample = 0;
    float m_joined = 0;
    int m_stage = 0;
    float m_pairReady = 0;
    float m_aimStarted = 0;
    bool m_placed = false;
    bool m_listening = false;
    bool m_spawned = false;
    int m_switchStage = 0;
    EntityId m_switchBack = 0;
};
