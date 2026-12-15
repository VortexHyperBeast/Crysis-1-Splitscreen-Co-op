#pragma once

#include <vector>

class CMPHub;

// Runs a menu-hosted game: the campaign logic needs the headless server, so
// hosting starts one beside this client and connects to it.
class CCoopMenu
{
public:
    void Init();
    void Update();
    void OnDisconnected(int cause);
    void Shutdown();
    // False leaves a rotation that is not a co-op start to the original listen server.
    bool Host(struct ILevelRotation* rotation, CMPHub* hub);

    // Shown instead of the engine's terse messages when a join cannot reach the host.
    static char UnreachableText[1024];
    // Gives the loaded menus the co-op texts in the game's language (CoopText).
    static void ProvideTexts();
    // Starts are the campaign chapters, in mission order.
    static const char* StartId(int index);
    static const char* StartName(const char* id);
    static const char* StartDescription(const char* id);
    // This machine's address while it hosts, for the lobby; empty otherwise.
    string HostAddress() const;
    // Fills the co-op screen that replaces Create Game in the menu.
    static void ShowStarts(struct IFlashPlayer* player);
    // The screen's "Show kills" box, kept in the profile (Coop.ShowKills).
    static bool HostShowKills();
    static void SetHostShowKills(bool show);

private:
    static string LocalAddress();
    void StopServer();
    void Failed(const char* message);
    bool ServerReady();
    void UpdateScript();

    void* m_job = nullptr;
    void* m_process = nullptr;
    CMPHub* m_hub = nullptr;
    int m_port = 0;
    float m_startedAt = 0;
    float m_nextPoll = 0;
    bool m_starting = false;
    string m_gameRoot;
    string m_serverLog;
    string m_sessionKey;
    long m_logOffset = 0;

    // -coop_menuscript drives the real menu from a file in tests.
    std::vector<string> m_script;
    size_t m_scriptLine = 0;
    float m_scriptWait = 0;
    string m_capturePath;
    int m_clickX = 0, m_clickY = 0, m_clickStep = 0;
};
