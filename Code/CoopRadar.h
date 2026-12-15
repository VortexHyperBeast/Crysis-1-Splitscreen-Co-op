#pragma once
#include <IEntity.h>
#include <ISerialize.h>
#include <map>
#include <set>
#include <vector>

class CCoopRules;
class CHUD;
struct SAIDetectionLevels;

// The campaign radar reads the AI: which NPCs are hostile, how alert they are,
// and how much the player is detected (the threat bar beside the compass). On a
// co-op client there is no AI, so the server sends what the radar would read,
// and the level's radar jammer (HUD:RadarJammer), as it changes.
class CCoopRadar
{
public:
    // A known AI entity: hostile to the players, a vehicle (state of its AI driver), alertness 0..2.
    enum { Known = 1, Hostile = 2, Vehicle = 4, Driven = 8, AlertShift = 4 };
    struct AIParams
    {
        enum { MaxEntries = 32 };
        std::vector<EntityId> ids;
        std::vector<uint8> states;
        void SerializeWith(TSerialize ser);
    };
    struct ThreatParams
    {
        // SAIDetectionLevels in percent: puppet exposure, puppet threat, vehicle exposure, vehicle threat.
        uint8 levels[4] = {};
        // The server's g_difficultyLevel: below Delta, an aggressor stays on the radar.
        uint8 difficulty = 0;
        bool operator==(const ThreatParams& other) const { return !memcmp(levels, other.levels, sizeof(levels)) && difficulty == other.difficulty; }
        void SerializeWith(TSerialize ser);
    };
    struct JammerParams
    {
        EntityGUID guid = 0;
        float radius = 0;
        void SerializeWith(TSerialize ser);
    };

    // Server
    void UpdateServer(CCoopRules& rules);
    void SendSnapshot(CCoopRules& rules, int channel);
    void SetJammer(CCoopRules& rules, IEntity* entity, float radius);
    void Tag(CCoopRules& rules, EntityId target);

    // Client
    void Receive(const AIParams& params);
    void Receive(const ThreatParams& params) { m_threat = params; }
    void Receive(const JammerParams& params) { m_jammer = params; m_jammerDirty = true; }
    void UpdateClient(CHUD* hud);
    void InvalidateHUD() { m_hud = nullptr; }
    bool State(EntityId id, int& state) const;
    void DetectionLevels(SAIDetectionLevels& levels) const;
    int Difficulty() const { return m_threat.difficulty; }

private:
    std::map<EntityId, uint8> m_states; // server: last sent; client: received
    std::map<int, ThreatParams> m_sentThreat;
    std::set<EntityId> m_tagged;
    float m_nextUpdate = 0;
    ThreatParams m_threat;
    JammerParams m_jammer;
    bool m_jammerDirty = false;
    CHUD* m_hud = nullptr;
};

// Entry points for the SDK's radar (cmake/PatchObjectives.cmake).
namespace CoopRadar
{
// A co-op client's radar reads the server's AI.
bool Remote();
// Known AI entity on a co-op client; false elsewhere.
bool State(EntityId id, int& state);
bool UnknownEnemy(EntityId id);
void DetectionLevels(SAIDetectionLevels& levels);
// SP: once aggroing the player, an enemy is added permanently, except on Delta.
bool KeepsAggressors();
}
