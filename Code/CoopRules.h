#pragma once
#include "GameRules.h"
#include "HUD/HUDObject.h"
#include "CoopLobby.h"
#include "CoopVisibility.h"
#include "CoopReadability.h"
#include "CoopAliens.h"
#include "CoopWarrior.h"
#include "CoopCombat.h"
#include "CoopAIActivation.h"
#include "CoopVTOL.h"
#include "CoopObjectives.h"
#include "CoopRadar.h"
#include "CoopRevive.h"
#include "SplitChat.h"
#include <deque>
#include <map>
#include <set>
#include <vector>
#include <ISound.h>
#include <IInput.h>
#include <IFlowSystem.h>
#include <IVehicleSystem.h>

// The client half of HUD:AirstrikeControl (CoopFlow.cpp).
void CoopAirstrikeHud(class CHUD* hud);
void CoopAirstrikeClient(class CHUD* hud, const string& op, const string& targets);
void CoopAirstrikeServer(int channel, const string& target);

// A dialog script's lines as the level generator wrote them (dialogs.xml, CoopFlow.cpp):
// duration is the localized voice's length, 0 for a line without one.
struct CoopDialogLine { string sound; float delay; float duration; int actor; };
const std::vector<CoopDialogLine>* CoopFindDialog(const string& name);

