#pragma once
#include <IEntity.h>
#include <ISerialize.h>
#include "HUD/GameFlashAnimation.h"
#include <map>
#include <set>

class CActor;
class CCoopRules;
class CHUD;
class CPlayer;
struct SInputEvent;

// A player whose health would reach zero goes down instead: prone where they fell,
// unable to move, fire or be seen by the AI. A teammate who holds the use key beside
// them for ReviveTime gets them back up; after BleedTime nobody did, they die and
// respawn at the last save point as before. When no teammate is left standing, the
// downed die at once and the team wipe follows. The server decides everything; each
// player's state reaches every peer as synched entity values.
class CCoopRevive
{
public:
    static constexpr float BleedTime = 20.0f;
    static constexpr float ReviveTime = 3.0f;
    // How close a teammate must stay to their downed mate (the server allows a little more).
    static constexpr float ReviveReach = 2.5f;
    // The share of full health a revived player gets back.
    static constexpr float ReviveHealth = 0.3f;
    // No damage for a moment after getting up, so the same burst does not put them down again.
    static constexpr float ReviveGrace = 3.0f;
    // Health held while down: the network sends health in 8 bits over -1..100 ('hlth'),
    // so 1 reaches clients as 0.98 and reads as dead there.
    static constexpr int DownedHealth = 5;

    struct HoldParams
    {
        EntityId target = 0;
        bool hold = false;
        void SerializeWith(TSerialize ser) { ser.Value("target", target, 'eid'); ser.Value("hold", hold); }
    };

    // Any peer: the player is down.
    static bool Downed(EntityId player);
    // Server: back on their feet at once (a scene or a ride takes the whole team along).
    static void GetUp(EntityId player);
    // Server, for test logs: "down", "revived" (the first seconds back up) or "none".
    static const char* Protection(EntityId player);
    // Server: damage that would otherwise kill (a water or exhaust trigger) is lethal while set.
    struct ForceDeath
    {
        ForceDeath() { ++s_forceDeath; }
        ~ForceDeath() { --s_forceDeath; }
    };

    ~CCoopRevive();
    // Server.
    void UpdateServer(float frameTime, CCoopRules& rules);
    // A respawn (also at a new level, where the player can keep its entity id) stands up for good.
    void OnRevived(EntityId player) { OnKilled(player); }
    void ReceiveHold(int channel, const HoldParams& params, CCoopRules& rules);
    void OnKilled(EntityId player);
    // Client.
    void UpdateClient(float frameTime, CCoopRules& rules, CHUD* hud);
    void OnInputEvent(const SInputEvent& event);
    // Client: the use key or button is held.
    bool UseHeld() const { return m_useHeld; }

private:
    // Lua: ProcessActorDamage for players (CoopCombat.cpp).
    static int ScriptDownPlayer(IFunctionHandler* handler);
    static int ScriptAbsorbs(IFunctionHandler* handler);
    bool DownPlayer(CActor* actor, CCoopRules& rules);
    void Finish(EntityId player, CCoopRules& rules, bool revived, const char* reason);
    void Clear(EntityId player);
    void Publish(EntityId player, int seconds, int percent);
    bool CanRevive(CActor* actor) const;
    bool TeamStanding(CCoopRules& rules, EntityId except) const;

    struct Down
    {
        float bleed = 0;
        float progress = 0;
        Vec3 anchor = Vec3(ZERO);
        int sentSeconds = -1, sentPercent = -1;
        // The hit that put them down; a bleed-out is their death.
        EntityId shooter = 0, weapon = 0;
        int hitType = 0;
    };
    std::map<EntityId, Down> m_down;
    // Hit for the last time in a seat: they get out first and go down beside the vehicle, when the windows have seen it.
    struct Leaving { float since = 0; Down hit; };
    std::map<EntityId, Leaving> m_leaving;
    bool LeaveSeat(CActor* actor, CCoopRules& rules);
    void UpdateLeaving(CCoopRules& rules);
    // Just revived: takes no damage until this time.
    std::map<EntityId, float> m_grace;
    // The downed player each reviving channel holds the use key over.
    std::map<int, EntityId> m_holds;
    bool m_scriptInstalled = false;
    static int s_forceDeath;
    static CCoopRevive* s_server;
    static CCoopRules* s_rules;

    // Client.
    bool m_localDowned = false;
    bool m_noMoveSet = false, m_noGrenadesSet = false;
    void ReleaseFilters();
    bool m_useHeld = false;
    bool m_unholsterPending = false;
    float m_unholsterWait = 0;
    EntityId m_sentTarget = 0;
    std::set<EntityId> m_seenDowned;
    // The prompt to revive the teammate within reach, at the crosshair.
    string m_promptText;
    bool m_promptShown = false;
    void ShowPrompt(CHUD* hud, const string& text);
    bool m_vehiclePrompt = false;
    // The grenade detector marks the nearest downed teammate (while down, the nearest standing one);
    // the data download bar shows a revive in progress to both players.
    CGameFlashAnimation m_marker, m_progress, m_panel;
    CHUD* m_flashHud = nullptr;
    bool m_markerShown = false;
    string m_markerLabel;
    string m_progressText;
    float m_progressValue = 0;
    int m_progressSent = -1;
    void UpdateFlash(CHUD* hud);
    void UpdateMarker(CPlayer* local, IEntity* target, const string& label);
    void UpdateProgress(const string& text, int percent, float frameTime);
    string m_panelStatus;
    int m_panelSeconds = -1;
    void UpdatePanel(bool shown, int seconds, int percent);
    bool UseKey(const SInputEvent& event) const;
    // -coop_revivetest: the use key this client presses as a player would.
    int m_testSeen = 0;
    bool m_testPressed = false;
    float m_testAnimNext = 0;
    void LogTestAnimation();
    void UpdateTestKey(EntityId target);
};
