#pragma once
#include <map>
#include <vector>

class CCoopRules;
class CHUD;

// Campaign objectives belong to the server, including on a headless server.
// The clients render them with the original HUD mission objective system.
class CCoopObjectives
{
public:
    struct Params
    {
        enum { Objective, Main, Goal, Radar };
        int kind = Objective, status = 0;
        string id, targetName;
        EntityGUID targetGuid = 0;
        bool silent = true;
        void SerializeWith(TSerialize ser);
    };
    void SetStatus(CCoopRules& rules, const char* id, int status, bool silent);
    void SetEntity(CCoopRules& rules, const char* id, EntityId entity);
    void SetMain(CCoopRules& rules, const char* id, bool goal);
    void SetRadar(CCoopRules& rules, IEntity* entity, int bit, bool enabled);
    int GetStatus(const char* id) const;
    std::vector<string> Ids() const { std::vector<string> ids; for (const auto& entry : m_states) ids.push_back(entry.first); return ids; }
    const char* GetMain() const { return m_main.empty() ? m_goal.c_str() : m_main.c_str(); }
    void SendSnapshot(CCoopRules& rules, int channel) const;
    void Receive(const Params& params);
    void UpdateClient(CHUD* hud);
    void InvalidateHUD() { m_hud = nullptr; }
private:
    struct State
    {
        Params value;
        bool notify = false, dirty = true;
        float doneAt = -1000;   // when it was last completed
    };
    std::map<string, State> m_states;
    std::map<string, State> m_radar;
    string m_main, m_goal;
    bool m_mainDirty = false, m_goalDirty = false;
    CHUD* m_hud = nullptr;
};

// SDK script and flow-node entry points. Consume local script resets too:
// a client's MissionObjective entity must never overwrite the server's state.
namespace CoopObjectives
{
bool Active();
bool SetStatus(const char* id, int status, bool silent);
bool SetEntity(const char* id, EntityId entity);
bool SetMain(const char* id, bool goal);
int GetStatus(const char* id);
const char* GetMain();
}
