#pragma once
#include <set>
#include <vector>

class CCoopRules;

// A menu-hosted game waits here until every connected player is ready. The
// server holds the opening; each client shows the co-op screen's lobby view
// in the in-game menu.
class CCoopLobby
{
public:
    enum EState { eState_Loading, eState_Waiting, eState_Ready };
    void Init();
    // Server: true while the opening must not start.
    bool Waiting() const { return m_enabled && !m_done; }
    // Server: the team was gathered here (a menu-hosted game), however many readied.
    bool Started() const { return m_enabled && m_done; }
    bool ClientWaiting() const { return m_known && !m_done; }
    void UpdateServer(CCoopRules& rules);
    void OnReady(int channel, bool ready);
    // Client: rows are "name\x1fstate" separated by "\x1e".
    void OnState(const string& start, const string& rows, int self, bool done);
    void UpdateClient(CCoopRules& rules);

private:
    void Publish(CCoopRules& rules, const std::vector<int>& channels, const string& rows);

    bool m_enabled = false;
    bool m_done = false;
    string m_start;
    std::set<int> m_ready;
    string m_published;
    float m_nextPublish = 0;
    float m_shortSince = -1;   // server: everyone here is ready, but a window is missing

    bool m_known = false;
    bool m_selfReady = false;
    bool m_dirty = false;
    bool m_shown = false;
    string m_rows;
    bool m_lanOpened = false;
    bool m_screenSeen = false;
    bool m_restorePage = false;
    bool m_resumeDisabled = false;
    float m_nextOpen = 0;
    float m_loadedSince = 0;
    float m_nextAutoReady = 0;
};
