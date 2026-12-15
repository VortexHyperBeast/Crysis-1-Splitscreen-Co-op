#pragma once

#include <vector>

struct SCoopServerEntry
{
    string id;
    string ip;
    int port = 64087;
    string stunIp;
    int stunPort = 0;
    string localIp;
    string natType;
    bool upnpOk = false;
    string serverName;
    string mapName;
    string chapterName;
    int difficulty = 2;
    int playerCount = 1;
    int maxPlayers = 4;
    bool hasPassword = false;
    string version;
    string country;
    string city;
    int lastHeartbeat = 0;
};

class CCoopMaster
{
public:
    static void Init();
    static void Shutdown();
    static void Update(float dt);

    // Host announce / heartbeat operations:
    static void Announce(int port, const char* serverName, const char* mapName, const char* chapterName,
        int difficulty, int playerCount, int maxPlayers, bool hasPassword);
    static void Remove(int port, const char* sessionKey = nullptr);
    static void TriggerImmediateHeartbeat();

    // Client query operations:
    static void RequestRefresh();
    static bool IsRefreshing();
    static bool HasNewList();
    static std::vector<SCoopServerEntry> GetServers();
    // Blocking fresh query (worker threads only); also updates the cached list and public IP.
    static bool FetchServersNow(std::vector<SCoopServerEntry>& outServers, int timeoutMs);
    static string GetPublicIp();

    static bool IsAnnounceEnabled();
};
