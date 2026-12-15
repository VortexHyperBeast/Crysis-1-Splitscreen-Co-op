#pragma once

struct SCoopServerEntry;

struct SCoopNatInfo
{
    string stunIp;
    int stunPort = 0;
    string localIp;
    string natType; // "direct", "cone", "symmetric", or ""
    string sessionKey;
    string serverId;
    string upnpGateway;
    string upnpWanIp;
    bool upnpMapped = false;
    bool upnpDirectOk = false; // UPnP mapped AND router WAN IP is public (not CGNAT/private)
    bool cgnatDetected = false;
};

class CCoopNat
{
public:
    static void Init();
    static void Update(float dt);
    static void OnDisconnected(int cause);
    static void Shutdown();

    // Server side: UPnP port mapping + STUN discovery + UDP hole-punching relay.
    static void EnsureHostStarted(int svPort);
    static void StopHost();
    static bool IsHostRunning();
    static void SetAnnouncedServerId(const string& serverId);
    static void SetHostFull(bool isFull);
    static SCoopNatInfo GetHostInfo();
    static string GetOrCreateSessionKey();
    static string GenerateSessionKey();

    // Host client process helper: cleans router UPnP mapping when stopping a menu-hosted server.
    static void UpnpRemovePortAsync(int port);

    // Client side: smart connect (LAN / STUN hole-punch / TURN relay fallback / direct).
    static void ConnectToMasterServer(int oneBasedIndex, unsigned int fallbackIpNetOrder, int fallbackPort);
    static void ConnectToAddress(const char* addressText);
    static void ConnectToServerEntry(const SCoopServerEntry& server);
    static void StopClientBridge();

    static bool IsUpnpEnabled();
    static bool IsNatEnabled();
    static bool IsForceNatEnabled();
};
