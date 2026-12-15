#pragma once
#include "Player.h"
#include "IPlayerInput.h"

// Server-owned movement snapshots for the isolated AI experiment.
// The AI classes it serves: Grunt and Civilian.
inline bool IsCoopGrunt(IEntity* entity)
{
    const char* name = entity ? entity->GetClass()->GetName() : "";
    return !stricmp(name, "Grunt") || !stricmp(name, "Civilian");
}

class CCoopGrunt final : public CPlayer
{
public:
    CCoopGrunt();
    ~CCoopGrunt() override;
    bool Init(IGameObject* object) override;
    void PostInit(IGameObject* object) override;
    void ResetAnimGraph() override;
    void PrePhysicsUpdate() override;
    void Update(SEntityUpdateContext& context, int slot) override;
    void ProcessEvent(SEntityEvent& event) override;
    bool NetSerialize(TSerialize ser, EEntityAspects aspect, uint8 profile, int flags) override;
    bool ShouldSwim() override;
    bool CanFire() override;
    void RagDollize(bool fallAndPlay) override;
    bool SetAspectProfile(EEntityAspects aspect, uint8 profile) override;
    void SetStance(EStance stance) override;
    IEntity* LinkToVehicle(EntityId vehicleId) override;
    // Sends an animation the server could not play itself to the clients.
    void ReplicateAnimation(const char* name, bool signal, bool allowHold = true, float maxHold = 5.0f);
    // The server's own graph input change that the clients must not replay.
    void IgnoreSignal(const char* name);
    int SignalCount() const { return m_signalCount; }
    // Server: a stationary Action or a full-body one-shot/transition clip is
    // playing on clients; hold horizontal translation so the NPC does not slide.
    bool HoldingMovement();
    // Client: the graph is playing a reload, melee, throw or select signal from
    // the server, so the weapon cannot fire (as on the server) until it leaves.
    bool WeaponAnimationBusy() const;
    // Client: the weapon is raised to the server's aim, as the server's AI
    // (no animations, aim ready at once) has it when it fires.
    bool AimReady();
    // Vehicle enter/exit animation orchestration (server approach/hold + client clip playback).
    static void InstallVehicleScript(IScriptTable* rules);
    bool StartServerVehicleEnter(EntityId vehicleId, int seatId);
    bool OnServerVehicleApproachFailed();
    void CancelServerVehicleTransition();
    bool StartServerVehicleExit(EntityId vehicleId);
    bool ServerVehicleTransitionActive() const { return m_srvVehPhase != SrvVehPhase::None; }
    bool ClientVehicleTransitionActive() const { return m_cliVehMode != 0; }
    void OnClientVehicleTransition(EntityId vehicleId, uint8 seatId, uint8 mode, uint8 seq);
    // Client: creates CNanoSuit when Properties.bNanoSuit == 1 (BasicAI.Client:OnInit is empty).
    void EnsureClientNanoSuit();
protected:
    IActorMovementController* CreateMovementController() override;
    void SetIK(const SActorFrameMovementParams& params) override;
private:
    // A client follows the signal it plays: the graph's queries tell when
    // the clip's state is entered and left, and the server hears the end.
    struct SignalWatch final : IAnimationGraphStateListener
    {
        CCoopGrunt* owner = nullptr;
        IAnimationGraphState* graph = nullptr;
        TAnimationGraphQueryID query = 0;
        int count = -1;
        bool entered = false;
        bool weapon = false;
        float applied = 0;
        void SetOutput(const char*, const char*) override {}
        void QueryComplete(TAnimationGraphQueryID id, bool succeeded) override;
        void DestroyedState(IAnimationGraphState* state) override { if (state == graph) { graph = nullptr; query = 0; } }
    };
    struct VehicleWatch final : IAnimationGraphStateListener
    {
        CCoopGrunt* owner = nullptr;
        IAnimationGraphState* graph = nullptr;
        TAnimationGraphQueryID query = 0;
        bool queryDone = false;
        void SetOutput(const char* output, const char* value) override;
        void QueryComplete(TAnimationGraphQueryID id, bool succeeded) override;
        void DestroyedState(IAnimationGraphState* state) override { if (state == graph) { graph = nullptr; query = 0; } }
    };
    enum class SrvVehPhase : uint8 { None = 0, ApproachingEnter, PlayingEnter, PlayingExit };
    void UpdateTargetPriorities(float now);
    void SampleAnimationInputs();
    void SampleNanoSuit();
    void ApplyAnimationInputs();
    void ApplyClientNanoSuit();
    void UpdateClientAnimation();
    void StartMoveHold(float maxDuration);
    void UpdateClientMoveHold();
    void UpdateServerVehicleTransition();
    void BeginServerEnterClip();
    void FinishServerEnter();
    void FinishServerExit();
    void UpdateClientVehicleTransition();
    void ClearClientVehicleTransition(bool resetGraph);
    IAIObject* m_priorityAI = nullptr;
    EntityId m_preferredTarget = 0;
    float m_targetChanged = 0;
    float m_nextTargetEvaluation = 0;
    bool m_syncEnabled = false;
    bool m_wakeCorpse = false;
    bool m_colliderApplied = false;
    void ApplyColliderMode();
    int m_loggedLife = -1;
    float m_nextSnapshot = 0;
    float m_nextSkeletonUpdate = 0;
    float m_nextClipLog = 0;
    uint16 m_sequence = 0;
    uint16 m_appliedSequence = 0;
    string m_action;
    string m_signal;
    string m_pendingSignal;
    int m_signalCount = 0;
    int m_appliedSignalCount = -1;
    uint8 m_moveHoldSeq = 0;
    int m_holdSeq = -1;
    float m_holdUntil = 0.0f;
    int m_appliedMoveHoldSeq = -1;
    int m_activeMoveHoldSeq = -1;
    float m_moveHoldStarted = 0.0f;
    bool m_moveHoldSawClip = false;
    float m_moveHoldClipEndTime = 0.0f;
    SrvVehPhase m_srvVehPhase = SrvVehPhase::None;
    EntityId m_srvVehId = 0;
    int m_srvVehSeat = 0;
    uint8 m_srvVehSeq = 0;
    float m_srvVehStarted = 0.0f;
    float m_srvVehMinEnterAt = 0.0f;
    float m_srvVehApproachTimeout = 12.0f;
    bool m_srvVehReadyToFinish = false;
    bool m_srvVehTriedWalk = false;
    TAnimationGraphQueryID m_srvVehIgnoredStart = 0;
    TAnimationGraphQueryID m_srvVehIgnoredEnd = 0;
    uint8 m_cliVehMode = 0;
    EntityId m_cliVehId = 0;
    uint8 m_cliVehSeat = 0;
    uint8 m_cliVehSeq = 0;
    float m_cliVehStarted = 0.0f;
    bool m_cliVehExitArmed = false;
    uint8 m_cliVehExitWarmup = 0;
    bool m_cliVehSawTransition = false;
    bool m_cliVehSentDone = false;
    float m_cliVehDoneAt = 0.0f;
    float m_cliVehClipEndAt = 0.0f;
    Matrix34 m_cliExitSeatTM = Matrix34(IDENTITY);
    EntityId m_cliLastSeatVeh = 0;
    float m_cliLastSeatAt = 0.0f;
    Matrix34 m_cliLastSeatTM = Matrix34(IDENTITY);
    SignalWatch m_watch;
    VehicleWatch m_vehWatch;
    SSerializedPlayerInput m_input;
    Vec3 m_aimDirection = FORWARD_DIRECTION;
    Vec3 m_bodyDirection = FORWARD_DIRECTION;
    Vec3 m_renderLook = FORWARD_DIRECTION;
    Vec3 m_renderAim = FORWARD_DIRECTION;
    Vec3 m_renderBody = FORWARD_DIRECTION;
    bool m_directionInitialized = false;
    float m_pseudoSpeed = 0;
    bool m_aimRequested = false;
    bool m_serverAim = false;
    uint8 m_suitMode = uint8(NANOMODE_LAST);
    bool m_clientSuitApplied = false;
};