// First co-op rules slice, isolated to the CoopAI session.
class CCoopRules final : public CGameRules, public CHUDObject, public IInputEventListener
{
public:
    ~CCoopRules() override;
    bool Init(IGameObject* object) override;
    void ResolveMode();
    void ProcessEvent(SEntityEvent& event) override;
    bool NetSerialize(TSerialize ser, EEntityAspects aspect, uint8 profile, int flags) override;
    void PostUpdate(float frameTime) override;
    void RevivePlayer(CActor* actor, const Vec3& pos, const Ang3& angles,
        int teamId = 0, bool clearInventory = true) override;
    EntityId GetSpawnLocation(EntityId playerId, bool ignoreTeam, bool includeNeutral,
        EntityId groupId = 0, float minDistToDeath = 0, const Vec3& deathPos = Vec3(ZERO),
        float* zOffset = nullptr) const override;
    void ProcessServerHit(HitInfo& hit) override;
    void ForbiddenAreaWarning(bool active, int timer, EntityId targetId) override;
    void UpdateZeroGRegroup();
    void UpdateAliveInventory();
    void UpdateSuitReplay();
    float m_aliveInventoryNext = 0;
    bool m_zeroGRegrouped = false;
    void ProcessQueuedExplosions() override;
    void ClientHit(const HitInfo& hit) override;
    void ServerSimpleHit(const SimpleHitInfo& hit) override;
    bool OnCollision(const SGameCollision& event) override;
    void ScheduleEntityRemoval(EntityId entityId, float timer, bool visibility) override;
    void OnItemDropped(EntityId itemId, EntityId actorId) override;
    void KillPlayer(CActor* actor, bool dropItem, bool ragdoll, EntityId shooterId, EntityId weaponId,
        float damage, int material, int hitType, const Vec3& impulse) override;
    bool IsCoop() const { return m_coop; }
    void OnRevive(CActor* actor, const Vec3& pos, const Quat& rot, int teamId) override;
    void Update(float frameTime) override;
    bool OnClientEnteredGame(int channelId, bool isReset) override;
    bool OnInputEvent(const SInputEvent& event) override;
    bool OnBeginCutScene(IAnimSequence* sequence, bool resetFX) override;
    int BeginCutscene(const string& name);
    void EndCutscene(int id);
    bool CutsceneSkipped(int id) const { return id > 0 && id == m_voteId && m_voteSkipped; }
    void DrawCutsceneVote();
    // CHUD::BreakHUD reaches only Flash animations that have drawn; a break while
    // the HUD is hidden is applied again once it shows. A reboot cancels it.
    void BreakHud();
    void RebootHud();
    // A scene's screen effects as it starts; a skip puts them back and holds them
    // a moment against the scene's graph, along with ending its camera shake.
    void SaveSceneScreen(const string& scene);
    void RestoreSceneScreen(const string& scene);
    void OnHUDToBeDestroyed() override { CoopAirstrikeHud(nullptr); m_hud = nullptr; m_objectives.InvalidateHUD(); m_radar.InvalidateHUD(); m_drawnProgress = -1; m_drawnCheckpoint = -1; m_drawnRetry = -1; }
    struct IntroAckParams
    {
        int stage = -1;
        int status = 0;
        void SerializeWith(TSerialize ser) { ser.Value("stage", stage); ser.Value("status", status); }
    };
    struct IntroStateParams
    {
        int stage = -1;
        CTimeValue startsAt;
        bool catchUp = false;
        bool skipped = false;
        void SerializeWith(TSerialize ser) { ser.Value("stage", stage); ser.Value("startsAt", startsAt); ser.Value("catchUp", catchUp); ser.Value("skipped", skipped); }
    };
    struct SkipVoteParams
    {
        int id = 0;
        bool vote = true;
        int input = -1;   // 0 or 1: no vote, but whether this player's pad is on
        void SerializeWith(TSerialize ser) { ser.Value("id", id); ser.Value("vote", vote); ser.Value("input", input); }
    };
    struct SkipVoteStateParams
    {
        int id = 0, votes = 0, eligible = 0;
        bool active = false, voted = false;
        string missing;   // the numbers of the split-screen players who have not voted
        void SerializeWith(TSerialize ser) { ser.Value("id", id); ser.Value("votes", votes); ser.Value("eligible", eligible); ser.Value("active", active); ser.Value("voted", voted); ser.Value("missing", missing); }
    };
    struct FlowEventParams
    {
        int kind = 0;
        string text;
        string arg;
        void SerializeWith(TSerialize ser) { ser.Value("kind", kind); ser.Value("text", text); ser.Value("arg", arg); }
    };
    DECLARE_SERVER_RMI_NOATTACH(SvIntroAck, IntroAckParams, eNRT_ReliableOrdered);
    DECLARE_CLIENT_RMI_NOATTACH(ClIntroState, IntroStateParams, eNRT_ReliableOrdered);
    DECLARE_CLIENT_RMI_NOATTACH(ClFlowEvent, FlowEventParams, eNRT_ReliableOrdered);
    // Flow events this client has received (-coop_sprayprobe).
    static int s_receivedFlowEvents;
    DECLARE_CLIENT_RMI_NOATTACH(ClVisibility, CCoopVisibility::Params, eNRT_ReliableOrdered);
    void SendVisibility(const CCoopVisibility::Params& params, int channel = 0);
    DECLARE_CLIENT_RMI_NOATTACH(ClObjective, CCoopObjectives::Params, eNRT_ReliableOrdered);
    void SendObjective(const CCoopObjectives::Params& params, int channel = 0);
    CCoopVTOL& VTOLs() { return m_vtols; }
    void VTOLCheckpoint(Vec3& position, Quat& rotation) const;
    CCoopObjectives& Objectives() { return m_objectives; }
    CCoopRadar& Radar() { return m_radar; }
    DECLARE_CLIENT_RMI_NOATTACH(ClRadarAI, CCoopRadar::AIParams, eNRT_ReliableOrdered);
    DECLARE_CLIENT_RMI_NOATTACH(ClRadarThreat, CCoopRadar::ThreatParams, eNRT_ReliableOrdered);
    DECLARE_CLIENT_RMI_NOATTACH(ClRadarJammer, CCoopRadar::JammerParams, eNRT_ReliableOrdered);
    DECLARE_CLIENT_RMI_NOATTACH(ClRetireCorpse, EntityParams, eNRT_ReliableOrdered);
    void SendRadarAI(const CCoopRadar::AIParams& params, int channel = 0);
    void SendRadarThreat(const CCoopRadar::ThreatParams& params, int channel);
    void SendRadarJammer(const CCoopRadar::JammerParams& params, int channel = 0);
    void SendTag(EntityId target, int channel);
    DECLARE_CLIENT_RMI_NOATTACH(ClReadability, CCoopReadability::Params, eNRT_ReliableOrdered);
    void SendReadability(const CCoopReadability::Params& params);
    DECLARE_CLIENT_RMI_NOATTACH(ClAlienEvent, CCoopAliens::Params, eNRT_ReliableOrdered);
    void SendAlienEvent(const CCoopAliens::Params& params, int channel = 0);
    // Rebinds CGameRules' cached Lua OnCollision handle after CoopCombat wraps it.
    void RefreshCollisionScript();
    struct ReinforcementFlareParams
    {
        Vec3 pos = Vec3(ZERO), dir = Vec3(0, 0, 1);
        void SerializeWith(TSerialize ser) { ser.Value("pos", pos); ser.Value("dir", dir); }
    };
    DECLARE_CLIENT_RMI_NOATTACH(ClReinforcementFlare, ReinforcementFlareParams, eNRT_ReliableOrdered);
    struct LobbyReadyParams
    {
        bool ready = false;
        void SerializeWith(TSerialize ser) { ser.Value("ready", ready); }
    };
    struct LobbyStateParams
    {
        string start, players;
        int self = -1;
        bool done = false;
        void SerializeWith(TSerialize ser) { ser.Value("start", start); ser.Value("players", players); ser.Value("self", self); ser.Value("done", done); }
    };
    static constexpr int kSeatLost = -8;       // UseEntityParams.index: the server has this player in a vehicle, their own client does not
    static constexpr int kMateSeat = -9;       // UseEntityParams.index: this client has that other player in another seat than the server, or in none
    static constexpr int kBoardVehicle = -7;   // UseEntityParams.index: any free seat of that vehicle
    // Client: where the server has this player who is down, if it said so in the last 3 s.
    bool DownedPlace(EntityId player, Vec3& pos) const;
    struct UseEntityParams
    {
        EntityId entity = 0;
        int index = 0;
        void SerializeWith(TSerialize ser) { ser.Value("entity", entity, 'eid'); ser.Value("index", index); }
    };
    struct CinematicViewParams
    {
        std::vector<EntityGUID> visible;
        void SerializeWith(TSerialize ser);
    };
    DECLARE_SERVER_RMI_NOATTACH(SvCinematicView, CinematicViewParams, eNRT_ReliableOrdered);
    DECLARE_SERVER_RMI_NOATTACH(SvSkipVote, SkipVoteParams, eNRT_ReliableOrdered);
    DECLARE_SERVER_RMI_NOATTACH(SvUseEntity, UseEntityParams, eNRT_ReliableOrdered);
    // A client holds (or released) the use key over a downed teammate.
    DECLARE_SERVER_RMI_NOATTACH(SvReviveHold, CCoopRevive::HoldParams, eNRT_ReliableOrdered);
    void SendReviveHold(const CCoopRevive::HoldParams& params);
    // The players who joined the team (spectators of the start hold included).
    const std::set<int>& JoinedChannels() const { return m_joinedChannels; }
    // Where a player without a teammate to join comes back.
    Vec3 RespawnPoint() const;
    // Server: a scene holds the team in place.
    IVehicle* BoardableVehicle(CActor& actor) const;
    bool LetsOutHurt(IVehicle& vehicle) const;   // somebody badly hurt in it can lie down beside it
    static EntityId GameUseTarget(IActor& actor);   // what the game itself offers the use key
    // The text chat of online co-op: from a client to the server, which says who it was and passes it on (SplitChatGame.h).
    void SendChat(const char* coded);
    void ChatFrom(int channel, const string& coded);   // on the server
    void TestForgeChat(EntityId other);            // -split_test: the game's own chat in somebody else's name
    // The game's own chat believes the sender's word for who they are: nothing of it goes on in co-op.
    void SendChatMessage(EChatMessageType type, EntityId sourceId, EntityId targetId, const char* msg) override;
    bool SceneHolding() const { return m_sceneHoldCount > 0; }
    bool SkipVoteOpen() const { return m_voteActive; }
    // A client's HUD started the level's airstrike on a target (FlowEventParams.text: its GUID).
    DECLARE_SERVER_RMI_NOATTACH(SvAirstrike, FlowEventParams, eNRT_ReliableOrdered);
    DECLARE_SERVER_RMI_NOATTACH(SvLobbyReady, LobbyReadyParams, eNRT_ReliableOrdered);
    // A client's NPC finished the one-shot clip of that signal (UseEntityParams.index: its count,
    // >= kMoveHoldDoneOffset for a full-body movement-hold completion sequence,
    // or >= kVehicleTransDoneOffset for an NPC vehicle enter/exit transition).
    static constexpr int kMoveHoldDoneOffset = 256;
    static constexpr int kVehicleTransDoneOffset = 512;
    void SendVehicleTransition(EntityId actor, EntityId vehicle, uint8 seat, uint8 mode, uint8 seq);
    DECLARE_SERVER_RMI_NOATTACH(SvAnimationDone, UseEntityParams, eNRT_ReliableOrdered);
    void SendAnimationDone(EntityId actor, int count);
    void SendMoveHoldDone(EntityId actor, int seq);
    void SendVehicleTransDone(EntityId actor, int seq);
    // The shooter's client: its rocket struck an actor whose server collider is not
    // where it is drawn (CoopCombat::RocketCollision); the server explodes it there.
    struct RocketImpactParams
    {
        EntityId rocket = 0;
        EntityId target = 0;
        Vec3 pos = Vec3(ZERO);
        Vec3 normal = Vec3(ZERO);
        void SerializeWith(TSerialize ser)
        {
            ser.Value("rocket", rocket, 'eid'); ser.Value("target", target, 'eid');
            ser.Value("pos", pos); ser.Value("normal", normal);
        }
    };
    DECLARE_SERVER_RMI_NOATTACH(SvRocketImpact, RocketImpactParams, eNRT_ReliableOrdered);
    void SendRocketImpact(EntityId rocket, EntityId target, const Vec3& pos, const Vec3& normal);
    bool AnimationDone(EntityId actor, int count) const;
    void ForgetAnimation(EntityId actor) { m_animationsDone.erase(actor); }
    bool MoveHoldDone(EntityId actor, int seq) const;
    void ForgetMoveHold(EntityId actor) { m_moveHoldsDone.erase(actor); }
    bool VehicleTransDone(EntityId actor, int seq) const;
    void ForgetVehicleTransDone(EntityId actor) { m_vehicleTransDone.erase(actor); }
    DECLARE_CLIENT_RMI_NOATTACH(ClLobbyState, LobbyStateParams, eNRT_ReliableOrdered);
    void SendLobbyReady(bool ready);
    void SendLobbyState(int channel, const string& start, const string& players, int self, bool done);
    const std::vector<int>& Channels() const { return m_channelIds; }
    CCoopLobby& Lobby() { return m_lobby; }
    DECLARE_CLIENT_RMI_NOATTACH(ClSkipVoteState, SkipVoteStateParams, eNRT_ReliableOrdered);
    void SendIntroAck(int stage, int status);
    void SendIntroState(int stage, CTimeValue startsAt, int channel = 0, bool catchUp = false, bool skipped = false);
    enum EFlowEvent { eFlow_Line, eFlow_Message, eFlow_Hud, eFlow_Interference, eFlow_SequenceStart, eFlow_SequenceStop, eFlow_EntityEvent,
        eFlow_Progress, eFlow_Material, eFlow_MusicLogic, eFlow_Fade, eFlow_Staging, eFlow_Collider, eFlow_Airstrike, eFlow_Transform,
        eFlow_SuitMode, eFlow_CameraShake, eFlow_ItemAnimation, eFlow_PlayerLink, eFlow_GameToken, eFlow_VTOLReset, eFlow_VTOLPlace, eFlow_MaterialParam,
        eFlow_Relay, eFlow_LineStop, eFlow_Rotate, eFlow_ActorBeam, eFlow_NanoMaterial, eFlow_Dialog, eFlow_VehicleTransition,
        eFlow_ActionFilter, eFlow_VehicleLeave, eFlow_VehiclePrompt, eFlow_Credits, eFlow_TestSpeed, eFlow_TestBack, eFlow_TestGun, eFlow_SeatCheck, eFlow_TestKeys, eFlow_TestSubtitle, eFlow_TestSwap, eFlow_TestLook, eFlow_TestSync, eFlow_ParkCheck, eFlow_Players, eFlow_StandCheck, eFlow_PlaceCheck, eFlow_Chat, eFlow_Edge };
    // Safe seat transfers (Exit -> delay -> Enter) so CVehicle::NetSerialize on clients
    // never unlinks a passenger moved to a lower-indexed seat in the same frame.
    bool TransferPlayerSeat(EntityId playerId, IVehicle* vehicle, TVehicleSeatId targetSeat);
    bool VacateSeatForFriendlyAI(IActor* npc, IVehicle* vehicle, IVehicleSeat* seat);
    bool IsPlayerTransferringToVehicle(EntityId playerId, EntityId vehicleId) const;
    bool IsSeatReservedByTransfer(EntityId vehicleId, TVehicleSeatId seatId) const;
    void SetVehicleLockFilter(bool enable, int channel = 0);
    void SendFlowEvent(EFlowEvent kind, const string& text, const string& arg = "", int channel = 0);
    void GotOut(EntityId player, EntityId vehicle);
    // Coop:PlayDialog. Each client plays the script itself and, as the dialog system does,
    // times its next line by its own voice: a line waits for neither the network nor a
    // voice still loading, and a language's own lengths keep its lines apart. actors:
    // the speakers' GUIDs, comma-separated (empty for a player, heard where the listener is).
    void StartDialog(int session, const string& name, int line, const string& actors);
    void DialogProgress(int session, int line);
    void EndDialog(int session, bool stopped);
    // An entity event forwarded to the clients (Coop:EntityEvent) with the value that
    // reached its port: "<event>\x1f<flow type>\x1f<value>".
    static string EntityEventArg(const string& event, const TFlowInputData& value);
    void SetNanoMaterial(IEntity* entity, int mode, bool asian, int channel = 0);
    // Coop:TimeOfDay and Coop:MoonDirection: the server's sky, passed on to clients.
    void OnTimeOfDaySet(bool force);
    void OnTimeOfDaySpeed(float speed);
    // The mission's own clock range and speed; CryAction overwrites the engine's each frame on the server.
    bool MissionClock(ITimeOfDay::SAdvancedInfo& info) const { info = m_missionClock; return m_missionClockKnown; }
    void SetMoon(float latitude, float longitude);
    void GatherPlayers();
    // A NO_PLAYER cutscene: the source's player cannot move while it plays. The
    // server holds every player where the scene put them, the clients stop input.
    void HoldScenePlayers(bool hold);
    // A scene the server's graphs started and has not ended.
    bool ScenePlaying() const { return !m_sequenceStarts.empty(); }
    void MovePlayer(CActor* actor, const Vec3& pos, const Ang3& angles) override;
    // Game:PlayerStaging for every client: view limits in world space and the position lock.
    void SendStaging(const string& staging, int channel = 0, bool active = true);
    // AnimatedCharacter:ColliderMode for every player on every peer.
    void SetPlayerColliders(int mode, int channel = 0);
    // A scene changes an NPC's collider as well (seated actors must ignore the chair).
    void SetActorCollider(IEntity* entity, int mode, int channel = 0);
    // A save point of the level (System:SaveGame) was reached.
    void ReachCheckpoint(const string& name);
    // A single player mission failure (a fail trigger, Barnes dead, Checkpoint Load): the
    // whole team dies and respawns at the last save point, as single player reloads it.
    void FailTeam(const char* reason);
    // Inventory:StorePlayerInventory: what each living player takes into the next level.
    void StoreTeamInventory();
    // Mission:EndLevelNew: the campaign goes on to its next level (the source's name).
    void EndLevel(const string& next);
    // The level's start waits until every connected player is in it.
    bool TeamInGame();
    // Every connected player (loading ones too) is alive in the level, after the start hold.
    bool TeamComplete();
    // At a level's start every player waits as a spectator until all have loaded.
    bool StartHolding() const;
    void ChangeSpectatorMode(CActor* actor, uint8 mode, EntityId target, bool resetAll) override;
    bool OnClientConnect(int channelId, bool isReset) override;
    // The level's start graph gives the equipment only later (Coop:TeamEquip):
    // until then players spawn empty-handed, as in the source.
    void DeferEquipment() { m_equipmentDeferred = true; }
    void EquipTeam();
    bool LevelEnding() const { return m_levelEnding; }
    bool TeamEquipmentReady() const { return !m_equipmentDeferred || (m_teamEquipped && m_pendingEquipment.empty()); }
    // Inventory:RemoveAllItems outside the start (Awakening's capture): every player
    // loses everything, and a respawn gives back only what the team has since got.
    void DisarmTeam();
    // After the team was disarmed, what the level gives back (Coop:AddItem) is
    // what a player respawns with until the next save point.
    void KeepTeamInventory();
    // A placed item whose pickup completes an objective (Coop:TeamItem, Reckoning's TAC
    // gun): every living player who lacks one gets it, and every save point keeps it.
    void ShareItem(const char* itemClass);
    // HUD:AirstrikeControl on every client's HUD (Enable carries the targets' GUIDs).
    void SendAirstrike(const string& op, const string& targets = "", int channel = 0);
    // A gravity area's last switch (Core's zero-G), repeated to a joining client: each
    // client's own physics moves its player, so its areas must match the server's.
    void KeepAreaState(const string& guid, const string& event) { m_areaStates[guid] = event; }
    void RequestAirstrike(EntityId target);
    // A placed entity the server's graphs move (Coop:TrackTransform): clients follow it.
    void TrackTransform(EntityId entity) { m_tracked[entity]; }
    // Movement:RotateEntityTo on a tracked entity (Coop:RotateRelay): each client turns it
    // over the same time itself instead of following the server's samples.
    void RelayRotation(EntityId entity, const Quat& target, float time);
    void StopRotation(EntityId entity);
    void TrackEscort(EntityId entity) { m_escorts.insert(entity); }
    // Game:PlayerLink: attach each player's own actor to the animated scene prop.
    void LinkTeam(EntityId target, int drawPlayer, bool keepTransform);
    // Entity:MaterialParam (lamp glow and the like) on the server and every client. Each
    // client changes the same material the source does (shared unless the level cloned it);
    // the last value of each parameter is repeated to a joining client.
    void SetMaterialParam(IEntity* entity, int slot, int subMaterial, const string& param, bool color, const Vec3& value);
    // The value last set, when the headless server's own material cannot tell.
    bool KnownMaterialParam(IEntity* entity, int slot, int subMaterial, const string& param, bool color, Vec3& value) const;
    static IMaterial* MaterialParamTarget(IEntity* entity, int slot, int subMaterial);
    // CrysisFX:ScreenFader on every client.
    void SendFade(bool out, float duration, const Vec3& color, bool useCurrent);
private:
    void UpdateClientTokens(int channel = 0);
    string m_clientTokenLevel;
    std::map<string, string> m_clientTokens;
    std::map<EntityId, int> m_animationsDone;
    std::map<EntityId, int> m_moveHoldsDone;
    std::map<EntityId, int> m_vehicleTransDone;
    string m_flowProgressShow;
    string m_flowProgressValue = "0";
    struct CinematicViewReport { float time = 0; EntityId actor = 0; std::set<EntityGUID> visible; };
    std::map<int, CinematicViewReport> m_cinematicViews;
    string m_cinematicLevel;
    float m_nextCinematicView = 0;
    float m_cinematicSearch = 0;
    std::vector<EntityId> m_cinematics;
    float m_lastCinematicView = 0;
    void UpdateCinematicViews();
    // The last save point: where the team respawns, and what each player carried there.
    struct SavedPlayer
    {
        std::vector<string> items;
        std::map<string, int> ammo;
        string current;
        // Who carried it: the channel survives a map change, the name a rejoin between levels.
        string name;
        // The vehicle and seat they were in, for a player who leaves and joins the running level again.
        EntityId vehicle = 0;
        TVehicleSeatId seat = 0;
        bool seatLeft = false;   // out of it since the last look, see UpdateAliveInventory
    };
    struct SavePoint
    {
        int count = 0;
        string name;
        Vec3 pos = Vec3(ZERO);
        Ang3 angles = Ang3(ZERO);
        // The moving platform the player stood on (Reckoning's Bravo Mag elevator) and the
        // position on it: the save follows the platform, as a reload would restore it.
        EntityId platform = 0;
        Vec3 onPlatform = Vec3(ZERO);
    };
    Vec3 SavedPosition() const;
    SavePoint m_save;
    std::map<int, SavedPlayer> m_aliveInventory;
    // The level's suit flow (modes added or removed, defects, cloak level), for a player who
    // joins or respawns after it: their new suit starts whole (Contact's broken suit).
    std::map<string, std::pair<string, string>> m_suitState;
    std::map<int, float> m_suitReplay;
    std::map<int, SavedPlayer> m_savedPlayers;
    // Carried from the last level by channel, until each player first spawns.
    static std::map<int, SavedPlayer> s_carried;
    // The same in a file, for CONTINUE in a later session and for a server started again (negative keys, found by name).
    void KeepTeamInventory(const char* map) const;
    void LoadTeamInventory();
    bool AwaitsName(CActor* actor);
    std::map<EntityId, float> m_nameWaits;
    SavedPlayer SaveInventory(CActor* actor) const;
    static void LogInventory(const char* what, const char* name, const SavedPlayer& saved);
    void Equip(CActor* actor);
    // The weapons the level lays out (items.xml), spawned by the server.
    void SpawnPlacedItems();
    bool m_itemsSpawned = false;
    void SpawnSceneItems();
    bool m_sceneItemsSpawned = false;
    bool m_equipmentDeferred = false;
    string m_staging;
    string m_airstrike; // the enabled targets, for a joining client
    std::map<string, string> m_areaStates; // gravity area GUID -> its last event
    std::vector<std::pair<string, string>> m_materialParams; // GUID|slot|sub|kind|param -> event arg, in the order set
    std::map<string, string> m_materials;                   // GUID -> material that a graph set
    std::vector<std::pair<string, string>> m_musicLogic;    // what the graph told the music, in the order set
    std::map<string, std::pair<int, bool>> m_nanoMaterials;
    struct Tracked { bool seen = false; QuatT sent; Quat target = Quat(IDENTITY); float relayEnd = 0; };
    std::map<EntityId, Tracked> m_tracked; // the last transform sent
    float m_nextTransform = 0;
    bool m_doorsTracked = false; // every AdvancedDoor is tracked once the level runs
    void UpdateTracked(int channel = 0);
    void SendRotation(EntityId entity, const Quat& from, const Quat& target, float time, int channel);
    struct Rotation { Quat from, target; float time = 0, elapsed = 0; };
    std::map<EntityId, Rotation> m_rotations; // client: turns in progress
    void UpdateRotations(float frameTime);
    // An NPC that leads the team (Coop:Escort): walks its path while a player keeps up.
    std::set<EntityId> m_escorts;
    void UpdateEscorts();
    struct SeatTransfer
    {
        EntityId vehicle = 0;
        TVehicleSeatId targetSeat = 0;
        float enterAt = 0.0f;
    };
    std::map<EntityId, SeatTransfer> m_seatTransfers;
    void UpdateSeatTransfers();
    // Players who joined again and still have to get their old seat back.
    struct SeatReturn
    {
        EntityId vehicle = 0;
        TVehicleSeatId seat = 0;
        float tryAt = 0;
        float giveUpAt = 0;
        bool again = false;   // only out and in again: nobody left, so it does not matter where the team is
    };
    mutable std::map<EntityId, SeatReturn> m_seatReturns;   // mutable: a respawn (GetSpawnLocation) adds to it
    void UpdateSeatReturns();
    void SendSeatChecks();
    // Vehicles that stand somewhere else than the level put them: the network tells their place only while they move.
    struct Parked { Vec3 first, pos; Quat turn; float since = 0, next = 0, jumped = 0; int sent = 0; bool moved = false, broken = false; };
    std::map<EntityId, Parked> m_parked;
    struct ParkedOff { int seen = 0, corrected = 0; Vec3 pos; };
    std::map<EntityId, ParkedOff> m_parkedOff;   // client
    void SendParkChecks();
    // Where everybody is, for a window that is far behind.
    void SendPlaceChecks();
    void CheckPlace(const string& name, const string& place);
    std::map<EntityId, int> m_placeOff;          // client: checks in a row with this player far off
    struct DownPlace { Vec3 pos = Vec3(ZERO); float at = -100; };
    std::map<EntityId, DownPlace> m_downPlace;   // client: where the server has the players who are down
    std::map<EntityId, int> m_seatOff;           // client: checks in a row with this player in another seat than on the server
    std::map<EntityId, float> m_seatedAgain;     // server: when this player was last seated again for another window
    // Who is in the game, under which name and how good their connection is: for the pause menu of every window.
    void SendPlayers();
public:
    void SetPlayerSuit(int channel, int suit) { m_playerSuits[channel] = suit > 0 && suit < 8 ? suit : 0; }
private:
    std::map<int, int> m_playerSuits;         // server: by channel, SplitLook::ESuit
    std::map<int, SplitChat::Limit> m_chatLimits;   // server: by channel
    std::map<int, string> m_playerNames;      // server: by channel, as their window has sent it
    std::map<int, int> m_quiet;               // server: seconds in a row without a sound from them
    // The same for players on foot who stand still.
    struct Standing { Vec3 pos; float since = 0, next = 0; int sent = 0; float quick = 0; };   // quick: until then just out of a vehicle, or moved by the game
    std::map<EntityId, Standing> m_standing;
    // Who has just got out of which vehicle (server), see UpdateGotOut.
    struct JustOut { EntityId vehicle = 0; float until = 0, next = 0; int moved = 0; };
    std::map<EntityId, JustOut> m_justOut;
    void UpdateGotOut();
    // Players outside the mission (server). until: no damage before; hit: the last one ForbiddenArea.lua wanted to give.
    struct AtEdge { float since = 0, until = 0, hit = 0, sent = 0; int shown = -1; bool hurt = false; };
    std::map<EntityId, AtEdge> m_atEdge;
    bool EdgeHurts(EntityId player);
    void UpdateEdge();
    std::map<EntityId, ParkedOff> m_standingOff;   // client
    void SendStandChecks();
    void CheckStanding(const string& name, const string& place);
    void CheckParked(const string& guid, const string& place);
    void CheckOwnSeat(const string& name, const string& state);
    int m_seatMismatches = 0;
    IVehicle* FreeTeamVehicle(CActor& actor, IVehicle* except) const;
    bool m_vehicleLockFilter = false;
    bool m_localVehicleLockFilter = false;
    bool m_appliedVehicleLockFilter = false;
    void UpdateVehicleLockFilter();
    int m_playerCollider = 0;
    std::map<string, int> m_actorColliders; // placed actor GUID -> last FlowGraph collider request
    // The local player is held in place by the level (Game:PlayerStaging).
    bool m_localStaged = false;
    // The server's team shares one locked seat (Game:PlayerStaging with LockPlayer).
    bool m_serverSeated = false;
    std::set<EntityId> m_seatFrozen;
    // Players sharing a locked seat or held by a NO_PLAYER scene do not step their physics.
    void UpdateSeatFreeze();
    void ApplyPlayerColliders(int mode);
    bool m_teamEquipped = false;
    bool m_disarmed = false;
    bool m_levelEnding = false;
    float m_teamSince = -1;
    // The client's screen fade, as CrysisFX:ScreenFader draws it.
    struct Fade
    {
        ColorF from = ColorF(0, 0, 0, 0), to = ColorF(0, 0, 0, 0);
        float time = 0, duration = 0;
        bool active = false, used = false;
        ColorF Current() const;
    } m_fade;
    void ApplyFade(const string& direction, const string& arg);
    void DrawFade(float frameTime);
    void ApplyCameraShake(const string& values);
    void ApplyItemAnimation(const string& animation, bool busy);
    bool Campaign() const;
    void UpdateWipeTest(float frameTime);
    int m_wipeTestStep = 0;
    float m_wipeTestTimer = 0;
    // -coop_revivetest: revive, then a bleed-out, then the wipe test's team death.
    void UpdateReviveTest(float frameTime);
    int m_reviveTestStep = 0;
    float m_reviveTestTimer = 0, m_reviveTestSince = 0;
    void RestoreSavedInventory(CActor* actor);
    Vec3 SpawnOrigin(IEntity* spawn) const;
    CCoopLobby m_lobby;
    CCoopVisibility m_visibility;
    CCoopReadability m_readability;
    CCoopAliens m_aliens;
    CCoopWarrior m_warrior;
    CCoopCombat m_combat;
    CCoopAIActivation m_aiActivation;
    CCoopVTOL m_vtols;
    CCoopObjectives m_objectives;
    CCoopRadar m_radar;
    CCoopRevive m_revive;
    void RequestSkipVote(int id, bool vote = true);
    void ReceiveSkipVote(int channel, int id, bool vote);
    void UpdateSkipVote();
    void PublishSkipVote();
    int m_voteId = 0, m_voteCount = 0, m_voteEligible = 0;
    bool m_voteActive = false, m_voteSkipped = false, m_voted = false;
    bool m_inputListening = false;
    std::set<int> m_votePlayers, m_voteChannels;
    std::set<int> m_voteAudience;   // everybody connected; m_votePlayers = those who can press something
    std::set<int> m_voteAway;       // channels of players whose pad is off
    int m_inputSent = -1;           // client: what it last told the server about its pad
    string m_voteMissing;
    int m_skipTestRole = 0, m_skipTestStep = 0;
    float m_voteStartedAt = 0;
    float m_skipFallTestAt = -1;
    // F5 held since then casts this client's vote (-1: not held).
    float m_skipHeldSince = -1;
    int m_skipHeldId = 0;
    // Visible frames a pending HUD break has waited (-1: none pending).
    int m_hudBreakFrames = -1;
    // The level broke the HUD and has not rebooted it: a respawn shows it whole again.
    bool m_hudIsBroken = false;
    bool m_localWasDead = false;
    float m_hudRebreakAt = -1;
    // A team fail broke every HUD on its way (Exodus' deserting): repaired at the restart.
    bool m_failRepairHud = false;
    float m_creditsLeaveAt = 0;     // after this player's own skip: leave once the request has gone out
    bool m_creditsSkipped = false;   // a skip by any player ends the credits for all
    float m_creditsStart = 0;   // client: when the end credits began (0 = not running)
    float m_cycleSpeed = -1; // the mission speed multiplayer's day cycle runs at (server)
    void UpdateHudBreak();
    void UpdateVehicleSweep();
    void UpdateHealthSync();
    void LogTankState(const char* side);
    std::map<string, float> m_lockedVehicles; // server: name -> when to tell the clients again
    std::set<EntityId> m_hiddenMounts;        // client: mounted guns hidden with their vehicle
    float m_nextVehicleSweep = 0;
    // Each playing scene's screen effects as it started; a skipped one gets them back.
    std::map<string, std::vector<float>> m_sceneScreens;
    std::vector<float> m_sceneScreenRestore;
    // After the restore: a full-screen blur a skipped scene left behind is cleared for a while
    // (Awakening's punch blur, whose Enter the skip flushes after the scene's cancel).
    std::vector<float> m_sceneScreenWatch;
    float m_sceneScreenWatchUntil = -1;
    float m_sceneScreenWatchLog = 0;
    float m_sceneScreenUntil = -1;
    void UpdateSceneScreen();
    void UpdateRespawn(float frameTime);
    void UpdateCorpses();
    void ApplyRetiredCorpses();
    std::set<EntityId> m_pendingCorpses;
    struct Corpse { float diedAt; bool cleaned = false; };
    std::map<EntityId, Corpse> m_corpses;
    float m_nextCorpseCheck = 0;
    void UpdateIsland();
    void UpdateTimeOfDay(float frameTime);
    void UpdateServerTimeOfDay(float frameTime);
    void UpdateClientTimeOfDay(float frameTime);
    void UpdateFlowHold();
    void StartAwayFromBeach();
    void UpdateSceneTeam(bool entering = false);
    void HideSceneEntity(IEntity* entity, std::set<EntityId>& hidden);
    void RestoreSceneEntities(const std::set<EntityId>& hidden, bool releasing = false);
    void UpdateSceneClock();
    void UpdatePlatformRide();
    void UpdateSceneHold();
    void UpdateSceneFreeze();
    struct SceneAnchor { Vec3 pos = Vec3(ZERO); float since = 0; };
    std::map<EntityId, SceneAnchor> m_sceneAnchors;
    void UpdateVehicleUse();
    bool BoardVehicle(CActor& actor, IVehicle& vehicle);
    bool m_vehicleUseHeld = false;
    EntityId m_boardVehicle = 0;   // aimed at when use was pressed: asked for a seat if the game gives none
    float m_boardAt = 0;
    void UpdateAutoRespawn();
    void UpdateGonePlayers();
    std::set<EntityId> m_seenPlayers;
    std::map<int, float> m_deadSince;
    std::map<int, int> m_deadTries;
    int m_sceneHoldCount = 0;
    bool m_sceneFrozen = false;
    float m_sceneWalkProbeAt = -1;
    int m_sceneWalkProbeStep = 0;
    float m_sceneCaptureAt = 0;
    unsigned m_sceneCaptureFrame = 0;
    Vec3 m_sceneWalkProbePos = Vec3(ZERO);
    EntityId m_rideEntity = 0;
    bool m_localZeroG = false;
    bool m_localLinkHidden = false;
    string m_teamLink, m_teamLinkOptions;
    std::map<string, string> m_sequenceStarts;
    void SendPlayerLink(int channel);
    void ApplyPlayerLink(const string& target, const string& options);
    std::map<EntityId, Vec3> m_scenePropPos;
    void SkipPreGame();
    void UpdateFlowLines();
    ISound* PlayFlowLine(const string& sound, const string& speaker);
    void StopFlowLines(int session);
    void PlayFlowDialog(const string& name, const string& arg);
    void UpdateFlowDialogs();
    void SendDialog(int session, int channel);
    void UpdateUse();
    void UpdateReinforcementFlares();
    // Client presentation only. Keep slot visibility, physics and item selection
    // under their normal owners; suppress their render nodes during any scene.
    std::map<EntityId, IRenderNode*> m_sceneRenderNodes;
    std::set<EntityId> m_noDrawActors; // scene actors the server disabled (CoopNoDraw)
    bool m_sceneTeamHidden = false;
    bool m_coop = false;
    bool m_flowHold = false;
    bool m_flowOpeningDone = false;
    float m_flowSplashTime = 0;
    float m_flowSplashLeaveTime = 0;
    // speaker: whose mouth the line follows while it plays; obstruction: the direct
    // obstruction last logged for it (diagnostics outside menu games).
    struct FlowVoice { _smart_ptr<ISound> sound; float since; bool subtitle; bool reported; int session; bool own; EntityId speaker; float obstruction; };
    std::vector<FlowVoice> m_flowVoices; // lines playing now; several speakers may talk at once
    // Server: the dialogs Coop:PlayDialog plays, for a joining client. line: the next to start.
    struct ServerDialog { string name, actors; int line; };
    std::map<int, ServerDialog> m_serverDialogs;
    // Client: dialog scripts this client plays (CDialogSession): a line's voice waits until
    // it starts (voice), then the next follows its length and delay (next).
    struct ClientDialog { int session; string name; std::vector<string> actors; int line; float next; _smart_ptr<ISound> voice; float timeout; };
    std::vector<ClientDialog> m_clientDialogs;
    IFlowGraphPtr m_cameraShake; // the engine's Camera:CameraShake, run for this client's view
    TFlowNodeId m_cameraShakeNode = InvalidFlowNodeId;
    string m_sceneClock;
    float m_sceneStart = 0, m_sceneHold = 0;
    bool m_island = false;
    int m_timeOfDayPhase = -1;
    float m_timeOfDaySampleTimer = 0;
    float m_timeOfDayAdvanced = -1;
    float m_timeOfDayLast = 0;
    float m_timeOfDayPublishTimer = 0;
    bool m_timeOfDayStarted = false;
    bool m_timeOfDayJump = false, m_timeOfDayForce = false;
    float m_timeOfDaySentHour = 0;
    int m_timeOfDaySentSpeed = INT_MIN, m_timeOfDaySentStart = INT_MIN, m_timeOfDaySentEnd = INT_MIN;
    int m_timeOfDayEngineTicks = 0, m_timeOfDayOwnTicks = 0;
    int m_timeOfDaySequence = -1;
    int m_timeOfDayTargetValue = INT_MIN;
    float m_timeOfDayTarget = 0, m_timeOfDayTargetAt = 0;
    int m_moonSequence = -1;
    ITimeOfDay::SAdvancedInfo m_missionClock = {};
    bool m_missionClockKnown = false;
    string m_missionClockLevel;
    int m_missionClockRestored = 0;
    int m_islandStage = -1;
    int m_rallyPlayers = 0;
    int m_drawnIslandStage = -1;
    int m_drawnRallyPlayers = -1;
    int m_team = 0;
    int m_progress = -1;
    EntityId m_enemies[3] = {};
    bool m_dead[3] = {};
    float m_sampleTimer = 0;
    class CHUD* m_hud = nullptr;
    int m_drawnProgress = -1;
    int m_checkpoint = -1;
    int m_retry = 0;
    int m_drawnCheckpoint = -1;
    int m_drawnRetry = -1;
    bool m_retryShown = false;
    float m_wipeTimer = -1;
    bool m_rollbackStarted = false;
    bool m_restorePending = false;
    std::set<int> m_joinedChannels;
    std::set<int> m_retryChannels;
    // Channels in the game but not yet in the team, and since when (UpdateJoins).
    std::map<int, float> m_enteredChannels;
    void UpdateJoins();
    // The start hold: -1 undecided, 1 holding, 0 released.
    mutable int m_startHold = -1;
    float m_startHoldSince = -1;
    std::set<int> m_startHoldEntered;
    int m_startHoldShown = -1;
    bool m_holdCameraSet = false;
    Vec3 m_holdCameraPos = Vec3(0, 0, 0);
    Ang3 m_holdCameraAngles = Ang3(0, 0, 0);
    std::set<int> ExpectedChannels() const;
    void HoldSpectator(CActor* actor, bool move);
    void UpdateStartHold();
    void DrawStartHold();
    std::set<EntityId> m_pendingEquipment;
    // Where the level placed each co-op spawn; a blocked one is moved near it.
    mutable std::map<EntityId, Vec3> m_spawnOrigins;
    // How far from its point a spawn may go, tried in this order (GetSpawnLocation).
    enum class SpawnSearch { NearLevel, FarLevel, NearSlope, FarSlope, TeammateLevel, TeammateSlope, Unchecked, Count };
    bool PlaceSpawn(EntityId playerId, IEntity* spawn, const Vec3& home, SpawnSearch search) const;
    bool PlaceSpawnAround(EntityId playerId, IEntity* spawn, const Vec3& home, bool level, bool far, bool floor) const;
};

// Passes a scene's start or end to the client copies of its graph (CoopFlow.cpp).
void CoopSceneEvent(const string& sequence, bool started, bool aborted);
void CoopClientRelay(const string& relay, const string& value);
