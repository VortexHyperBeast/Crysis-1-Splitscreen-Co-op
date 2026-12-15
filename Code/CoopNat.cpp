#include "StdAfx.h"
#include "CoopNat.h"
#include "CoopMaster.h"
#include "BuildInfo.h"
#include "Game.h"

#undef GetCommandLine
#undef GetUserName
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>

#include <stdint.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <algorithm>
#include <string>
#include <vector>

#ifndef SIO_UDP_CONNRESET
#define SIO_UDP_CONNRESET _WSAIOW(IOC_VENDOR, 12)
#endif

namespace
{

constexpr uint32_t StunMagicCookie = 0x2112A442u;
constexpr uint16_t TurnChannelNumber = 0x4001u;
constexpr int MaxHostPeers = 16;
constexpr int MaxUnpunchedPerIp = 4;
constexpr DWORD HostPeerIdleTimeoutMs = 60000;
constexpr DWORD HostPeerUnpunchedTimeoutMs = 12000;
constexpr DWORD StunKeepaliveIntervalMs = 15000;
constexpr DWORD PeerKeepaliveIntervalMs = 10000;
// A connected peer silent this long may have a new NAT mapping: re-punch it (and accept it from a new IP).
constexpr DWORD RepunchSilenceMs = 3000;
constexpr DWORD RepunchBurstMs = 10000;
constexpr DWORD RepunchGiveUpMs = 60000;
constexpr DWORD UpnpLeaseSeconds = 3600;
constexpr DWORD UpnpRenewIntervalMs = 1800000; // 30 minutes
constexpr DWORD HostPollIntervalMs = 2000;
// Longest `poll_ms` the master may set for a non-full host on HTTP polling fallback.
// Joining clients read `host_poll_ms` from /api/nat/punch (0 when pushed over WebSocket) and fall back to this cap.
constexpr DWORD HostPollMaxHintMs = 6000;
constexpr DWORD HostPollFullIntervalMs = 15000;
constexpr DWORD HostPollMaxBackoffMs = 30000;
constexpr DWORD HostWsPingIntervalMs = 30000;
constexpr DWORD HostWsPongTimeoutMs = 10000;
constexpr DWORD HostWsRetryFromPollMs = 60000;
constexpr size_t HostWsMaxMessageBytes = 65536;

#pragma pack(push, 1)
struct SNatCtrlPacket
{
    char magic[8];  // "COOPNAT\0"
    uint32_t token; // network byte order
    uint8_t kind;   // 1=REQ, 2=ACK, 3=KEEP
    uint8_t pad[3];
};
#pragma pack(pop)

constexpr uint8_t CtrlReq = 1;
constexpr uint8_t CtrlAck = 2;
constexpr uint8_t CtrlKeep = 3;

struct SUpnpGateway
{
    bool valid = false;
    string controlHost;
    int controlPort = 80;
    string controlPath;
    string serviceType;
    string localIp;
    string wanIp;
    bool isCgnat = false;
    bool isPrivateWan = false;
    bool permanentLease = false;
};

struct SPunchRequest
{
    string clientIp;
    int clientPort = 0;
    string clientNat;
    uint32_t token = 0;
};

struct SHostPeer
{
    bool active = false;
    bool punched = false;
    bool spraySymmetric = false;
    uint32_t token = 0;
    sockaddr_in remoteAddr = {};
    int initialPort = 0;
    SOCKET localSock = INVALID_SOCKET;
    uint16_t localPort = 0;
    DWORD createdTick = 0;
    DWORD lastRecvTick = 0;
    DWORD lastPunchTick = 0;
    DWORD lastKeepTick = 0;
    bool repunching = false;
    sockaddr_in repunchAddr = {};
    DWORD repunchTick = 0;
};

struct STurnCreds
{
    bool available = false;
    string host;
    int port = 3478;
    string username;
    string credential;
};

struct STurnState
{
    bool active = false;
    bool bound = false;
    sockaddr_in serverAddr = {};
    string username;
    string realm;
    string nonce;
    uint8_t ha1[16] = {};
    string relayIp;
    int relayPort = 0;
    sockaddr_in peerAddr = {};
    uint16_t channel = TurnChannelNumber; // a channel cannot be rebound to another peer, so a moved host gets the next one
    DWORD lastRefreshTick = 0;
};

// Shared state
CRITICAL_SECTION s_lock;
bool s_lockInit = false;

ICVar* s_cvarUpnp = nullptr;
ICVar* s_cvarNat = nullptr;
ICVar* s_cvarNatForce = nullptr;

// Host state
bool s_hostRunning = false;
volatile LONG s_hostStop = 0;
volatile LONG s_hostFull = 0;
volatile LONG s_hostPollWake = 0;
volatile LONG s_hostInBackoff = 0;
int s_hostSvPort = 0;
HANDLE s_hostUdpThread = nullptr;
HANDLE s_hostCtrlThread = nullptr;
SOCKET s_hostExtSock = INVALID_SOCKET;
SUpnpGateway s_upnpGateway;
SCoopNatInfo s_hostInfo;
std::vector<SPunchRequest> s_pendingPunches;
bool s_natNotifyPending = false;
string s_hostSignalMode = "off";

// Client state
volatile LONG s_clientStop = 0;
volatile LONG s_clientGen = 0; // bumped by StopClientBridge so a superseded lookup thread does not connect
HANDLE s_clientThread = nullptr;
SOCKET s_clientExtSock = INVALID_SOCKET;
SOCKET s_clientLocalSock = INVALID_SOCKET;
string s_pendingConnectCmd;
string s_clientStatus = "idle";
DWORD s_mainThreadId = 0;
std::vector<string> s_logQueue;

// Worker-thread CryLogAlways lines do not reach the client game's log; NAT threads queue them for CCoopNat::Update.
void NatLog(const char* format, ...)
{
    char line[1024];
    va_list args;
    va_start(args, format);
    vsnprintf_s(line, sizeof(line), _TRUNCATE, format, args);
    va_end(args);
    if (!s_lockInit || GetCurrentThreadId() == s_mainThreadId)
    {
        CryLogAlways("%s", line);
        return;
    }
    EnterCriticalSection(&s_lock);
    if (s_logQueue.size() < 256) s_logQueue.push_back(line);
    LeaveCriticalSection(&s_lock);
}

// ---------------------------------------------------------------------------
// Utility helpers
// ---------------------------------------------------------------------------

std::wstring ToWide(const char* utf8)
{
    if (!utf8 || !*utf8) return L"";
    int req = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, nullptr, 0);
    if (req <= 0) return L"";
    std::wstring res(req - 1, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8, -1, &res[0], req);
    return res;
}

uint32_t RandomU32()
{
    uint32_t val = 0;
    if (BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(&val), sizeof(val), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0 || val == 0)
    {
        val = (GetTickCount() * 2654435761u) ^ (GetCurrentProcessId() << 16) ^ (GetCurrentThreadId() << 8) ^ 0x5A3C19E7u;
        if (val == 0) val = 1;
    }
    return val;
}

void RandomBytes(uint8_t* dst, size_t len)
{
    if (BCryptGenRandom(nullptr, dst, static_cast<ULONG>(len), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0)
    {
        for (size_t i = 0; i < len; ++i)
            dst[i] = static_cast<uint8_t>(RandomU32() & 0xFF);
    }
}

unsigned LocalSocketPort(SOCKET s)
{
    sockaddr_in addr = {};
    int len = sizeof(addr);
    return getsockname(s, reinterpret_cast<sockaddr*>(&addr), &len) == 0 ? ntohs(addr.sin_port) : 0u;
}

void ConfigureUdpSocket(SOCKET s, bool nonBlocking)
{
    BOOL disableConnReset = FALSE;
    DWORD bytesReturned = 0;
    WSAIoctl(s, SIO_UDP_CONNRESET, &disableConnReset, sizeof(disableConnReset),
        nullptr, 0, &bytesReturned, nullptr, nullptr);

    int bufSize = 262144;
    setsockopt(s, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<const char*>(&bufSize), sizeof(bufSize));
    setsockopt(s, SOL_SOCKET, SO_SNDBUF, reinterpret_cast<const char*>(&bufSize), sizeof(bufSize));

    u_long mode = nonBlocking ? 1 : 0;
    ioctlsocket(s, FIONBIO, &mode);
}

bool ParseIpv4(const char* ipStr, uint8_t out[4])
{
    if (!ipStr || !*ipStr) return false;
    unsigned int a = 0, b = 0, c = 0, d = 0;
    char extra = 0;
    if (sscanf(ipStr, "%u.%u.%u.%u%c", &a, &b, &c, &d, &extra) != 4) return false;
    if (a > 255 || b > 255 || c > 255 || d > 255) return false;
    out[0] = static_cast<uint8_t>(a);
    out[1] = static_cast<uint8_t>(b);
    out[2] = static_cast<uint8_t>(c);
    out[3] = static_cast<uint8_t>(d);
    return true;
}

bool IsPrivateOrCgnatIp(const char* ipStr, bool* outIsCgnat = nullptr)
{
    if (outIsCgnat) *outIsCgnat = false;
    uint8_t ip[4];
    if (!ParseIpv4(ipStr, ip)) return true;
    if (ip[0] == 100 && ip[1] >= 64 && ip[1] <= 127)
    {
        if (outIsCgnat) *outIsCgnat = true;
        return true;
    }
    if (ip[0] == 0 || ip[0] == 10 || ip[0] == 127) return true;
    if (ip[0] == 169 && ip[1] == 254) return true;
    if (ip[0] == 172 && ip[1] >= 16 && ip[1] <= 31) return true;
    if (ip[0] == 192 && ip[1] == 168) return true;
    return false;
}

bool IsLanPrivateIp(const uint8_t ip[4])
{
    return ip[0] == 10 || (ip[0] == 172 && ip[1] >= 16 && ip[1] <= 31) || (ip[0] == 192 && ip[1] == 168);
}

bool IsLanPrivateIpStr(const char* ipStr)
{
    uint8_t ip[4];
    return ParseIpv4(ipStr, ip) && IsLanPrivateIp(ip);
}

bool IsPublicIpv4(const char* ipStr)
{
    uint8_t ip[4];
    if (!ParseIpv4(ipStr, ip)) return false;
    if (ip[0] == 0 || ip[0] == 10 || ip[0] == 127) return false;
    if (ip[0] == 100 && ip[1] >= 64 && ip[1] <= 127) return false;
    if (ip[0] == 169 && ip[1] == 254) return false;
    if (ip[0] == 172 && ip[1] >= 16 && ip[1] <= 31) return false;
    if (ip[0] == 192 && ip[1] == 168) return false;
    if (ip[0] >= 224) return false;
    return true;
}

string FormatAddrIp(const in_addr& addr)
{
    const unsigned char* b = reinterpret_cast<const unsigned char*>(&addr);
    string s;
    s.Format("%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
    return s;
}

bool ResolveIpv4(const char* host, int port, sockaddr_in& out)
{
    memset(&out, 0, sizeof(out));
    out.sin_family = AF_INET;
    out.sin_port = htons(static_cast<uint16_t>(port));

    uint8_t ip[4];
    if (ParseIpv4(host, ip))
    {
        unsigned char* dst = reinterpret_cast<unsigned char*>(&out.sin_addr);
        memcpy(dst, ip, 4);
        return true;
    }

    addrinfo hints = {};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    addrinfo* res = nullptr;
    if (getaddrinfo(host, nullptr, &hints, &res) != 0 || !res) return false;
    out.sin_addr = reinterpret_cast<sockaddr_in*>(res->ai_addr)->sin_addr;
    freeaddrinfo(res);
    return true;
}

bool SameAddr(const sockaddr_in& a, const sockaddr_in& b)
{
    return a.sin_addr.s_addr == b.sin_addr.s_addr && a.sin_port == b.sin_port;
}

std::vector<in_addr> EnumerateLocalIpv4Interfaces()
{
    std::vector<in_addr> lan;
    std::vector<in_addr> other;

    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s != INVALID_SOCKET)
    {
        INTERFACE_INFO ifaces[32];
        DWORD bytes = 0;
        if (WSAIoctl(s, SIO_GET_INTERFACE_LIST, nullptr, 0, ifaces, sizeof(ifaces), &bytes, nullptr, nullptr) == 0)
        {
            const DWORD count = bytes / sizeof(INTERFACE_INFO);
            for (DWORD i = 0; i < count; ++i)
            {
                const u_long flags = ifaces[i].iiFlags;
                if (!(flags & IFF_UP) || (flags & IFF_LOOPBACK)) continue;
                if (ifaces[i].iiAddress.Address.sa_family != AF_INET) continue;
                const in_addr addr = ifaces[i].iiAddress.AddressIn.sin_addr;
                const uint8_t* b = reinterpret_cast<const uint8_t*>(&addr);
                if (b[0] == 0 || b[0] == 127 || (b[0] == 169 && b[1] == 254)) continue;
                if (IsLanPrivateIp(b)) lan.push_back(addr);
                else other.push_back(addr);
            }
        }
        closesocket(s);
    }

    lan.insert(lan.end(), other.begin(), other.end());
    return lan;
}

string GetLocalIpForTarget(const char* targetHost)
{
    sockaddr_in target = {};
    if (!ResolveIpv4(targetHost, 80, target)) return "";
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) return "";
    string res;
    if (connect(s, reinterpret_cast<sockaddr*>(&target), sizeof(target)) == 0)
    {
        sockaddr_in local = {};
        int len = sizeof(local);
        if (getsockname(s, reinterpret_cast<sockaddr*>(&local), &len) == 0)
            res = FormatAddrIp(local.sin_addr);
    }
    closesocket(s);
    return res;
}

string GetBestLocalLanIp()
{
    // Ask Windows routing table which local IP reaches the public internet (e.g. 1.1.1.1).
    string routed = GetLocalIpForTarget("1.1.1.1");
    uint8_t ip[4];
    if (ParseIpv4(routed.c_str(), ip) && IsLanPrivateIp(ip))
        return routed;

    const auto ifaces = EnumerateLocalIpv4Interfaces();
    if (!ifaces.empty()) return FormatAddrIp(ifaces[0]);
    return routed.empty() ? string("127.0.0.1") : routed;
}

string MasterHostString()
{
    ICVar* cv = gEnv && gEnv->pConsole ? gEnv->pConsole->GetCVar("coop_master_host") : nullptr;
    const char* host = (cv && cv->GetString() && cv->GetString()[0]) ? cv->GetString() : "";
    return host;
}

bool IsForceTurnEnabled()
{
    if (gEnv && gEnv->pSystem && gEnv->pSystem->GetICmdLine())
        return gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_turn_force") != nullptr;
    return false;
}

bool IsAutomatedProbe()
{
    if (!gEnv || !gEnv->pSystem) return false;
    const ICmdLine* cmd = gEnv->pSystem->GetICmdLine();
    if (!cmd) return false;
    if (cmd->FindArg(eCLAT_Pre, "coop_nat_force") || cmd->FindArg(eCLAT_Pre, "coop_nat_test") ||
        cmd->FindArg(eCLAT_Pre, "coop_turn_force"))
        return false;
    return cmd->FindArg(eCLAT_Pre, "coop_smoketest") ||
        cmd->FindArg(eCLAT_Pre, "coop_aiprobe") ||
        cmd->FindArg(eCLAT_Pre, "coop_islandprobe") ||
        cmd->FindArg(eCLAT_Pre, "coop_introtest") ||
        cmd->FindArg(eCLAT_Pre, "coop_menuscript") ||
        cmd->FindArg(eCLAT_Pre, "coop_todprobe") ||
        cmd->FindArg(eCLAT_Pre, "coop_useprobe") ||
        cmd->FindArg(eCLAT_Pre, "coop_suitprobe") ||
        cmd->FindArg(eCLAT_Pre, "coop_aisuitprobe") ||
        cmd->FindArg(eCLAT_Pre, "coop_reactorprobe") ||
        cmd->FindArg(eCLAT_Pre, "coop_exodusltvprobe") ||
        cmd->FindArg(eCLAT_Pre, "coop_transitionprobe");
}

// ---------------------------------------------------------------------------
// Minimal JSON / XML / HTTP helpers (WinHTTP)
// ---------------------------------------------------------------------------

constexpr size_t MaxHttpResponseBytes = 1024 * 1024;
constexpr size_t MaxPendingPunches = 128;
constexpr size_t MaxSsdpLocations = 16;

bool IsValidServerId(const string& id)
{
    if (id.empty() || id.size() > 64) return false;
    for (size_t i = 0; i < id.size(); ++i)
    {
        const unsigned char c = static_cast<unsigned char>(id[i]);
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.';
        if (!ok) return false;
    }
    return true;
}

bool IsValidConnectEndpoint(const string& ip, int port)
{
    uint8_t octets[4];
    return ParseIpv4(ip.c_str(), octets) && port >= 1 && port <= 65535;
}

bool IsValidConnectAddress(const string& addr)
{
    if (addr.empty() || addr.size() > 128) return false;
    for (size_t i = 0; i < addr.size(); ++i)
    {
        const unsigned char c = static_cast<unsigned char>(addr[i]);
        const bool ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
            (c >= 'A' && c <= 'Z') || c == '.' || c == ':' || c == '-';
        if (!ok) return false;
    }
    return true;
}

string EscapeJson(const char* text)
{
    if (!text) return "";
    string result;
    for (const char* p = text; *p; ++p)
    {
        const unsigned char c = static_cast<unsigned char>(*p);
        switch (*p)
        {
        case '"': result += "\\\""; break;
        case '\\': result += "\\\\"; break;
        case '\b': result += "\\b"; break;
        case '\f': result += "\\f"; break;
        case '\n': result += "\\n"; break;
        case '\r': result += "\\r"; break;
        case '\t': result += "\\t"; break;
        default:
            if (c < 0x20)
            {
                char esc[8];
                sprintf_s(esc, "\\u%04x", static_cast<unsigned>(c));
                result += esc;
            }
            else
            {
                result += *p;
            }
            break;
        }
    }
    return result;
}

bool ReadJsonStringAt(const string& text, size_t openQuote, string& outVal, size_t& outNextPos)
{
    outVal.clear();
    if (openQuote >= text.size() || text[openQuote] != '"') return false;
    for (size_t i = openQuote + 1; i < text.size(); ++i)
    {
        const char c = text[i];
        if (c == '\\')
        {
            if (i + 1 >= text.size()) return false;
            const char esc = text[++i];
            switch (esc)
            {
            case '"': outVal += '"'; break;
            case '\\': outVal += '\\'; break;
            case '/': outVal += '/'; break;
            case 'b': outVal += '\b'; break;
            case 'f': outVal += '\f'; break;
            case 'n': outVal += '\n'; break;
            case 'r': outVal += '\r'; break;
            case 't': outVal += '\t'; break;
            default: outVal += esc; break;
            }
        }
        else if (c == '"')
        {
            outNextPos = i + 1;
            return true;
        }
        else
        {
            outVal += c;
        }
    }
    return false;
}

bool FindJsonKeyColon(const string& text, const char* key, size_t& outColonPos)
{
    if (!key || !*key) return false;
    const string target(key);
    for (size_t i = 0; i < text.size(); )
    {
        if (text[i] != '"')
        {
            ++i;
            continue;
        }
        string parsed;
        size_t next = 0;
        if (!ReadJsonStringAt(text, i, parsed, next)) return false;
        size_t j = next;
        while (j < text.size() && (text[j] == ' ' || text[j] == '\t' || text[j] == '\r' || text[j] == '\n'))
            ++j;
        if (j < text.size() && text[j] == ':')
        {
            if (parsed == target)
            {
                outColonPos = j;
                return true;
            }
            i = j + 1;
        }
        else
        {
            i = next;
        }
    }
    return false;
}

string ExtractJsonString(const string& text, const char* key)
{
    size_t colon = 0;
    if (!FindJsonKeyColon(text, key, colon)) return "";
    size_t i = colon + 1;
    while (i < text.size() && (text[i] == ' ' || text[i] == '\t' || text[i] == '\r' || text[i] == '\n'))
        ++i;
    if (i >= text.size() || text[i] != '"') return "";
    string out;
    size_t next = 0;
    return ReadJsonStringAt(text, i, out, next) ? out : string("");
}

int ExtractJsonInt(const string& text, const char* key, int defVal = 0)
{
    size_t colon = 0;
    if (!FindJsonKeyColon(text, key, colon)) return defVal;
    size_t i = colon + 1;
    while (i < text.size() && (text[i] == ' ' || text[i] == '\t' || text[i] == '\r' || text[i] == '\n'))
        ++i;
    if (i >= text.size()) return defVal;
    if (text[i] == 't' || text[i] == 'T') return 1;
    if (text[i] == 'f' || text[i] == 'F') return 0;
    return atoi(text.c_str() + i);
}

uint32_t ExtractJsonUInt(const string& text, const char* key, uint32_t defVal = 0)
{
    size_t colon = 0;
    if (!FindJsonKeyColon(text, key, colon)) return defVal;
    size_t i = colon + 1;
    while (i < text.size() && (text[i] == ' ' || text[i] == '\t' || text[i] == '\r' || text[i] == '\n'))
        ++i;
    if (i >= text.size()) return defVal;
    return static_cast<uint32_t>(strtoul(text.c_str() + i, nullptr, 10));
}

string UrlEncode(const string& s)
{
    string out;
    char hex[4];
    for (size_t i = 0; i < s.size(); ++i)
    {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~')
            out += static_cast<char>(c);
        else
        {
            sprintf_s(hex, "%%%02X", c);
            out += hex;
        }
    }
    return out;
}

bool HttpRequestRaw(const wchar_t* verb, const wchar_t* host, int port, bool useTls,
    const wchar_t* path, const wchar_t* extraHeaders, const char* body, size_t bodyLen,
    string& outResponse, DWORD& outStatus, int timeoutMs)
{
    outResponse.clear();
    outStatus = 0;

    wchar_t ua[128];
    swprintf_s(ua, L"CrysisCoop/%S", COOP_VERSION);

    HINTERNET hSession = WinHttpOpen(ua, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
        WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) return false;

    WinHttpSetTimeouts(hSession, timeoutMs, timeoutMs, timeoutMs, timeoutMs);

    HINTERNET hConnect = WinHttpConnect(hSession, host, static_cast<INTERNET_PORT>(port), 0);
    if (!hConnect)
    {
        WinHttpCloseHandle(hSession);
        return false;
    }

    HINTERNET hRequest = WinHttpOpenRequest(hConnect, verb, path, nullptr,
        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, useTls ? WINHTTP_FLAG_SECURE : 0);
    if (!hRequest)
    {
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return false;
    }

    if (extraHeaders && *extraHeaders)
        WinHttpAddRequestHeaders(hRequest, extraHeaders, static_cast<DWORD>(-1), WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);

    const BOOL sent = WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
        const_cast<char*>(body), static_cast<DWORD>(bodyLen), static_cast<DWORD>(bodyLen), 0);

    bool ok = false;
    if (sent && WinHttpReceiveResponse(hRequest, nullptr))
    {
        DWORD statusSize = sizeof(outStatus);
        WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX, &outStatus, &statusSize, WINHTTP_NO_HEADER_INDEX);

        char buffer[4096];
        DWORD bytesRead = 0;
        bool exceeded = false;
        while (WinHttpReadData(hRequest, buffer, sizeof(buffer), &bytesRead) && bytesRead > 0)
        {
            if (outResponse.size() + bytesRead > MaxHttpResponseBytes)
            {
                outResponse.clear();
                exceeded = true;
                break;
            }
            outResponse.append(buffer, bytesRead);
        }

        ok = !exceeded && (outStatus >= 200 && outStatus < 300);
    }

    WinHttpCloseHandle(hRequest);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    return ok;
}

bool MasterHttpRequest(const wchar_t* verb, const string& pathUtf8, const string& jsonBody, string& outResponse, int timeoutMs = 4000, DWORD* outStatus = nullptr)
{
    const string host = MasterHostString();
    if (host.empty())
    {
        outResponse.clear();
        if (outStatus) *outStatus = 0;
        return false;
    }
    const bool isLocal = (host == "127.0.0.1" || host == "localhost");
    const std::wstring wHost = ToWide(host.c_str());
    const std::wstring wPath = ToWide(pathUtf8.c_str());
    DWORD status = 0;
    const bool ok = HttpRequestRaw(verb, wHost.c_str(), isLocal ? 80 : 443, !isLocal,
        wPath.c_str(), L"Content-Type: application/json\r\nAccept: application/json\r\n",
        jsonBody.empty() ? nullptr : jsonBody.c_str(), jsonBody.size(),
        outResponse, status, timeoutMs);
    if (outStatus) *outStatus = status;
    return ok;
}

// Case-insensitive substring finder
size_t FindNoCase(const string& hay, const char* needle, size_t start = 0)
{
    if (!needle || !*needle) return start;
    const size_t nlen = strlen(needle);
    if (nlen > hay.size()) return string::npos;
    for (size_t i = start; i + nlen <= hay.size(); ++i)
    {
        if (_strnicmp(hay.c_str() + i, needle, nlen) == 0)
            return i;
    }
    return string::npos;
}

string ExtractXmlTag(const string& xml, const char* tagName, size_t start = 0, size_t endLimit = string::npos)
{
    string open = string("<") + tagName;
    string close = string("</") + tagName + ">";
    const size_t lim = (endLimit == string::npos || endLimit > xml.size()) ? xml.size() : endLimit;
    size_t pos = FindNoCase(xml, open.c_str(), start);
    if (pos == string::npos || pos >= lim) return "";
    size_t gt = xml.find('>', pos + open.size());
    if (gt == string::npos || gt >= lim) return "";
    size_t closePos = FindNoCase(xml, close.c_str(), gt + 1);
    if (closePos == string::npos || closePos > lim) return "";
    string val = xml.substr(gt + 1, closePos - gt - 1);
    val.Trim();
    return val;
}

bool ParseHttpUrl(const string& url, string& outHost, int& outPort, string& outPath)
{
    size_t schemeEnd = url.find("://");
    if (schemeEnd == string::npos) return false;
    size_t hostStart = schemeEnd + 3;
    size_t pathStart = url.find('/', hostStart);
    string authority = (pathStart == string::npos) ? url.substr(hostStart) : url.substr(hostStart, pathStart - hostStart);
    outPath = (pathStart == string::npos) ? string("/") : url.substr(pathStart);

    size_t colon = authority.find(':');
    if (colon != string::npos)
    {
        outHost = authority.substr(0, colon);
        outPort = atoi(authority.c_str() + colon + 1);
        if (outPort <= 0) outPort = 80;
    }
    else
    {
        outHost = authority;
        outPort = 80;
    }
    return !outHost.empty();
}

// ---------------------------------------------------------------------------
// UPnP IGD Client
// ---------------------------------------------------------------------------

bool UpnpSoapAction(const SUpnpGateway& gw, const char* action, const string& bodyArgs, string& outResp, DWORD& outStatus)
{
    if (!gw.valid) return false;
    string envelope;
    envelope.Format(
        "<?xml version=\"1.0\"?>\r\n"
        "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
        "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\">"
        "<s:Body>"
        "<u:%s xmlns:u=\"%s\">%s</u:%s>"
        "</s:Body></s:Envelope>",
        action, gw.serviceType.c_str(), bodyArgs.c_str(), action);

    string headersUtf8;
    headersUtf8.Format("Content-Type: text/xml; charset=\"utf-8\"\r\nSOAPAction: \"%s#%s\"\r\n",
        gw.serviceType.c_str(), action);

    const std::wstring wHost = ToWide(gw.controlHost.c_str());
    const std::wstring wPath = ToWide(gw.controlPath.c_str());
    const std::wstring wHeaders = ToWide(headersUtf8.c_str());

    return HttpRequestRaw(L"POST", wHost.c_str(), gw.controlPort, false,
        wPath.c_str(), wHeaders.c_str(), envelope.c_str(), envelope.size(),
        outResp, outStatus, 2500);
}

bool UpnpInspectDescription(const string& locationUrl, SUpnpGateway& outGw)
{
    string host, path;
    int port = 80;
    if (!ParseHttpUrl(locationUrl, host, port, path)) return false;
    // Security: never fetch UPnP XML from non-LAN hosts (prevents LAN SSDP SSRF)
    if (!IsLanPrivateIpStr(host.c_str())) return false;

    string xml;
    DWORD status = 0;
    if (!HttpRequestRaw(L"GET", ToWide(host.c_str()).c_str(), port, false,
        ToWide(path.c_str()).c_str(), nullptr, nullptr, 0, xml, status, 2500))
        return false;

    static const char* const ServiceTypes[] = {
        "urn:schemas-upnp-org:service:WANIPConnection:1",
        "urn:schemas-upnp-org:service:WANIPConnection:2",
        "urn:schemas-upnp-org:service:WANPPPConnection:1",
    };

    const string urlBase = ExtractXmlTag(xml, "URLBase");
    string baseHost = host;
    int basePort = port;
    if (!urlBase.empty())
    {
        string dummyPath;
        ParseHttpUrl(urlBase, baseHost, basePort, dummyPath);
    }

    size_t searchPos = 0;
    while (true)
    {
        size_t svcStart = FindNoCase(xml, "<service>", searchPos);
        if (svcStart == string::npos) break;
        size_t svcEnd = FindNoCase(xml, "</service>", svcStart);
        if (svcEnd == string::npos) break;
        searchPos = svcEnd + 10;

        string st = ExtractXmlTag(xml, "serviceType", svcStart, svcEnd);
        string ctrl = ExtractXmlTag(xml, "controlURL", svcStart, svcEnd);
        if (st.empty() || ctrl.empty()) continue;

        bool matched = false;
        for (const char* wanted : ServiceTypes)
        {
            if (_stricmp(st.c_str(), wanted) == 0)
            {
                matched = true;
                break;
            }
        }
        if (!matched) continue;

        if (_strnicmp(ctrl.c_str(), "http://", 7) == 0)
        {
            if (!ParseHttpUrl(ctrl, outGw.controlHost, outGw.controlPort, outGw.controlPath))
                continue;
        }
        else
        {
            outGw.controlHost = baseHost;
            outGw.controlPort = basePort;
            outGw.controlPath = (!ctrl.empty() && ctrl[0] == '/') ? ctrl : (string("/") + ctrl);
        }

        if (!IsLanPrivateIpStr(outGw.controlHost.c_str())) continue;

        outGw.serviceType = st;
        outGw.localIp = GetLocalIpForTarget(outGw.controlHost.c_str());
        if (outGw.localIp.empty()) outGw.localIp = GetBestLocalLanIp();
        outGw.valid = true;
        return true;
    }
    return false;
}

bool UpnpDiscoverGateway(SUpnpGateway& outGw)
{
    outGw = SUpnpGateway();
    const auto ifaces = EnumerateLocalIpv4Interfaces();
    if (ifaces.empty()) return false;

    static const char* const SearchTargets[] = {
        "urn:schemas-upnp-org:device:InternetGatewayDevice:1",
        "urn:schemas-upnp-org:device:InternetGatewayDevice:2",
        "urn:schemas-upnp-org:service:WANIPConnection:1",
        "urn:schemas-upnp-org:service:WANIPConnection:2",
        "urn:schemas-upnp-org:service:WANPPPConnection:1",
    };

    sockaddr_in mcast = {};
    mcast.sin_family = AF_INET;
    mcast.sin_port = htons(1900);
    mcast.sin_addr.s_addr = inet_addr("239.255.255.250");

    std::vector<string> triedLocations;

    for (const in_addr& ifaceAddr : ifaces)
    {
        SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (s == INVALID_SOCKET) continue;
        ConfigureUdpSocket(s, false);

        sockaddr_in bindAddr = {};
        bindAddr.sin_family = AF_INET;
        bindAddr.sin_addr = ifaceAddr;
        bindAddr.sin_port = 0;
        if (bind(s, reinterpret_cast<sockaddr*>(&bindAddr), sizeof(bindAddr)) != 0)
        {
            closesocket(s);
            continue;
        }

        setsockopt(s, IPPROTO_IP, IP_MULTICAST_IF, reinterpret_cast<const char*>(&ifaceAddr), sizeof(ifaceAddr));
        DWORD timeout = 600;
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout));

        for (const char* st : SearchTargets)
        {
            string req;
            req.Format(
                "M-SEARCH * HTTP/1.1\r\n"
                "HOST: 239.255.255.250:1900\r\n"
                "MAN: \"ssdp:discover\"\r\n"
                "MX: 1\r\n"
                "ST: %s\r\n\r\n", st);
            sendto(s, req.c_str(), static_cast<int>(req.size()), 0,
                reinterpret_cast<const sockaddr*>(&mcast), sizeof(mcast));
        }

        const DWORD deadline = GetTickCount() + 1200;
        char buf[2048];
        while (GetTickCount() < deadline)
        {
            sockaddr_in from = {};
            int fromLen = sizeof(from);
            const int n = recvfrom(s, buf, sizeof(buf) - 1, 0, reinterpret_cast<sockaddr*>(&from), &fromLen);
            if (n <= 0) break;
            buf[n] = '\0';
            string resp(buf, static_cast<size_t>(n));
            size_t locPos = FindNoCase(resp, "location:");
            if (locPos == string::npos) continue;
            size_t valStart = locPos + 9;
            while (valStart < resp.size() && (resp[valStart] == ' ' || resp[valStart] == '\t')) ++valStart;
            size_t lineEnd = resp.find("\r\n", valStart);
            if (lineEnd == string::npos) lineEnd = resp.find('\n', valStart);
            string loc = (lineEnd == string::npos) ? resp.substr(valStart) : resp.substr(valStart, lineEnd - valStart);
            loc.Trim();
            if (loc.empty()) continue;

            if (std::find(triedLocations.begin(), triedLocations.end(), loc) != triedLocations.end())
                continue;
            if (triedLocations.size() >= MaxSsdpLocations)
                break;
            triedLocations.push_back(loc);

            if (UpnpInspectDescription(loc, outGw))
            {
                closesocket(s);
                return true;
            }
        }
        closesocket(s);
    }

    return false;
}

bool UpnpOpenMapping(SUpnpGateway& gw, int port, bool& outVerified)
{
    outVerified = false;
    if (!gw.valid && !UpnpDiscoverGateway(gw))
        return false;

    // Query external WAN IP to detect CGNAT (100.64.0.0/10) or double NAT.
    string wanResp;
    DWORD wanStatus = 0;
    if (UpnpSoapAction(gw, "GetExternalIPAddress", "", wanResp, wanStatus))
    {
        gw.wanIp = ExtractXmlTag(wanResp, "NewExternalIPAddress");
        gw.isPrivateWan = IsPrivateOrCgnatIp(gw.wanIp.c_str(), &gw.isCgnat);
    }

    auto tryAdd = [&](DWORD leaseSeconds, string& resp, DWORD& status) -> bool {
        string args;
        args.Format(
            "<NewRemoteHost></NewRemoteHost>"
            "<NewExternalPort>%d</NewExternalPort>"
            "<NewProtocol>UDP</NewProtocol>"
            "<NewInternalPort>%d</NewInternalPort>"
            "<NewInternalClient>%s</NewInternalClient>"
            "<NewEnabled>1</NewEnabled>"
            "<NewPortMappingDescription>CrysisCoop</NewPortMappingDescription>"
            "<NewLeaseDuration>%lu</NewLeaseDuration>",
            port, port, gw.localIp.c_str(), leaseSeconds);
        return UpnpSoapAction(gw, "AddPortMapping", args, resp, status);
    };

    string addResp;
    DWORD addStatus = 0;
    bool ok = tryAdd(gw.permanentLease ? 0 : UpnpLeaseSeconds, addResp, addStatus);
    if (!ok && !gw.permanentLease && (addResp.find("725") != string::npos || addResp.find("OnlyPermanentLeasesSupported") != string::npos))
    {
        gw.permanentLease = true;
        ok = tryAdd(0, addResp, addStatus);
    }

    if (!ok)
    {
        NatLog("[CrysisCoop] NAT UPnP AddPortMapping failed gateway=%s:%d port=%d http=%lu",
            gw.controlHost.c_str(), gw.controlPort, port, addStatus);
        return false;
    }

    // Verify mapping actually exists on router.
    string verifyArgs;
    verifyArgs.Format(
        "<NewRemoteHost></NewRemoteHost>"
        "<NewExternalPort>%d</NewExternalPort>"
        "<NewProtocol>UDP</NewProtocol>", port);
    string verifyResp;
    DWORD verifyStatus = 0;
    if (UpnpSoapAction(gw, "GetSpecificPortMappingEntry", verifyArgs, verifyResp, verifyStatus))
    {
        const string mappedClient = ExtractXmlTag(verifyResp, "NewInternalClient");
        outVerified = (mappedClient == gw.localIp || !mappedClient.empty());
    }

    NatLog("[CrysisCoop] NAT UPnP mapped UDP port=%d -> %s:%d gateway=%s:%d wan=%s cgnat=%d verified=%d lease=%lu",
        port, gw.localIp.c_str(), port, gw.controlHost.c_str(), gw.controlPort,
        gw.wanIp.empty() ? "unknown" : gw.wanIp.c_str(),
        gw.isCgnat ? 1 : 0, outVerified ? 1 : 0, gw.permanentLease ? 0UL : UpnpLeaseSeconds);
    return true;
}

bool UpnpDeleteMapping(SUpnpGateway& gw, int port)
{
    if (port <= 0) return false;
    if (!gw.valid && !UpnpDiscoverGateway(gw)) return false;

    string args;
    args.Format(
        "<NewRemoteHost></NewRemoteHost>"
        "<NewExternalPort>%d</NewExternalPort>"
        "<NewProtocol>UDP</NewProtocol>", port);
    string resp;
    DWORD status = 0;
    const bool ok = UpnpSoapAction(gw, "DeletePortMapping", args, resp, status);
    NatLog("[CrysisCoop] NAT UPnP unmapped UDP port=%d gateway=%s:%d ok=%d http=%lu",
        port, gw.controlHost.c_str(), gw.controlPort, ok ? 1 : 0, status);
    return ok;
}

// ---------------------------------------------------------------------------
// STUN RFC 5389 helpers
// ---------------------------------------------------------------------------

bool IsStunPacket(const uint8_t* data, int len)
{
    if (len < 20) return false;
    if ((data[0] & 0xC0) != 0) return false;
    return data[4] == 0x21 && data[5] == 0x12 && data[6] == 0xA4 && data[7] == 0x42;
}

void BuildStunBindingRequest(uint8_t out[20], uint8_t txId[12])
{
    memset(out, 0, 20);
    out[0] = 0x00; out[1] = 0x01; // Binding Request
    out[2] = 0x00; out[3] = 0x00; // Length = 0
    out[4] = 0x21; out[5] = 0x12; out[6] = 0xA4; out[7] = 0x42; // Magic Cookie
    RandomBytes(txId, 12);
    memcpy(out + 8, txId, 12);
}

bool ParseStunMappedAddress(const uint8_t* data, int len, const uint8_t* expectedTxId, string& outIp, int& outPort)
{
    if (!IsStunPacket(data, len)) return false;
    const uint16_t msgType = static_cast<uint16_t>((data[0] << 8) | data[1]);
    if (msgType != 0x0101) return false; // Binding Success Response
    if (expectedTxId && memcmp(data + 8, expectedTxId, 12) != 0) return false;

    const uint16_t msgLen = static_cast<uint16_t>((data[2] << 8) | data[3]);
    const int end = min(len, 20 + static_cast<int>(msgLen));

    string fallbackIp;
    int fallbackPort = 0;

    int off = 20;
    while (off + 4 <= end)
    {
        const uint16_t attrType = static_cast<uint16_t>((data[off] << 8) | data[off + 1]);
        const uint16_t attrLen = static_cast<uint16_t>((data[off + 2] << 8) | data[off + 3]);
        const int valOff = off + 4;
        if (valOff + attrLen > end) break;

        if (attrType == 0x0020 && attrLen >= 8 && data[valOff + 1] == 0x01) // XOR-MAPPED-ADDRESS IPv4
        {
            const uint16_t xport = static_cast<uint16_t>((data[valOff + 2] << 8) | data[valOff + 3]);
            outPort = xport ^ 0x2112;
            outIp.Format("%u.%u.%u.%u",
                data[valOff + 4] ^ 0x21, data[valOff + 5] ^ 0x12,
                data[valOff + 6] ^ 0xA4, data[valOff + 7] ^ 0x42);
            return outPort > 0;
        }
        if (attrType == 0x0001 && attrLen >= 8 && data[valOff + 1] == 0x01) // MAPPED-ADDRESS IPv4
        {
            fallbackPort = (data[valOff + 2] << 8) | data[valOff + 3];
            fallbackIp.Format("%u.%u.%u.%u",
                data[valOff + 4], data[valOff + 5], data[valOff + 6], data[valOff + 7]);
        }

        off = valOff + ((attrLen + 3) & ~3);
    }

    if (fallbackPort > 0 && !fallbackIp.empty())
    {
        outIp = fallbackIp;
        outPort = fallbackPort;
        return true;
    }
    return false;
}

bool QuerySingleStunServer(SOCKET sock, const char* host, int port, string& outIp, int& outPort)
{
    sockaddr_in dst = {};
    if (!ResolveIpv4(host, port, dst)) return false;

    uint8_t req[20], txId[12];
    BuildStunBindingRequest(req, txId);

    for (int attempt = 0; attempt < 2; ++attempt)
    {
        sendto(sock, reinterpret_cast<const char*>(req), 20, 0,
            reinterpret_cast<const sockaddr*>(&dst), sizeof(dst));

        const DWORD deadline = GetTickCount() + 700;
        while (GetTickCount() < deadline)
        {
            fd_set rfds;
            FD_ZERO(&rfds);
            FD_SET(sock, &rfds);
            const DWORD rem = deadline > GetTickCount() ? (deadline - GetTickCount()) : 1;
            timeval tv = { 0, static_cast<long>(min<DWORD>(rem, 150) * 1000) };
            if (select(0, &rfds, nullptr, nullptr, &tv) <= 0) continue;

            uint8_t buf[512];
            sockaddr_in from = {};
            int fromLen = sizeof(from);
            const int n = recvfrom(sock, reinterpret_cast<char*>(buf), sizeof(buf), 0,
                reinterpret_cast<sockaddr*>(&from), &fromLen);
            if (n >= 20 && ParseStunMappedAddress(buf, n, txId, outIp, outPort))
                return true;
        }
    }
    return false;
}

bool ProbeStunOnSocket(SOCKET sock, string& outIp, int& outPort, string& outNatType)
{
    string ip1, ip2;
    int port1 = 0, port2 = 0;

    const bool ok1 = QuerySingleStunServer(sock, "stun.cloudflare.com", 3478, ip1, port1);
    bool ok2 = QuerySingleStunServer(sock, "stun.l.google.com", 19302, ip2, port2);
    if (!ok2) ok2 = QuerySingleStunServer(sock, "stun1.l.google.com", 19302, ip2, port2);

    if (ok1 && ok2)
    {
        outIp = ip1;
        outPort = port1;
        outNatType = (ip1 == ip2 && port1 == port2) ? "cone" : "symmetric";
        return true;
    }
    if (ok1)
    {
        outIp = ip1;
        outPort = port1;
        outNatType = "cone";
        return true;
    }
    if (ok2)
    {
        outIp = ip2;
        outPort = port2;
        outNatType = "cone";
        return true;
    }
    return false;
}

// ---------------------------------------------------------------------------
// Control packet helpers
// ---------------------------------------------------------------------------

bool IsCtrlPacket(const uint8_t* data, int len, uint32_t* outToken = nullptr, uint8_t* outKind = nullptr)
{
    if (len != sizeof(SNatCtrlPacket)) return false;
    const SNatCtrlPacket* pkt = reinterpret_cast<const SNatCtrlPacket*>(data);
    if (memcmp(pkt->magic, "COOPNAT\0", 8) != 0) return false;
    if (outToken) *outToken = ntohl(pkt->token);
    if (outKind) *outKind = pkt->kind;
    return true;
}

void SendCtrlPacket(SOCKET sock, const sockaddr_in& dst, uint32_t token, uint8_t kind)
{
    SNatCtrlPacket pkt = {};
    memcpy(pkt.magic, "COOPNAT\0", 8);
    pkt.token = htonl(token);
    pkt.kind = kind;
    sendto(sock, reinterpret_cast<const char*>(&pkt), sizeof(pkt), 0,
        reinterpret_cast<const sockaddr*>(&dst), sizeof(dst));
}

void SendPunchBurst(SOCKET sock, const sockaddr_in& baseDst, uint32_t token, bool spraySymmetric)
{
    SendCtrlPacket(sock, baseDst, token, CtrlReq);
    if (spraySymmetric)
    {
        const int basePort = ntohs(baseDst.sin_port);
        static const int Offsets[] = { -3, -2, -1, 1, 2, 3, 4 };
        for (int off : Offsets)
        {
            const int p = basePort + off;
            if (p <= 0 || p > 65535) continue;
            sockaddr_in alt = baseDst;
            alt.sin_port = htons(static_cast<uint16_t>(p));
            SendCtrlPacket(sock, alt, token, CtrlReq);
        }
    }
}

// ---------------------------------------------------------------------------
// Crypto & RFC 5766 TURN Relay Fallback (MD5 + HMAC-SHA1 via BCrypt)
// ---------------------------------------------------------------------------

bool ComputeBCryptHash(LPCWSTR algId, ULONG algFlags, const uint8_t* key, size_t keyLen,
    const uint8_t* data, size_t dataLen, uint8_t* out, ULONG outLen)
{
    BCRYPT_ALG_HANDLE hAlg = nullptr;
    if (BCryptOpenAlgorithmProvider(&hAlg, algId, nullptr, algFlags) != 0) return false;
    BCRYPT_HASH_HANDLE hHash = nullptr;
    NTSTATUS st = BCryptCreateHash(hAlg, &hHash, nullptr, 0,
        const_cast<PUCHAR>(key), static_cast<ULONG>(keyLen), 0);
    if (st == 0)
    {
        st = BCryptHashData(hHash, const_cast<PUCHAR>(data), static_cast<ULONG>(dataLen), 0);
        if (st == 0)
            st = BCryptFinishHash(hHash, out, outLen, 0);
        BCryptDestroyHash(hHash);
    }
    BCryptCloseAlgorithmProvider(hAlg, 0);
    return st == 0;
}

bool ComputeMd5(const uint8_t* data, size_t len, uint8_t out16[16])
{
    return ComputeBCryptHash(BCRYPT_MD5_ALGORITHM, 0, nullptr, 0, data, len, out16, 16);
}

bool ComputeHmacSha1(const uint8_t* key, size_t keyLen, const uint8_t* data, size_t dataLen, uint8_t out20[20])
{
    return ComputeBCryptHash(BCRYPT_SHA1_ALGORITHM, BCRYPT_ALG_HANDLE_HMAC_FLAG, key, keyLen, data, dataLen, out20, 20);
}

void AppendStunAttr(std::vector<uint8_t>& msg, uint16_t type, const void* data, uint16_t len)
{
    msg.push_back(static_cast<uint8_t>(type >> 8));
    msg.push_back(static_cast<uint8_t>(type & 0xFF));
    msg.push_back(static_cast<uint8_t>(len >> 8));
    msg.push_back(static_cast<uint8_t>(len & 0xFF));
    const uint8_t* bytes = static_cast<const uint8_t*>(data);
    msg.insert(msg.end(), bytes, bytes + len);
    while ((msg.size() & 3) != 0) msg.push_back(0);
}

void AppendXorPeerAddr(std::vector<uint8_t>& msg, uint16_t attrType, const sockaddr_in& addr)
{
    uint8_t val[8] = {};
    val[0] = 0;
    val[1] = 0x01; // IPv4
    const uint16_t xport = ntohs(addr.sin_port) ^ 0x2112;
    val[2] = static_cast<uint8_t>(xport >> 8);
    val[3] = static_cast<uint8_t>(xport & 0xFF);
    const uint8_t* ip = reinterpret_cast<const uint8_t*>(&addr.sin_addr);
    val[4] = ip[0] ^ 0x21;
    val[5] = ip[1] ^ 0x12;
    val[6] = ip[2] ^ 0xA4;
    val[7] = ip[3] ^ 0x42;
    AppendStunAttr(msg, attrType, val, 8);
}

void FinalizeStunMsg(std::vector<uint8_t>& msg, const STurnState* auth)
{
    if (auth && !auth->username.empty() && !auth->realm.empty() && !auth->nonce.empty())
    {
        AppendStunAttr(msg, 0x0006, auth->username.c_str(), static_cast<uint16_t>(auth->username.size()));
        AppendStunAttr(msg, 0x0014, auth->realm.c_str(), static_cast<uint16_t>(auth->realm.size()));
        AppendStunAttr(msg, 0x0015, auth->nonce.c_str(), static_cast<uint16_t>(auth->nonce.size()));

        // Length field must include MESSAGE-INTEGRITY (24 bytes) before computing HMAC-SHA1
        const uint16_t lenWithMi = static_cast<uint16_t>((msg.size() - 20) + 24);
        msg[2] = static_cast<uint8_t>(lenWithMi >> 8);
        msg[3] = static_cast<uint8_t>(lenWithMi & 0xFF);

        uint8_t hmac[20] = {};
        ComputeHmacSha1(auth->ha1, 16, msg.data(), msg.size(), hmac);
        AppendStunAttr(msg, 0x0008, hmac, 20);
    }
    else
    {
        const uint16_t bodyLen = static_cast<uint16_t>(msg.size() - 20);
        msg[2] = static_cast<uint8_t>(bodyLen >> 8);
        msg[3] = static_cast<uint8_t>(bodyLen & 0xFF);
    }
}

std::vector<uint8_t> BeginStunMsg(uint16_t msgType, uint8_t txId[12])
{
    std::vector<uint8_t> msg(20, 0);
    msg[0] = static_cast<uint8_t>(msgType >> 8);
    msg[1] = static_cast<uint8_t>(msgType & 0xFF);
    msg[4] = 0x21; msg[5] = 0x12; msg[6] = 0xA4; msg[7] = 0x42;
    RandomBytes(txId, 12);
    memcpy(&msg[8], txId, 12);
    return msg;
}

bool TurnSendAndWait(SOCKET sock, const sockaddr_in& serverAddr, const std::vector<uint8_t>& req,
    const uint8_t txId[12], std::vector<uint8_t>& outResp, uint16_t& outType)
{
    for (int attempt = 0; attempt < 2; ++attempt)
    {
        sendto(sock, reinterpret_cast<const char*>(req.data()), static_cast<int>(req.size()), 0,
            reinterpret_cast<const sockaddr*>(&serverAddr), sizeof(serverAddr));
        const DWORD deadline = GetTickCount() + 1200;
        while (GetTickCount() < deadline)
        {
            fd_set rfds;
            FD_ZERO(&rfds);
            FD_SET(sock, &rfds);
            timeval tv = { 0, 150000 };
            if (select(0, &rfds, nullptr, nullptr, &tv) <= 0) continue;
            uint8_t buf[2048];
            sockaddr_in from = {};
            int fromLen = sizeof(from);
            const int n = recvfrom(sock, reinterpret_cast<char*>(buf), sizeof(buf), 0,
                reinterpret_cast<sockaddr*>(&from), &fromLen);
            if (n >= 20 && SameAddr(from, serverAddr) && IsStunPacket(buf, n) && memcmp(buf + 8, txId, 12) == 0)
            {
                outType = static_cast<uint16_t>((buf[0] << 8) | buf[1]);
                outResp.assign(buf, buf + n);
                return true;
            }
        }
    }
    return false;
}

bool ExtractTurnAttrs(const uint8_t* data, int len, string* outRealm, string* outNonce,
    string* outRelayIp, int* outRelayPort, sockaddr_in* outPeerAddr, const uint8_t** outDataPtr, int* outDataLen)
{
    if (!IsStunPacket(data, len)) return false;
    const uint16_t msgLen = static_cast<uint16_t>((data[2] << 8) | data[3]);
    const int end = min(len, 20 + static_cast<int>(msgLen));
    int off = 20;
    while (off + 4 <= end)
    {
        const uint16_t type = static_cast<uint16_t>((data[off] << 8) | data[off + 1]);
        const uint16_t alen = static_cast<uint16_t>((data[off + 2] << 8) | data[off + 3]);
        const int v = off + 4;
        if (v + alen > end) break;

        if (type == 0x0014 && outRealm) // REALM
            *outRealm = string(reinterpret_cast<const char*>(data + v), alen);
        else if (type == 0x0015 && outNonce) // NONCE
            *outNonce = string(reinterpret_cast<const char*>(data + v), alen);
        else if (type == 0x0016 && alen >= 8 && data[v + 1] == 0x01 && outRelayIp && outRelayPort) // XOR-RELAYED-ADDRESS
        {
            *outRelayPort = (((data[v + 2] << 8) | data[v + 3]) ^ 0x2112);
            outRelayIp->Format("%u.%u.%u.%u", data[v + 4] ^ 0x21, data[v + 5] ^ 0x12, data[v + 6] ^ 0xA4, data[v + 7] ^ 0x42);
        }
        else if (type == 0x0012 && alen >= 8 && data[v + 1] == 0x01 && outPeerAddr) // XOR-PEER-ADDRESS
        {
            memset(outPeerAddr, 0, sizeof(*outPeerAddr));
            outPeerAddr->sin_family = AF_INET;
            const uint16_t p = static_cast<uint16_t>(((data[v + 2] << 8) | data[v + 3]) ^ 0x2112);
            outPeerAddr->sin_port = htons(p);
            uint8_t* ip = reinterpret_cast<uint8_t*>(&outPeerAddr->sin_addr);
            ip[0] = data[v + 4] ^ 0x21;
            ip[1] = data[v + 5] ^ 0x12;
            ip[2] = data[v + 6] ^ 0xA4;
            ip[3] = data[v + 7] ^ 0x42;
        }
        else if (type == 0x0013 && outDataPtr && outDataLen) // DATA
        {
            *outDataPtr = data + v;
            *outDataLen = alen;
        }

        off = v + ((alen + 3) & ~3);
    }
    return true;
}

bool RequestTurnCredentials(const string& serverId, uint32_t token, STurnCreds& out)
{
    out = STurnCreds();
    if (!IsValidServerId(serverId) || token == 0) return false;
    string body;
    body.Format("{\"server_id\":\"%s\",\"token\":%u}", EscapeJson(serverId.c_str()).c_str(), token);
    string resp;
    if (!MasterHttpRequest(L"POST", "/api/nat/turn", body, resp, 3000))
        return false;
    if (ExtractJsonInt(resp, "available", 0) == 0)
        return false;
    out.host = ExtractJsonString(resp, "host");
    out.port = ExtractJsonInt(resp, "port", 3478);
    out.username = ExtractJsonString(resp, "username");
    out.credential = ExtractJsonString(resp, "credential");
    out.available = (!out.host.empty() && !out.username.empty() && !out.credential.empty());
    return out.available;
}

bool TurnAllocate(SOCKET sock, const STurnCreds& creds, STurnState& turn)
{
    turn = STurnState();
    if (!ResolveIpv4(creds.host.c_str(), creds.port, turn.serverAddr)) return false;

    const uint8_t udpTransport[4] = { 17, 0, 0, 0 }; // UDP = 17
    uint8_t tx1[12];
    auto req1 = BeginStunMsg(0x0003, tx1); // Allocate
    AppendStunAttr(req1, 0x0019, udpTransport, 4); // REQUESTED-TRANSPORT
    FinalizeStunMsg(req1, nullptr);

    std::vector<uint8_t> resp1;
    uint16_t type1 = 0;
    if (!TurnSendAndWait(sock, turn.serverAddr, req1, tx1, resp1, type1)) return false;
    if (type1 != 0x0113) return false; // Expect 401 Allocate Error with REALM + NONCE

    ExtractTurnAttrs(resp1.data(), static_cast<int>(resp1.size()), &turn.realm, &turn.nonce, nullptr, nullptr, nullptr, nullptr, nullptr);
    if (turn.realm.empty() || turn.nonce.empty()) return false;

    turn.username = creds.username;
    const string keyStr = turn.username + ":" + turn.realm + ":" + creds.credential;
    if (!ComputeMd5(reinterpret_cast<const uint8_t*>(keyStr.c_str()), keyStr.size(), turn.ha1))
        return false;

    uint8_t tx2[12];
    auto req2 = BeginStunMsg(0x0003, tx2);
    AppendStunAttr(req2, 0x0019, udpTransport, 4);
    FinalizeStunMsg(req2, &turn);

    std::vector<uint8_t> resp2;
    uint16_t type2 = 0;
    if (!TurnSendAndWait(sock, turn.serverAddr, req2, tx2, resp2, type2) || type2 != 0x0103)
        return false;

    ExtractTurnAttrs(resp2.data(), static_cast<int>(resp2.size()), nullptr, nullptr, &turn.relayIp, &turn.relayPort, nullptr, nullptr, nullptr);
    if (turn.relayIp.empty() || turn.relayPort <= 0) return false;

    turn.active = true;
    turn.lastRefreshTick = GetTickCount();
    NatLog("[CrysisCoop] NAT TURN allocated relay=%s:%d via %s:%d",
        turn.relayIp.c_str(), turn.relayPort, creds.host.c_str(), creds.port);
    return true;
}

bool TurnCreatePermission(SOCKET sock, const STurnState& turn, const char* peerIp)
{
    sockaddr_in peer = {};
    if (!ResolveIpv4(peerIp, 0, peer)) return false;
    uint8_t tx[12];
    auto req = BeginStunMsg(0x0008, tx); // CreatePermission
    AppendXorPeerAddr(req, 0x0012, peer);
    FinalizeStunMsg(req, &turn);
    std::vector<uint8_t> resp;
    uint16_t rtype = 0;
    return TurnSendAndWait(sock, turn.serverAddr, req, tx, resp, rtype) && rtype == 0x0108;
}

bool TurnChannelBindWait(SOCKET sock, const STurnState& turn, const sockaddr_in& peer)
{
    uint8_t tx[12];
    auto req = BeginStunMsg(0x0009, tx); // ChannelBind
    const uint8_t ch[4] = { static_cast<uint8_t>(turn.channel >> 8), static_cast<uint8_t>(turn.channel & 0xFF), 0, 0 };
    AppendStunAttr(req, 0x000C, ch, 4); // CHANNEL-NUMBER
    AppendXorPeerAddr(req, 0x0012, peer);
    FinalizeStunMsg(req, &turn);
    std::vector<uint8_t> resp;
    uint16_t rtype = 0;
    return TurnSendAndWait(sock, turn.serverAddr, req, tx, resp, rtype) && rtype == 0x0109;
}

void TurnSendChannelBind(SOCKET sock, const STurnState& turn, const sockaddr_in& peer)
{
    uint8_t tx[12];
    auto req = BeginStunMsg(0x0009, tx); // ChannelBind
    const uint8_t ch[4] = { static_cast<uint8_t>(turn.channel >> 8), static_cast<uint8_t>(turn.channel & 0xFF), 0, 0 };
    AppendStunAttr(req, 0x000C, ch, 4); // CHANNEL-NUMBER
    AppendXorPeerAddr(req, 0x0012, peer);
    FinalizeStunMsg(req, &turn);
    sendto(sock, reinterpret_cast<const char*>(req.data()), static_cast<int>(req.size()), 0,
        reinterpret_cast<const sockaddr*>(&turn.serverAddr), sizeof(turn.serverAddr));
}

void TurnSendRefresh(SOCKET sock, const STurnState& turn, uint32_t lifetimeSec)
{
    uint8_t tx[12];
    auto req = BeginStunMsg(0x0004, tx); // Refresh
    const uint8_t lt[4] = {
        static_cast<uint8_t>((lifetimeSec >> 24) & 0xFF),
        static_cast<uint8_t>((lifetimeSec >> 16) & 0xFF),
        static_cast<uint8_t>((lifetimeSec >> 8) & 0xFF),
        static_cast<uint8_t>(lifetimeSec & 0xFF)
    };
    AppendStunAttr(req, 0x000D, lt, 4); // LIFETIME
    FinalizeStunMsg(req, &turn);
    sendto(sock, reinterpret_cast<const char*>(req.data()), static_cast<int>(req.size()), 0,
        reinterpret_cast<const sockaddr*>(&turn.serverAddr), sizeof(turn.serverAddr));
}

void TurnSendIndication(SOCKET sock, const STurnState& turn, const sockaddr_in& peer, const uint8_t* payload, int len)
{
    uint8_t tx[12];
    auto req = BeginStunMsg(0x0016, tx); // Send Indication
    AppendXorPeerAddr(req, 0x0012, peer);
    AppendStunAttr(req, 0x0013, payload, static_cast<uint16_t>(len)); // DATA
    FinalizeStunMsg(req, nullptr);
    sendto(sock, reinterpret_cast<const char*>(req.data()), static_cast<int>(req.size()), 0,
        reinterpret_cast<const sockaddr*>(&turn.serverAddr), sizeof(turn.serverAddr));
}

void TurnSendChannelData(SOCKET sock, const STurnState& turn, const uint8_t* payload, int len)
{
    if (len <= 0 || len > 1500) return;
    uint8_t frame[1600];
    frame[0] = static_cast<uint8_t>(turn.channel >> 8);
    frame[1] = static_cast<uint8_t>(turn.channel & 0xFF);
    frame[2] = static_cast<uint8_t>((len >> 8) & 0xFF);
    frame[3] = static_cast<uint8_t>(len & 0xFF);
    memcpy(frame + 4, payload, static_cast<size_t>(len));
    sendto(sock, reinterpret_cast<const char*>(frame), len + 4, 0,
        reinterpret_cast<const sockaddr*>(&turn.serverAddr), sizeof(turn.serverAddr));
}

// ---------------------------------------------------------------------------
// Host NAT Threads (UPnP + STUN + Multi-Peer Local Demuxing Relay)
// ---------------------------------------------------------------------------

void ParsePendingPunchesJson(const string& json, std::vector<SPunchRequest>& out)
{
    size_t colon = 0;
    if (!FindJsonKeyColon(json, "requests", colon)) return;
    size_t pos = json.find('[', colon + 1);
    if (pos == string::npos) return;
    ++pos;

    while (pos < json.size())
    {
        while (pos < json.size() && json[pos] != '{' && json[pos] != ']')
            ++pos;
        if (pos >= json.size() || json[pos] == ']') break;

        const size_t objStart = pos;
        int depth = 0;
        bool inString = false;
        bool escaped = false;
        size_t objEnd = string::npos;
        for (size_t i = objStart; i < json.size(); ++i)
        {
            const char c = json[i];
            if (inString)
            {
                if (escaped) escaped = false;
                else if (c == '\\') escaped = true;
                else if (c == '"') inString = false;
            }
            else
            {
                if (c == '"') inString = true;
                else if (c == '{') ++depth;
                else if (c == '}')
                {
                    if (--depth == 0)
                    {
                        objEnd = i;
                        break;
                    }
                }
            }
        }
        if (objEnd == string::npos) break;

        const string obj = json.substr(objStart, objEnd - objStart + 1);
        SPunchRequest req;
        req.clientIp = ExtractJsonString(obj, "client_ip");
        req.clientPort = ExtractJsonInt(obj, "client_port", 0);
        req.clientNat = ExtractJsonString(obj, "client_nat");
        req.token = ExtractJsonUInt(obj, "token", 0);
        uint8_t ipOctets[4];
        if (ParseIpv4(req.clientIp.c_str(), ipOctets) && req.clientPort >= 1 && req.clientPort <= 65535 && req.token != 0)
            out.push_back(req);
        pos = objEnd + 1;
    }
}

// ---------------------------------------------------------------------------
// Host WebSocket Push Signaling (WinHTTP, dynamically loaded for Win7/Wine safety)
// ---------------------------------------------------------------------------

constexpr DWORD CoopWinHttpOptionUpgradeWebSocket = 114;
constexpr DWORD CoopWsBufUtf8Message = 2;
constexpr DWORD CoopWsBufUtf8Fragment = 3;
constexpr DWORD CoopWsBufClose = 4;
constexpr USHORT CoopWsCloseNormal = 1000;

using PfnWinHttpWsCompleteUpgrade = HINTERNET(WINAPI*)(HINTERNET, DWORD_PTR);
using PfnWinHttpWsSend = DWORD(WINAPI*)(HINTERNET, DWORD, PVOID, DWORD);
using PfnWinHttpWsReceive = DWORD(WINAPI*)(HINTERNET, PVOID, DWORD, DWORD*, DWORD*);
using PfnWinHttpWsShutdown = DWORD(WINAPI*)(HINTERNET, USHORT, PVOID, DWORD);

struct SWinHttpWsApi
{
    bool probed = false;
    bool available = false;
    PfnWinHttpWsCompleteUpgrade completeUpgrade = nullptr;
    PfnWinHttpWsSend send = nullptr;
    PfnWinHttpWsReceive receive = nullptr;
    PfnWinHttpWsShutdown shutdown = nullptr;
};

SWinHttpWsApi s_wsApi;

bool EnsureWinHttpWsApi()
{
    if (s_wsApi.probed) return s_wsApi.available;
    s_wsApi.probed = true;
    HMODULE mod = GetModuleHandleW(L"winhttp.dll");
    if (!mod) mod = LoadLibraryW(L"winhttp.dll");
    if (!mod) return false;
    s_wsApi.completeUpgrade = reinterpret_cast<PfnWinHttpWsCompleteUpgrade>(GetProcAddress(mod, "WinHttpWebSocketCompleteUpgrade"));
    s_wsApi.send = reinterpret_cast<PfnWinHttpWsSend>(GetProcAddress(mod, "WinHttpWebSocketSend"));
    s_wsApi.receive = reinterpret_cast<PfnWinHttpWsReceive>(GetProcAddress(mod, "WinHttpWebSocketReceive"));
    s_wsApi.shutdown = reinterpret_cast<PfnWinHttpWsShutdown>(GetProcAddress(mod, "WinHttpWebSocketShutdown"));
    s_wsApi.available = (s_wsApi.completeUpgrade && s_wsApi.send && s_wsApi.receive);
    return s_wsApi.available;
}

struct SHostWsSession
{
    HINTERNET hSession = nullptr;
    HINTERNET hConnect = nullptr;
    HINTERNET hWs = nullptr;
    HANDLE recvThread = nullptr;
    volatile LONG closed = 0;
    volatile LONG lastRecvTick = 0;
    string serverId;
};

void SetHostSignalMode(const char* mode)
{
    if (s_lockInit) EnterCriticalSection(&s_lock);
    s_hostSignalMode = mode ? mode : "off";
    if (s_lockInit) LeaveCriticalSection(&s_lock);
}

DWORD WINAPI HostWsRecvThreadProc(LPVOID param)
{
    SHostWsSession* ws = reinterpret_cast<SHostWsSession*>(param);
    if (!ws || !ws->hWs) return 0;

    char buf[4096];
    string msg;
    while (InterlockedCompareExchange(&s_hostStop, 0, 0) == 0)
    {
        DWORD bytesRead = 0;
        DWORD bufType = 0;
        const DWORD err = s_wsApi.receive(ws->hWs, buf, sizeof(buf), &bytesRead, &bufType);
        if (err != NO_ERROR) break;
        if (bufType == CoopWsBufClose) break;

        InterlockedExchange(&ws->lastRecvTick, static_cast<LONG>(GetTickCount()));

        if (bufType == CoopWsBufUtf8Message || bufType == CoopWsBufUtf8Fragment)
        {
            if (msg.size() + bytesRead > HostWsMaxMessageBytes)
                break;
            if (bytesRead > 0)
                msg.append(buf, bytesRead);

            if (bufType == CoopWsBufUtf8Message)
            {
                if (msg != "pong" && !msg.empty())
                {
                    std::vector<SPunchRequest> incoming;
                    ParsePendingPunchesJson(msg, incoming);
                    if (!incoming.empty())
                    {
                        if (s_lockInit) EnterCriticalSection(&s_lock);
                        for (const auto& r : incoming)
                        {
                            if (s_pendingPunches.size() >= MaxPendingPunches) break;
                            s_pendingPunches.push_back(r);
                        }
                        if (s_lockInit) LeaveCriticalSection(&s_lock);
                    }
                }
                msg.clear();
            }
        }
    }

    InterlockedExchange(&ws->closed, 1);
    return 0;
}

void HostWsClose(SHostWsSession& ws, bool graceful)
{
    if (ws.hWs)
    {
        if (graceful && s_wsApi.shutdown && InterlockedCompareExchange(&ws.closed, 0, 0) == 0)
        {
            s_wsApi.shutdown(ws.hWs, CoopWsCloseNormal, nullptr, 0);
            if (ws.recvThread)
                WaitForSingleObject(ws.recvThread, 250);
        }
        WinHttpCloseHandle(ws.hWs);
        ws.hWs = nullptr;
    }
    if (ws.recvThread)
    {
        WaitForSingleObject(ws.recvThread, 2000);
        CloseHandle(ws.recvThread);
        ws.recvThread = nullptr;
    }
    if (ws.hConnect)
    {
        WinHttpCloseHandle(ws.hConnect);
        ws.hConnect = nullptr;
    }
    if (ws.hSession)
    {
        WinHttpCloseHandle(ws.hSession);
        ws.hSession = nullptr;
    }
    InterlockedExchange(&ws.closed, 1);
    ws.serverId.clear();
}

bool HostWsConnect(const string& serverId, const string& sessionKey, SHostWsSession& out, DWORD& outStatus)
{
    outStatus = 0;
    if (!EnsureWinHttpWsApi())
    {
        outStatus = 501;
        return false;
    }

    const string host = MasterHostString();
    if (host.empty()) return false;
    const bool isLocal = (host == "127.0.0.1" || host == "localhost");
    const std::wstring wHost = ToWide(host.c_str());

    string pathUtf8;
    pathUtf8.Format("/api/nat/ws?server_id=%s&key=%s",
        UrlEncode(serverId).c_str(), UrlEncode(sessionKey).c_str());
    const std::wstring wPath = ToWide(pathUtf8.c_str());

    wchar_t ua[128];
    swprintf_s(ua, L"CrysisCoop/%S", COOP_VERSION);

    HINTERNET hSession = WinHttpOpen(ua, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
        WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) return false;

    WinHttpSetTimeouts(hSession, 5000, 5000, 5000, 5000);

    HINTERNET hConnect = WinHttpConnect(hSession, wHost.c_str(),
        static_cast<INTERNET_PORT>(isLocal ? 80 : 443), 0);
    if (!hConnect)
    {
        WinHttpCloseHandle(hSession);
        return false;
    }

    HINTERNET hRequest = WinHttpOpenRequest(hConnect, L"GET", wPath.c_str(), nullptr,
        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, isLocal ? 0 : WINHTTP_FLAG_SECURE);
    if (!hRequest)
    {
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return false;
    }

    if (!WinHttpSetOption(hRequest, CoopWinHttpOptionUpgradeWebSocket, nullptr, 0))
    {
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return false;
    }

    const BOOL sent = WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0, nullptr, 0, 0, 0);
    if (!sent || !WinHttpReceiveResponse(hRequest, nullptr))
    {
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return false;
    }

    DWORD statusSize = sizeof(outStatus);
    WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
        WINHTTP_HEADER_NAME_BY_INDEX, &outStatus, &statusSize, WINHTTP_NO_HEADER_INDEX);
    if (outStatus != 101)
    {
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return false;
    }

    HINTERNET hWs = s_wsApi.completeUpgrade(hRequest, 0);
    WinHttpCloseHandle(hRequest);
    if (!hWs)
    {
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return false;
    }

    // Idle WebSocket relies on our 30s ping / 10s pong watchdog instead of a blocking receive timeout.
    WinHttpSetTimeouts(hSession, 5000, 5000, 5000, 0);

    out.hSession = hSession;
    out.hConnect = hConnect;
    out.hWs = hWs;
    out.serverId = serverId;
    InterlockedExchange(&out.closed, 0);
    InterlockedExchange(&out.lastRecvTick, static_cast<LONG>(GetTickCount()));

    out.recvThread = CreateThread(nullptr, 0, HostWsRecvThreadProc, &out, 0, nullptr);
    if (!out.recvThread)
    {
        HostWsClose(out, false);
        return false;
    }
    return true;
}

DWORD WINAPI HostControlThreadProc(LPVOID)
{
    const int svPort = s_hostSvPort;

    // 1. UPnP automatic port forwarding
    if (CCoopNat::IsUpnpEnabled())
    {
        SUpnpGateway gw;
        bool verified = false;
        const bool mapped = UpnpOpenMapping(gw, svPort, verified);
        if (s_lockInit) EnterCriticalSection(&s_lock);
        s_upnpGateway = gw;
        s_hostInfo.upnpMapped = mapped;
        s_hostInfo.upnpGateway = gw.valid ? gw.controlHost : string();
        s_hostInfo.upnpWanIp = gw.wanIp;
        s_hostInfo.cgnatDetected = gw.isCgnat || gw.isPrivateWan;
        s_hostInfo.upnpDirectOk = mapped && !gw.isCgnat && !gw.isPrivateWan && !gw.wanIp.empty();
        if (s_hostInfo.upnpDirectOk) s_hostInfo.natType = "direct";
        if (!gw.localIp.empty()) s_hostInfo.localIp = gw.localIp;
        s_natNotifyPending = true;
        if (s_lockInit) LeaveCriticalSection(&s_lock);

        if (!mapped)
            NatLog("[CrysisCoop] NAT UPnP unavailable (no IGD found or mapping rejected); STUN hole punching active");
    }

    DWORD lastRenewTick = GetTickCount();
    DWORD lastPollTick = 0;
    DWORD serverPollMs = HostPollIntervalMs;
    DWORD backoffMs = 0;
    bool reannounceSent = false;

    SHostWsSession ws;
    bool wsConnected = false;
    bool wsPermanentFallback = false;
    DWORD wsNextTryTick = 0;
    DWORD wsLastPingTick = 0;
    bool wsPingInFlight = false;
    DWORD wsReconnectBackoffMs = 0;

    // 2. Receive punch requests (WebSocket push primary, HTTP /api/nat/pending fallback) & renew UPnP lease
    while (InterlockedCompareExchange(&s_hostStop, 0, 0) == 0)
    {
        const DWORD now = GetTickCount();

        if (InterlockedExchange(&s_hostPollWake, 0) != 0)
        {
            backoffMs = 0;
            wsReconnectBackoffMs = 0;
            InterlockedExchange(&s_hostInBackoff, 0);
            reannounceSent = false;
            lastPollTick = 0;
            wsNextTryTick = 0;
        }

        if (CCoopNat::IsNatEnabled())
        {
            string serverId, sessionKey;
            if (s_lockInit) EnterCriticalSection(&s_lock);
            serverId = s_hostInfo.serverId;
            sessionKey = s_hostInfo.sessionKey;
            if (s_lockInit) LeaveCriticalSection(&s_lock);

            // 2a. Maintain active WebSocket push channel
            if (wsConnected)
            {
                const bool idChanged = (ws.serverId != serverId);
                const bool peerClosed = (InterlockedCompareExchange(&ws.closed, 0, 0) != 0);
                if (idChanged || peerClosed)
                {
                    HostWsClose(ws, idChanged);
                    wsConnected = false;
                    wsPingInFlight = false;
                    SetHostSignalMode("poll");
                    if (idChanged)
                    {
                        wsNextTryTick = 0;
                        wsReconnectBackoffMs = 0;
                    }
                    else
                    {
                        wsReconnectBackoffMs = (wsReconnectBackoffMs == 0) ? 2000u : min<DWORD>(wsReconnectBackoffMs * 2u, HostPollMaxBackoffMs);
                        wsNextTryTick = now + wsReconnectBackoffMs;
                        if (wsReconnectBackoffMs <= 4000u)
                            lastPollTick = now; // Let a quick WS reconnect run before falling back to HTTP poll
                        NatLog("[CrysisCoop] NAT host WebSocket closed; reconnecting in %lums", wsReconnectBackoffMs);
                    }
                }
                else
                {
                    const DWORD lastRecv = static_cast<DWORD>(InterlockedCompareExchange(&ws.lastRecvTick, 0, 0));
                    if (wsPingInFlight)
                    {
                        if (static_cast<LONG>(lastRecv - wsLastPingTick) >= 0)
                        {
                            wsPingInFlight = false;
                            wsReconnectBackoffMs = 0;
                        }
                        else if (now - wsLastPingTick >= HostWsPongTimeoutMs)
                        {
                            NatLog("[CrysisCoop] NAT host WebSocket ping timed out; reconnecting");
                            HostWsClose(ws, false);
                            wsConnected = false;
                            wsPingInFlight = false;
                            SetHostSignalMode("poll");
                            wsNextTryTick = now + 2000u;
                        }
                    }
                    else if (now - wsLastPingTick >= HostWsPingIntervalMs)
                    {
                        char pingMsg[4] = { 'p', 'i', 'n', 'g' };
                        if (s_wsApi.send(ws.hWs, CoopWsBufUtf8Message, pingMsg, 4) != NO_ERROR)
                        {
                            NatLog("[CrysisCoop] NAT host WebSocket ping send failed; reconnecting");
                            HostWsClose(ws, false);
                            wsConnected = false;
                            wsPingInFlight = false;
                            SetHostSignalMode("poll");
                            wsNextTryTick = now + 2000u;
                        }
                        else
                        {
                            wsLastPingTick = now;
                            wsPingInFlight = true;
                        }
                    }
                }
            }

            // 2b. Connect WebSocket when disconnected and due
            if (!wsConnected && !wsPermanentFallback && !serverId.empty() && !sessionKey.empty() &&
                (wsNextTryTick == 0 || static_cast<LONG>(now - wsNextTryTick) >= 0))
            {
                DWORD wsStatus = 0;
                if (HostWsConnect(serverId, sessionKey, ws, wsStatus))
                {
                    wsConnected = true;
                    backoffMs = 0;
                    InterlockedExchange(&s_hostInBackoff, 0);
                    reannounceSent = false;
                    wsLastPingTick = GetTickCount();
                    wsPingInFlight = false;
                    SetHostSignalMode("ws");
                    NatLog("[CrysisCoop] NAT host WebSocket connected id=%s", serverId.c_str());
                }
                else if (wsStatus == 404 || wsStatus == 426 || wsStatus == 501)
                {
                    wsPermanentFallback = true;
                    SetHostSignalMode("poll");
                    NatLog("[CrysisCoop] NAT host WebSocket unavailable (status=%lu); using HTTP polling", wsStatus);
                }
                else if (wsStatus == 403)
                {
                    backoffMs = (backoffMs == 0) ? 4000u : min<DWORD>(backoffMs * 2u, HostPollMaxBackoffMs);
                    InterlockedExchange(&s_hostInBackoff, 1);
                    wsNextTryTick = now + backoffMs;
                    lastPollTick = now; // Wait for re-announce before polling too
                    if (!reannounceSent)
                    {
                        reannounceSent = true;
                        if (s_lockInit) EnterCriticalSection(&s_lock);
                        s_natNotifyPending = true;
                        if (s_lockInit) LeaveCriticalSection(&s_lock);
                    }
                }
                else
                {
                    wsNextTryTick = now + HostWsRetryFromPollMs;
                    lastPollTick = 0;
                    SetHostSignalMode("poll");
                    NatLog("[CrysisCoop] NAT host WebSocket connect failed (status=%lu); falling back to HTTP polling", wsStatus);
                }
            }

            // 2c. HTTP polling fallback (only active while WebSocket is not connected)
            if (!wsConnected && !serverId.empty() && !sessionKey.empty())
            {
                const bool isFull = (InterlockedCompareExchange(&s_hostFull, 0, 0) != 0);
                DWORD pollIntervalMs = isFull ? HostPollFullIntervalMs : serverPollMs;
                if (backoffMs > pollIntervalMs)
                    pollIntervalMs = backoffMs;

                if (lastPollTick == 0 || (now - lastPollTick >= pollIntervalMs))
                {
                    lastPollTick = now;
                    string path;
                    path.Format("/api/nat/pending?server_id=%s&key=%s",
                        UrlEncode(serverId).c_str(), UrlEncode(sessionKey).c_str());
                    string resp;
                    DWORD httpStatus = 0;
                    if (MasterHttpRequest(L"GET", path, "", resp, 2500, &httpStatus))
                    {
                        backoffMs = 0;
                        InterlockedExchange(&s_hostInBackoff, 0);
                        reannounceSent = false;

                        if (!isFull)
                        {
                            const int hintMs = ExtractJsonInt(resp, "poll_ms", 0);
                            if (hintMs >= 1000 && hintMs <= static_cast<int>(HostPollMaxHintMs))
                                serverPollMs = static_cast<DWORD>(hintMs);
                        }

                        std::vector<SPunchRequest> incoming;
                        ParsePendingPunchesJson(resp, incoming);
                        if (!incoming.empty())
                        {
                            if (s_lockInit) EnterCriticalSection(&s_lock);
                            for (const auto& r : incoming)
                            {
                                if (s_pendingPunches.size() >= MaxPendingPunches) break;
                                s_pendingPunches.push_back(r);
                            }
                            if (s_lockInit) LeaveCriticalSection(&s_lock);
                        }
                    }
                    else
                    {
                        // Exponential backoff on HTTP/network errors (prevents 403/429 request storms)
                        backoffMs = (backoffMs == 0) ? 4000u : (backoffMs * 2u);
                        if (backoffMs > HostPollMaxBackoffMs)
                            backoffMs = HostPollMaxBackoffMs;
                        InterlockedExchange(&s_hostInBackoff, 1);

                        if (httpStatus == 403 && !reannounceSent)
                        {
                            reannounceSent = true;
                            if (s_lockInit) EnterCriticalSection(&s_lock);
                            s_natNotifyPending = true;
                            if (s_lockInit) LeaveCriticalSection(&s_lock);
                        }
                    }
                }
            }
        }

        if (CCoopNat::IsUpnpEnabled() && now - lastRenewTick >= UpnpRenewIntervalMs)
        {
            lastRenewTick = now;
            if (s_upnpGateway.valid && !s_upnpGateway.permanentLease)
            {
                bool verified = false;
                UpnpOpenMapping(s_upnpGateway, svPort, verified);
            }
        }

        Sleep(100);
    }

    if (wsConnected)
        HostWsClose(ws, true);
    SetHostSignalMode("off");
    return 0;
}

DWORD WINAPI HostUdpThreadProc(LPVOID)
{
    const int svPort = s_hostSvPort;
    SOCKET extSock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (extSock == INVALID_SOCKET)
    {
        NatLog("[CrysisCoop] NAT host failed to open external UDP socket err=%d", WSAGetLastError());
        return 0;
    }
    ConfigureUdpSocket(extSock, false);

    sockaddr_in bindAddr = {};
    bindAddr.sin_family = AF_INET;
    bindAddr.sin_addr.s_addr = INADDR_ANY;
    bindAddr.sin_port = 0;
    if (bind(extSock, reinterpret_cast<sockaddr*>(&bindAddr), sizeof(bindAddr)) != 0)
    {
        NatLog("[CrysisCoop] NAT host bind failed err=%d", WSAGetLastError());
        closesocket(extSock);
        return 0;
    }

    s_hostExtSock = extSock;

    // Initial STUN discovery (determines external IP:port and Cone vs Symmetric NAT)
    string stunIp, natType;
    int stunPort = 0;
    if (ProbeStunOnSocket(extSock, stunIp, stunPort, natType))
    {
        if (s_lockInit) EnterCriticalSection(&s_lock);
        s_hostInfo.stunIp = stunIp;
        s_hostInfo.stunPort = stunPort;
        if (!s_hostInfo.upnpDirectOk) s_hostInfo.natType = natType;
        s_natNotifyPending = true;
        if (s_lockInit) LeaveCriticalSection(&s_lock);
        NatLog("[CrysisCoop] NAT host STUN ready external=%s:%d nat=%s local=%s localPort=%u",
            stunIp.c_str(), stunPort, natType.c_str(), s_hostInfo.localIp.c_str(), LocalSocketPort(extSock));
    }
    else
    {
        NatLog("[CrysisCoop] NAT host STUN probe failed (offline or UDP blocked)");
    }

    // Switch to non-blocking for ultra-fast select() forwarding loop
    ConfigureUdpSocket(extSock, true);

    sockaddr_in stunKeepaliveDst = {};
    const bool hasStunDst = ResolveIpv4("stun.cloudflare.com", 3478, stunKeepaliveDst) ||
        ResolveIpv4("stun.l.google.com", 19302, stunKeepaliveDst);
    uint8_t keepaliveTxId[12] = {};
    DWORD lastStunTick = GetTickCount();

    sockaddr_in svAddr = {};
    svAddr.sin_family = AF_INET;
    svAddr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    svAddr.sin_port = htons(static_cast<uint16_t>(svPort));

    SHostPeer peers[MaxHostPeers];
    uint8_t pktBuf[2048];

    auto closePeer = [](SHostPeer& p) {
        if (p.localSock != INVALID_SOCKET)
        {
            closesocket(p.localSock);
            p.localSock = INVALID_SOCKET;
        }
        p.active = false;
        p.punched = false;
        p.repunching = false;
    };

    // -coop_natremaptest <s> (scripts/nat-test.ps1): once a peer has been connected for <s> seconds, move to a new
    // UDP socket, which gives the host a new NAT mapping as a CGNAT remap would.
    const ICmdLineArg* remapArg = gEnv && gEnv->pSystem && gEnv->pSystem->GetICmdLine() ?
        gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_natremaptest") : nullptr;
    bool remapTestPending = remapArg != nullptr;
    const DWORD remapAfterMs = remapArg && remapArg->GetIValue() > 0 ? static_cast<DWORD>(remapArg->GetIValue()) * 1000u : 20000u;

    while (InterlockedCompareExchange(&s_hostStop, 0, 0) == 0)
    {
        const DWORD now = GetTickCount();

        if (remapTestPending)
        {
            for (int i = 0; i < MaxHostPeers && remapTestPending; ++i)
            {
                if (!peers[i].active || !peers[i].punched || now - peers[i].createdTick < remapAfterMs) continue;
                SOCKET moved = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
                sockaddr_in anyAddr = {};
                anyAddr.sin_family = AF_INET;
                anyAddr.sin_addr.s_addr = INADDR_ANY;
                if (moved == INVALID_SOCKET || bind(moved, reinterpret_cast<sockaddr*>(&anyAddr), sizeof(anyAddr)) != 0)
                {
                    if (moved != INVALID_SOCKET) closesocket(moved);
                    continue;
                }
                ConfigureUdpSocket(moved, true);
                NatLog("[CrysisCoop] NAT host test remap localPort=%u -> %u", LocalSocketPort(extSock), LocalSocketPort(moved));
                closesocket(extSock);
                extSock = moved;
                s_hostExtSock = moved;
                lastStunTick = now - StunKeepaliveIntervalMs; // learn the new mapping now
                remapTestPending = false;
            }
        }

        // 1. Drain incoming punch requests from HostControlThread
        std::vector<SPunchRequest> newReqs;
        if (s_lockInit) EnterCriticalSection(&s_lock);
        if (!s_pendingPunches.empty())
            newReqs.swap(s_pendingPunches);
        if (s_lockInit) LeaveCriticalSection(&s_lock);

        for (const auto& req : newReqs)
        {
            // Defense-in-depth: never send UDP punches to private/loopback/reserved IPs
            if (!IsPublicIpv4(req.clientIp.c_str())) continue;

            sockaddr_in target = {};
            if (!ResolveIpv4(req.clientIp.c_str(), req.clientPort, target)) continue;

            // Reuse existing slot for same token, or pick free / oldest UN-PUNCHED slot.
            // Never evict an actively connected (punched) player for a new punch request.
            int slot = -1;
            int existingTokenSlot = -1;
            int oldestUnpunchedSlot = -1;
            DWORD oldestUnpunchedTick = 0xFFFFFFFFu;
            int unpunchedFromSameIp = 0;
            for (int i = 0; i < MaxHostPeers; ++i)
            {
                if (peers[i].active && peers[i].token == req.token)
                {
                    existingTokenSlot = i;
                    break;
                }
                if (!peers[i].active && slot < 0)
                    slot = i;
                if (peers[i].active && !peers[i].punched)
                {
                    if (peers[i].remoteAddr.sin_addr.s_addr == target.sin_addr.s_addr)
                        ++unpunchedFromSameIp;
                    if (peers[i].createdTick < oldestUnpunchedTick)
                    {
                        oldestUnpunchedTick = peers[i].createdTick;
                        oldestUnpunchedSlot = i;
                    }
                }
            }
            if (existingTokenSlot >= 0)
            {
                slot = existingTokenSlot;
            }
            else
            {
                if (unpunchedFromSameIp >= MaxUnpunchedPerIp) continue;
                if (slot < 0) slot = oldestUnpunchedSlot;
                if (slot < 0) continue; // All slots actively connected; refuse to evict players
            }

            SHostPeer& p = peers[slot];
            if (p.active && p.token == req.token && p.punched)
            {
                // A connected client re-punches after its or our NAT mapping changed: punch back to its new
                // endpoint without dropping the address that may still work.
                p.spraySymmetric = (req.clientNat == "symmetric");
                p.repunching = true;
                p.repunchAddr = target;
                p.repunchTick = now;
                p.lastPunchTick = now;
                NatLog("[CrysisCoop] NAT host re-punching client=%s:%d nat=%s token=%08X",
                    req.clientIp.c_str(), req.clientPort, req.clientNat.c_str(), req.token);
                SendPunchBurst(extSock, target, p.token, p.spraySymmetric);
                continue;
            }
            if (!p.active || p.token != req.token)
            {
                closePeer(p);
                SOCKET ls = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
                if (ls == INVALID_SOCKET) continue;
                ConfigureUdpSocket(ls, true);

                sockaddr_in lb = {};
                lb.sin_family = AF_INET;
                lb.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
                lb.sin_port = 0;
                if (bind(ls, reinterpret_cast<sockaddr*>(&lb), sizeof(lb)) != 0 ||
                    connect(ls, reinterpret_cast<sockaddr*>(&svAddr), sizeof(svAddr)) != 0)
                {
                    closesocket(ls);
                    continue;
                }
                int lbLen = sizeof(lb);
                getsockname(ls, reinterpret_cast<sockaddr*>(&lb), &lbLen);

                p.active = true;
                p.punched = false;
                p.token = req.token;
                p.localSock = ls;
                p.localPort = ntohs(lb.sin_port);
                p.createdTick = now;
                p.lastRecvTick = now;
            }

            p.remoteAddr = target;
            p.initialPort = req.clientPort;
            p.spraySymmetric = (req.clientNat == "symmetric");
            p.lastPunchTick = now;
            p.lastKeepTick = now;

            NatLog("[CrysisCoop] NAT host punching client=%s:%d nat=%s token=%08X localPort=%u",
                req.clientIp.c_str(), req.clientPort, req.clientNat.c_str(), req.token, p.localPort);
            SendPunchBurst(extSock, p.remoteAddr, p.token, p.spraySymmetric);
        }

        // 2. Periodic STUN keepalive (keeps CGNAT port mapping alive & detects external port changes)
        if (hasStunDst && now - lastStunTick >= StunKeepaliveIntervalMs)
        {
            lastStunTick = now;
            uint8_t req[20];
            BuildStunBindingRequest(req, keepaliveTxId);
            sendto(extSock, reinterpret_cast<const char*>(req), 20, 0,
                reinterpret_cast<const sockaddr*>(&stunKeepaliveDst), sizeof(stunKeepaliveDst));
        }

        // 3. Punch retries, keepalives, and idle peer eviction
        for (int i = 0; i < MaxHostPeers; ++i)
        {
            SHostPeer& p = peers[i];
            if (!p.active) continue;

            const DWORD timeout = p.punched ? HostPeerIdleTimeoutMs : HostPeerUnpunchedTimeoutMs;
            if (now - p.lastRecvTick > timeout)
            {
                NatLog("[CrysisCoop] NAT host peer timed out token=%08X punched=%d localPort=%u",
                    p.token, p.punched ? 1 : 0, p.localPort);
                closePeer(p);
                continue;
            }

            if (p.repunching && now - p.repunchTick > RepunchBurstMs)
                p.repunching = false;

            if (!p.punched && (now - p.createdTick <= 10000) && (now - p.lastPunchTick >= 120))
            {
                p.lastPunchTick = now;
                SendPunchBurst(extSock, p.remoteAddr, p.token, p.spraySymmetric);
            }
            else if (p.repunching && (now - p.lastPunchTick >= 120))
            {
                p.lastPunchTick = now;
                SendPunchBurst(extSock, p.repunchAddr, p.token, p.spraySymmetric);
            }
            else if (p.punched && (now - p.lastKeepTick >= PeerKeepaliveIntervalMs))
            {
                p.lastKeepTick = now;
                SendCtrlPacket(extSock, p.remoteAddr, p.token, CtrlKeep);
            }
        }

        // 4. Wait for UDP activity across extSock and all peer localSocks
        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(extSock, &rfds);
        for (int i = 0; i < MaxHostPeers; ++i)
            if (peers[i].active && peers[i].localSock != INVALID_SOCKET)
                FD_SET(peers[i].localSock, &rfds);

        timeval tv = { 0, 20000 }; // 20ms max wait for crisp responsiveness
        const int ready = select(0, &rfds, nullptr, nullptr, &tv);
        if (ready <= 0) continue;

        // 5. Handle packets arriving from external internet / CGNAT
        if (FD_ISSET(extSock, &rfds))
        {
            for (int burst = 0; burst < 64; ++burst)
            {
                sockaddr_in from = {};
                int fromLen = sizeof(from);
                const int n = recvfrom(extSock, reinterpret_cast<char*>(pktBuf), sizeof(pktBuf), 0,
                    reinterpret_cast<sockaddr*>(&from), &fromLen);
                if (n <= 0) break;

                // STUN keepalive response?
                if (IsStunPacket(pktBuf, n))
                {
                    string newIp;
                    int newPort = 0;
                    if (ParseStunMappedAddress(pktBuf, n, keepaliveTxId, newIp, newPort))
                    {
                        bool changed = false;
                        if (s_lockInit) EnterCriticalSection(&s_lock);
                        if (s_hostInfo.stunIp != newIp || s_hostInfo.stunPort != newPort)
                        {
                            s_hostInfo.stunIp = newIp;
                            s_hostInfo.stunPort = newPort;
                            s_natNotifyPending = true;
                            changed = true;
                        }
                        if (s_lockInit) LeaveCriticalSection(&s_lock);
                        if (changed)
                        {
                            NatLog("[CrysisCoop] NAT host STUN mapping updated external=%s:%d", newIp.c_str(), newPort);
                            // Connected clients still send to the old mapping; punch them from the new one.
                            for (int i = 0; i < MaxHostPeers; ++i)
                            {
                                SHostPeer& p = peers[i];
                                if (!p.active || !p.punched) continue;
                                p.repunching = true;
                                p.repunchAddr = p.remoteAddr;
                                p.repunchTick = now;
                            }
                        }
                    }
                    continue;
                }

                // Punch / keepalive control packet?
                uint32_t tok = 0;
                uint8_t kind = 0;
                if (IsCtrlPacket(pktBuf, n, &tok, &kind))
                {
                    for (int i = 0; i < MaxHostPeers; ++i)
                    {
                        SHostPeer& p = peers[i];
                        if (!p.active || p.token != tok) continue;
                        // Prevent session hijacking: once punched, accept control packets from another IP only
                        // after the peer went silent (a CGNAT that moved it to another public IP).
                        if (p.punched && from.sin_addr.s_addr != p.remoteAddr.sin_addr.s_addr &&
                            now - p.lastRecvTick < RepunchSilenceMs)
                            continue;
                        const bool firstPunch = !p.punched;
                        if (!firstPunch && !SameAddr(p.remoteAddr, from))
                            NatLog("[CrysisCoop] NAT host peer moved token=%08X remote=%s:%u",
                                tok, FormatAddrIp(from.sin_addr).c_str(), ntohs(from.sin_port));
                        else if (p.repunching)
                            NatLog("[CrysisCoop] NAT host peer re-punched token=%08X remote=%s:%u",
                                tok, FormatAddrIp(from.sin_addr).c_str(), ntohs(from.sin_port));
                        p.remoteAddr = from; // Lock onto actual NAT-translated source address!
                        p.punched = true;
                        p.repunching = false;
                        p.lastRecvTick = now;
                        if (kind == CtrlReq || firstPunch)
                        {
                            SendCtrlPacket(extSock, from, tok, CtrlAck);
                            if (firstPunch)
                            {
                                SendCtrlPacket(extSock, from, tok, CtrlAck);
                                NatLog("[CrysisCoop] NAT host peer punched token=%08X remote=%s:%u localPort=%u",
                                    tok, FormatAddrIp(from.sin_addr).c_str(), ntohs(from.sin_port), p.localPort);
                            }
                        }
                        break;
                    }
                    continue;
                }

                // Game packet -> forward to the matching peer's dedicated local socket
                for (int i = 0; i < MaxHostPeers; ++i)
                {
                    SHostPeer& p = peers[i];
                    if (!p.active) continue;
                    if (SameAddr(p.remoteAddr, from))
                    {
                        p.punched = true;
                        p.lastRecvTick = now;
                        send(p.localSock, reinterpret_cast<const char*>(pktBuf), n, 0);
                        break;
                    }
                }
            }
        }

        // 6. Handle packets arriving from local CrysisHeadlessServer -> forward out to remote peer
        for (int i = 0; i < MaxHostPeers; ++i)
        {
            SHostPeer& p = peers[i];
            if (!p.active || p.localSock == INVALID_SOCKET || !FD_ISSET(p.localSock, &rfds))
                continue;
            for (int burst = 0; burst < 64; ++burst)
            {
                const int n = recv(p.localSock, reinterpret_cast<char*>(pktBuf), sizeof(pktBuf), 0);
                if (n <= 0) break;
                sendto(extSock, reinterpret_cast<const char*>(pktBuf), n, 0,
                    reinterpret_cast<const sockaddr*>(&p.remoteAddr), sizeof(p.remoteAddr));
            }
        }
    }

    for (int i = 0; i < MaxHostPeers; ++i)
        closePeer(peers[i]);

    closesocket(extSock);
    s_hostExtSock = INVALID_SOCKET;
    return 0;
}

// ---------------------------------------------------------------------------
// Client NAT Bridge Thread (STUN Hole Punch + Optional TURN Relay Fallback)
// ---------------------------------------------------------------------------

struct SClientBridgeParams
{
    SCoopServerEntry server;
};

void QueueConnectCommand(const string& cmd)
{
    if (s_lockInit) EnterCriticalSection(&s_lock);
    s_pendingConnectCmd = cmd;
    if (s_lockInit) LeaveCriticalSection(&s_lock);
}

void SetClientStatus(const char* status)
{
    if (s_lockInit) EnterCriticalSection(&s_lock);
    s_clientStatus = status ? status : "";
    if (s_lockInit) LeaveCriticalSection(&s_lock);
}

DWORD WINAPI ClientBridgeThreadProc(LPVOID param)
{
    SClientBridgeParams* p = reinterpret_cast<SClientBridgeParams*>(param);
    if (!p) return 0;
    SCoopServerEntry server = p->server;
    delete p;

    auto fallbackDirect = [&]() {
        if (!IsValidConnectEndpoint(server.ip, server.port))
        {
            NatLog("[CrysisCoop] NAT client rejected invalid fallback endpoint");
            return;
        }
        string cmd;
        cmd.Format("connect %s:%d", server.ip.c_str(), server.port);
        NatLog("[CrysisCoop] NAT client falling back to direct %s", cmd.c_str());
        SetClientStatus("direct_fallback");
        QueueConnectCommand(cmd);
    };

    SOCKET extSock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    SOCKET localSock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (extSock == INVALID_SOCKET || localSock == INVALID_SOCKET)
    {
        if (extSock != INVALID_SOCKET) closesocket(extSock);
        if (localSock != INVALID_SOCKET) closesocket(localSock);
        fallbackDirect();
        return 0;
    }

    ConfigureUdpSocket(extSock, false);
    ConfigureUdpSocket(localSock, true);

    sockaddr_in bindExt = {};
    bindExt.sin_family = AF_INET;
    bindExt.sin_addr.s_addr = INADDR_ANY;
    bindExt.sin_port = 0;

    sockaddr_in bindLoc = {};
    bindLoc.sin_family = AF_INET;
    bindLoc.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    bindLoc.sin_port = 0;

    if (bind(extSock, reinterpret_cast<sockaddr*>(&bindExt), sizeof(bindExt)) != 0 ||
        bind(localSock, reinterpret_cast<sockaddr*>(&bindLoc), sizeof(bindLoc)) != 0)
    {
        closesocket(extSock);
        closesocket(localSock);
        fallbackDirect();
        return 0;
    }

    int locLen = sizeof(bindLoc);
    getsockname(localSock, reinterpret_cast<sockaddr*>(&bindLoc), &locLen);
    const uint16_t localBridgePort = ntohs(bindLoc.sin_port);

    s_clientExtSock = extSock;
    s_clientLocalSock = localSock;

    const bool forceTurn = IsForceTurnEnabled();
    const uint32_t token = RandomU32();

    // 1. Discover our own external STUN endpoint + NAT type (unless forcing TURN relay directly)
    string myStunIp, myNatType;
    int myStunPort = 0;
    DWORD directHostWaitMs = HostPollMaxHintMs;
    DWORD relayHostWaitMs = HostPollIntervalMs;
    if (forceTurn)
    {
        // Register authenticated pre-handshake so /api/nat/turn validates this server+token
        string initJson;
        initJson.Format("{\"server_id\":\"%s\",\"client_port\":1,\"client_nat\":\"turn_init\",\"token\":%u}",
            EscapeJson(server.id.c_str()).c_str(), token);
        string initResp;
        MasterHttpRequest(L"POST", "/api/nat/punch", initJson, initResp, 3500);
    }
    else
    {
        SetClientStatus("stun_probe");
        if (!ProbeStunOnSocket(extSock, myStunIp, myStunPort, myNatType))
        {
            NatLog("[CrysisCoop] NAT client STUN probe failed");
            closesocket(extSock);
            closesocket(localSock);
            s_clientExtSock = s_clientLocalSock = INVALID_SOCKET;
            fallbackDirect();
            return 0;
        }

        NatLog("[CrysisCoop] NAT client STUN external=%s:%d nat=%s target=%s (%s:%d) token=%08X localBridge=%u",
            myStunIp.c_str(), myStunPort, myNatType.c_str(), server.id.c_str(),
            server.stunIp.c_str(), server.stunPort, token, localBridgePort);

        // 2. Register punch request on master server so Host starts punching back simultaneously
        SetClientStatus("signaling");
        string punchJson;
        punchJson.Format("{\"server_id\":\"%s\",\"client_ip\":\"%s\",\"client_port\":%d,\"client_nat\":\"%s\",\"token\":%u}",
            EscapeJson(server.id.c_str()).c_str(), EscapeJson(myStunIp.c_str()).c_str(),
            myStunPort, EscapeJson(myNatType.c_str()).c_str(), token);

        string punchResp;
        if (MasterHttpRequest(L"POST", "/api/nat/punch", punchJson, punchResp, 3500))
        {
            const string freshStunIp = ExtractJsonString(punchResp, "stun_ip");
            const int freshStunPort = ExtractJsonInt(punchResp, "stun_port", 0);
            const string freshNat = ExtractJsonString(punchResp, "nat_type");
            if (!freshStunIp.empty() && freshStunPort > 0)
            {
                server.stunIp = freshStunIp;
                server.stunPort = freshStunPort;
            }
            if (!freshNat.empty()) server.natType = freshNat;
            const int reportedWait = ExtractJsonInt(punchResp, "host_poll_ms", -1);
            if (reportedWait >= 0 && reportedWait <= static_cast<int>(HostPollFullIntervalMs))
                directHostWaitMs = static_cast<DWORD>(reportedWait);
        }
    }

    sockaddr_in hostStunAddr = {};
    if (!ResolveIpv4(server.stunIp.c_str(), server.stunPort, hostStunAddr))
    {
        closesocket(extSock);
        closesocket(localSock);
        s_clientExtSock = s_clientLocalSock = INVALID_SOCKET;
        fallbackDirect();
        return 0;
    }

    ConfigureUdpSocket(extSock, true);

    // 3. Direct UDP hole punching phase. When the master pushed our punch over WebSocket, host_poll_ms is 0
    //    and TURN triggers after 3.5s; when the host is on HTTP polling fallback, wait host_poll_ms + 3.5s
    //    so direct P2P finishes before TURN is allocated.
    SetClientStatus(forceTurn ? "turn_init" : "punching");
    bool punched = false;
    bool turnTried = false;
    STurnState turn;
    sockaddr_in remoteAddr = hostStunAddr;
    const bool sprayHost = (server.natType == "symmetric");

    const DWORD startTick = GetTickCount();
    const DWORD turnDelayMs = directHostWaitMs + 3500u;
    DWORD turnStartTick = startTick;
    DWORD lastPunchTick = 0;
    uint8_t pktBuf[2048];

    while (InterlockedCompareExchange(&s_clientStop, 0, 0) == 0 && !punched)
    {
        const DWORD now = GetTickCount();
        const DWORD elapsed = now - startTick;

        // Fall back to TURN relay only after host_poll_ms + 3.5s without direct punch (or immediately if -coop_turn_force)
        if (!turnTried && (forceTurn || elapsed >= turnDelayMs))
        {
            turnTried = true;
            STurnCreds creds;
            if (RequestTurnCredentials(server.id, token, creds))
            {
                const string permIp = !server.stunIp.empty() ? server.stunIp : server.ip;
                if (TurnAllocate(extSock, creds, turn) && TurnCreatePermission(extSock, turn, permIp.c_str()))
                {
                    if (!server.ip.empty() && server.ip != permIp)
                        TurnCreatePermission(extSock, turn, server.ip.c_str());
                    SetClientStatus("turn_relay");
                    turnStartTick = GetTickCount();
                    string relayPunchJson;
                    relayPunchJson.Format("{\"server_id\":\"%s\",\"client_ip\":\"%s\",\"client_port\":%d,\"client_nat\":\"relay\",\"token\":%u}",
                        EscapeJson(server.id.c_str()).c_str(), EscapeJson(turn.relayIp.c_str()).c_str(), turn.relayPort, token);
                    string relayResp;
                    if (MasterHttpRequest(L"POST", "/api/nat/punch", relayPunchJson, relayResp, 3000))
                    {
                        const int reportedRelayWait = ExtractJsonInt(relayResp, "host_poll_ms", -1);
                        if (reportedRelayWait >= 0 && reportedRelayWait <= static_cast<int>(HostPollFullIntervalMs))
                            relayHostWaitMs = static_cast<DWORD>(reportedRelayWait);
                        else if (forceTurn)
                            relayHostWaitMs = HostPollMaxHintMs;
                    }
                    else if (forceTurn)
                    {
                        relayHostWaitMs = HostPollMaxHintMs;
                    }
                }
            }
        }

        const DWORD timeoutMs = turn.active
            ? ((turnStartTick - startTick) + relayHostWaitMs + 6000u)
            : (directHostWaitMs + 6000u);
        if (elapsed >= timeoutMs) break;

        if (!turn.active && !forceTurn && (now - lastPunchTick >= 100))
        {
            lastPunchTick = now;
            SendPunchBurst(extSock, hostStunAddr, token, sprayHost);
        }

        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(extSock, &rfds);
        timeval tv = { 0, 50000 };
        if (select(0, &rfds, nullptr, nullptr, &tv) <= 0) continue;

        sockaddr_in from = {};
        int fromLen = sizeof(from);
        const int n = recvfrom(extSock, reinterpret_cast<char*>(pktBuf), sizeof(pktBuf), 0,
            reinterpret_cast<sockaddr*>(&from), &fromLen);
        if (n <= 0) continue;

        // Direct punch reply?
        uint32_t tok = 0;
        uint8_t kind = 0;
        if (!forceTurn && IsCtrlPacket(pktBuf, n, &tok, &kind) && tok == token)
        {
            remoteAddr = from;
            punched = true;
            turn.active = false;
            SendCtrlPacket(extSock, remoteAddr, token, CtrlAck);
            SendCtrlPacket(extSock, remoteAddr, token, CtrlAck);
            NatLog("[CrysisCoop] NAT client punched direct remote=%s:%u in %lums",
                FormatAddrIp(remoteAddr.sin_addr).c_str(), ntohs(remoteAddr.sin_port), GetTickCount() - startTick);
            break;
        }

        // TURN Data Indication carrying Host's punch packet?
        if (turn.active && IsStunPacket(pktBuf, n))
        {
            const uint16_t msgType = static_cast<uint16_t>((pktBuf[0] << 8) | pktBuf[1]);
            if (msgType == 0x0017) // Data Indication
            {
                sockaddr_in peerAddr = {};
                const uint8_t* inner = nullptr;
                int innerLen = 0;
                ExtractTurnAttrs(pktBuf, n, nullptr, nullptr, nullptr, nullptr, &peerAddr, &inner, &innerLen);
                if (inner && IsCtrlPacket(inner, innerLen, &tok, &kind) && tok == token)
                {
                    turn.peerAddr = peerAddr;
                    turn.bound = TurnChannelBindWait(extSock, turn, peerAddr);
                    punched = true;
                    SNatCtrlPacket ack = {};
                    memcpy(ack.magic, "COOPNAT\0", 8);
                    ack.token = htonl(token);
                    ack.kind = CtrlAck;
                    if (turn.bound)
                        TurnSendChannelData(extSock, turn, reinterpret_cast<const uint8_t*>(&ack), sizeof(ack));
                    else
                        TurnSendIndication(extSock, turn, peerAddr, reinterpret_cast<const uint8_t*>(&ack), sizeof(ack));
                    NatLog("[CrysisCoop] NAT client connected via TURN relay=%s:%d peer=%s:%u bound=%d in %lums",
                        turn.relayIp.c_str(), turn.relayPort,
                        FormatAddrIp(peerAddr.sin_addr).c_str(), ntohs(peerAddr.sin_port),
                        turn.bound ? 1 : 0, GetTickCount() - startTick);
                    break;
                }
            }
        }
    }

    if (!punched)
    {
        if (turn.active) TurnSendRefresh(extSock, turn, 0);
        closesocket(extSock);
        closesocket(localSock);
        s_clientExtSock = s_clientLocalSock = INVALID_SOCKET;
        if (InterlockedCompareExchange(&s_clientStop, 0, 0) == 0)
        {
            NatLog("[CrysisCoop] NAT client punch timed out for %s", server.id.c_str());
            fallbackDirect();
        }
        return 0;
    }

    // 4. Tell Crysis client to connect to our local UDP bridge!
    SetClientStatus(turn.active ? "connected_turn" : "connected_p2p");
    string connectCmd;
    connectCmd.Format("connect 127.0.0.1:%u", localBridgePort);
    QueueConnectCommand(connectCmd);

    // 5. Packet forwarding loop between local Crysis client and remote Host.
    //    A CGNAT may remap either side mid-game. Once game traffic from the host stops, re-punch: refresh our STUN
    //    endpoint, re-post the punch so the host punches us again and we learn its current endpoint, and move to
    //    whichever endpoint answers with our token.
    sockaddr_in crysisAddr = {};
    bool hasCrysisAddr = false;
    DWORD lastKeepTick = GetTickCount();
    DWORD lastHostRecvTick = lastKeepTick;
    DWORD silenceStartTick = 0; // non-zero while re-punching
    DWORD nextRepostTick = 0;
    DWORD repostBackoffMs = 0;
    DWORD lastRepunchTick = 0;
    bool stunPending = false;
    bool stunAnswered = false;
    DWORD stunSentTick = 0;
    uint8_t stunTxId[12] = {};
    sockaddr_in stunDst = {};
    bool hasStunDst = false;
    sockaddr_in altHostAddr = {};
    bool hasAltHost = false;
    bool altSpray = sprayHost;
    string permittedHostIp = !server.stunIp.empty() ? server.stunIp : server.ip;

    auto sendToHost = [&](const uint8_t* data, int len) {
        if (!turn.active)
            sendto(extSock, reinterpret_cast<const char*>(data), len, 0,
                reinterpret_cast<const sockaddr*>(&remoteAddr), sizeof(remoteAddr));
        else if (turn.bound)
            TurnSendChannelData(extSock, turn, data, len);
        else
            TurnSendIndication(extSock, turn, turn.peerAddr, data, len);
    };

    auto repostPunch = [&]() {
        string json;
        if (turn.active)
            json.Format("{\"server_id\":\"%s\",\"client_ip\":\"%s\",\"client_port\":%d,\"client_nat\":\"relay\",\"token\":%u}",
                EscapeJson(server.id.c_str()).c_str(), EscapeJson(turn.relayIp.c_str()).c_str(), turn.relayPort, token);
        else
            json.Format("{\"server_id\":\"%s\",\"client_ip\":\"%s\",\"client_port\":%d,\"client_nat\":\"%s\",\"token\":%u}",
                EscapeJson(server.id.c_str()).c_str(), EscapeJson(myStunIp.c_str()).c_str(),
                myStunPort, EscapeJson(myNatType.c_str()).c_str(), token);
        string resp;
        if (!MasterHttpRequest(L"POST", "/api/nat/punch", json, resp, 2500)) return;
        const string hostIp = ExtractJsonString(resp, "stun_ip");
        const int hostPort = ExtractJsonInt(resp, "stun_port", 0);
        if (hostIp.empty() || hostPort <= 0) return;
        if (turn.active)
        {
            // The relay drops the host's punches from a new IP until that IP is permitted.
            if (hostIp != permittedHostIp && TurnCreatePermission(extSock, turn, hostIp.c_str()))
            {
                permittedHostIp = hostIp;
                NatLog("[CrysisCoop] NAT client permitted moved host %s on TURN relay", hostIp.c_str());
            }
            return;
        }
        sockaddr_in fresh = {};
        if (ResolveIpv4(hostIp.c_str(), hostPort, fresh) && !SameAddr(fresh, remoteAddr))
        {
            altHostAddr = fresh;
            hasAltHost = true;
            altSpray = (ExtractJsonString(resp, "nat_type") == "symmetric");
            NatLog("[CrysisCoop] NAT client host endpoint now %s:%d", hostIp.c_str(), hostPort);
        }
    };

    while (InterlockedCompareExchange(&s_clientStop, 0, 0) == 0)
    {
        const DWORD now = GetTickCount();

        if (now - lastKeepTick >= PeerKeepaliveIntervalMs)
        {
            lastKeepTick = now;
            if (turn.active)
            {
                SNatCtrlPacket keep = {};
                memcpy(keep.magic, "COOPNAT\0", 8);
                keep.token = htonl(token);
                keep.kind = CtrlKeep;
                sendToHost(reinterpret_cast<const uint8_t*>(&keep), sizeof(keep));
                if (now - turn.lastRefreshTick >= 240000)
                {
                    turn.lastRefreshTick = now;
                    TurnSendRefresh(extSock, turn, 600);
                    TurnSendChannelBind(extSock, turn, turn.peerAddr);
                }
            }
            else
            {
                SendCtrlPacket(extSock, remoteAddr, token, CtrlKeep);
            }
        }

        // Re-punch while the host is silent (only once the game is talking through the bridge).
        if (hasCrysisAddr && now - lastHostRecvTick >= RepunchSilenceMs)
        {
            if (silenceStartTick == 0)
            {
                silenceStartTick = now;
                nextRepostTick = now;
                repostBackoffMs = 3000;
                NatLog("[CrysisCoop] NAT client host silent %lums, re-punching (%s)",
                    now - lastHostRecvTick, turn.active ? "turn" : "direct");
            }
            if (now - silenceStartTick <= RepunchGiveUpMs)
            {
                if (!turn.active && now - lastRepunchTick >= 250)
                {
                    lastRepunchTick = now;
                    SendPunchBurst(extSock, remoteAddr, token, false);
                    if (hasAltHost) SendPunchBurst(extSock, altHostAddr, token, altSpray);
                }

                if (!stunPending && static_cast<LONG>(now - nextRepostTick) >= 0)
                {
                    if (turn.active)
                    {
                        repostPunch();
                        nextRepostTick = GetTickCount() + repostBackoffMs;
                        repostBackoffMs = min<DWORD>(repostBackoffMs * 2, 15000);
                    }
                    else
                    {
                        // Our own CGNAT may have moved us too: ask STUN first, then post the current endpoint.
                        if (!hasStunDst) hasStunDst = ResolveIpv4("stun.cloudflare.com", 3478, stunDst);
                        if (hasStunDst)
                        {
                            uint8_t req[20];
                            BuildStunBindingRequest(req, stunTxId);
                            sendto(extSock, reinterpret_cast<const char*>(req), 20, 0,
                                reinterpret_cast<const sockaddr*>(&stunDst), sizeof(stunDst));
                        }
                        stunPending = true;
                        stunAnswered = false;
                        stunSentTick = now;
                    }
                }
                if (stunPending && (stunAnswered || now - stunSentTick >= 800))
                {
                    stunPending = false;
                    repostPunch();
                    nextRepostTick = GetTickCount() + repostBackoffMs;
                    repostBackoffMs = min<DWORD>(repostBackoffMs * 2, 15000);
                }
            }
        }
        else if (silenceStartTick != 0 && now - lastHostRecvTick < RepunchSilenceMs)
        {
            NatLog("[CrysisCoop] NAT client host reachable again after %lums", now - silenceStartTick);
            silenceStartTick = 0;
            stunPending = false;
            hasAltHost = false;
        }

        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(localSock, &rfds);
        FD_SET(extSock, &rfds);
        timeval tv = { 0, 20000 };
        const int ready = select(0, &rfds, nullptr, nullptr, &tv);
        if (ready <= 0) continue;

        // Packets from local Crysis.exe -> remote Host
        if (FD_ISSET(localSock, &rfds))
        {
            for (int burst = 0; burst < 64; ++burst)
            {
                sockaddr_in from = {};
                int fromLen = sizeof(from);
                const int n = recvfrom(localSock, reinterpret_cast<char*>(pktBuf), sizeof(pktBuf), 0,
                    reinterpret_cast<sockaddr*>(&from), &fromLen);
                if (n <= 0) break;
                if (!hasCrysisAddr) lastHostRecvTick = GetTickCount(); // silence counts from the game's first packet
                crysisAddr = from;
                hasCrysisAddr = true;
                sendToHost(pktBuf, n);
            }
        }

        // Packets from remote Host -> local Crysis.exe
        if (FD_ISSET(extSock, &rfds))
        {
            for (int burst = 0; burst < 64; ++burst)
            {
                sockaddr_in from = {};
                int fromLen = sizeof(from);
                const int n = recvfrom(extSock, reinterpret_cast<char*>(pktBuf), sizeof(pktBuf), 0,
                    reinterpret_cast<sockaddr*>(&from), &fromLen);
                if (n <= 0) break;

                const uint8_t* payload = pktBuf;
                int payloadLen = n;
                uint32_t tok = 0;
                uint8_t kind = 0;

                if (turn.active)
                {
                    if (!SameAddr(from, turn.serverAddr)) continue;
                    // ChannelData frame? (top 2 bits == 01, i.e. 0x4000..0x7FFF)
                    if (n >= 4 && ((pktBuf[0] & 0xC0) == 0x40))
                    {
                        const uint16_t ch = static_cast<uint16_t>((pktBuf[0] << 8) | pktBuf[1]);
                        const uint16_t clen = static_cast<uint16_t>((pktBuf[2] << 8) | pktBuf[3]);
                        if (ch != turn.channel || 4 + clen > n) continue;
                        payload = pktBuf + 4;
                        payloadLen = clen;
                    }
                    else if (IsStunPacket(pktBuf, n))
                    {
                        const uint16_t mtype = static_cast<uint16_t>((pktBuf[0] << 8) | pktBuf[1]);
                        if (mtype != 0x0017) continue; // Ignore refresh/bind responses
                        sockaddr_in peerAddr = {};
                        const uint8_t* inner = nullptr;
                        int innerLen = 0;
                        ExtractTurnAttrs(pktBuf, n, nullptr, nullptr, nullptr, nullptr, &peerAddr, &inner, &innerLen);
                        if (!inner || innerLen <= 0) continue;
                        if (!SameAddr(peerAddr, turn.peerAddr))
                        {
                            // Only the host's punch with our token, while it is silent, may move the relay peer.
                            if (silenceStartTick == 0 || !IsCtrlPacket(inner, innerLen, &tok, &kind) || tok != token)
                                continue;
                            turn.channel = (turn.channel >= 0x7FFE) ? TurnChannelNumber : static_cast<uint16_t>(turn.channel + 1);
                            turn.peerAddr = peerAddr;
                            turn.bound = TurnChannelBindWait(extSock, turn, peerAddr);
                            SNatCtrlPacket ack = {};
                            memcpy(ack.magic, "COOPNAT\0", 8);
                            ack.token = htonl(token);
                            ack.kind = CtrlAck;
                            sendToHost(reinterpret_cast<const uint8_t*>(&ack), sizeof(ack));
                            NatLog("[CrysisCoop] NAT client host moved on TURN relay peer=%s:%u bound=%d",
                                FormatAddrIp(peerAddr.sin_addr).c_str(), ntohs(peerAddr.sin_port), turn.bound ? 1 : 0);
                            lastHostRecvTick = GetTickCount();
                            continue;
                        }
                        payload = inner;
                        payloadLen = innerLen;
                    }
                    else
                    {
                        continue;
                    }
                }
                else
                {
                    if (IsStunPacket(pktBuf, n))
                    {
                        string ip;
                        int port = 0;
                        if (stunPending && ParseStunMappedAddress(pktBuf, n, stunTxId, ip, port))
                        {
                            if (ip != myStunIp || port != myStunPort)
                                NatLog("[CrysisCoop] NAT client own endpoint moved %s:%d -> %s:%d",
                                    myStunIp.c_str(), myStunPort, ip.c_str(), port);
                            myStunIp = ip;
                            myStunPort = port;
                            stunAnswered = true;
                        }
                        continue;
                    }
                    if (!SameAddr(from, remoteAddr))
                    {
                        // Only the host's punch with our token, while it is silent, may move us to a new endpoint.
                        if (silenceStartTick == 0 || !IsCtrlPacket(pktBuf, n, &tok, &kind) || tok != token)
                            continue;
                        remoteAddr = from;
                        hasAltHost = false;
                        SendCtrlPacket(extSock, remoteAddr, token, CtrlAck);
                        NatLog("[CrysisCoop] NAT client host moved remote=%s:%u",
                            FormatAddrIp(from.sin_addr).c_str(), ntohs(from.sin_port));
                        lastHostRecvTick = GetTickCount();
                        continue;
                    }
                }

                lastHostRecvTick = GetTickCount();

                if (IsCtrlPacket(payload, payloadLen, &tok, &kind))
                {
                    if (tok == token && kind == CtrlReq && !turn.active)
                        SendCtrlPacket(extSock, from, token, CtrlAck);
                    continue;
                }

                if (hasCrysisAddr)
                    sendto(localSock, reinterpret_cast<const char*>(payload), payloadLen, 0,
                        reinterpret_cast<const sockaddr*>(&crysisAddr), sizeof(crysisAddr));
            }
        }
    }

    if (turn.active) TurnSendRefresh(extSock, turn, 0);
    closesocket(extSock);
    closesocket(localSock);
    s_clientExtSock = s_clientLocalSock = INVALID_SOCKET;
    SetClientStatus("idle");
    return 0;
}

DWORD WINAPI UpnpRemoveAsyncProc(LPVOID param)
{
    const int port = static_cast<int>(reinterpret_cast<intptr_t>(param));
    SUpnpGateway gw;
    UpnpDeleteMapping(gw, port);
    return 0;
}

// ---------------------------------------------------------------------------
// Console commands
// ---------------------------------------------------------------------------

void CmdNatStatus(IConsoleCmdArgs*)
{
    const SCoopNatInfo info = CCoopNat::GetHostInfo();
    string cliStatus, sigMode;
    if (s_lockInit) EnterCriticalSection(&s_lock);
    cliStatus = s_clientStatus;
    sigMode = s_hostSignalMode;
    if (s_lockInit) LeaveCriticalSection(&s_lock);

    NatLog("[CrysisCoop] NAT status host=%d signal=%s upnp=%d direct=%d cgnat=%d gateway=%s wan=%s stun=%s:%d nat=%s local=%s id=%s client=%s",
        s_hostRunning ? 1 : 0, sigMode.c_str(), info.upnpMapped ? 1 : 0, info.upnpDirectOk ? 1 : 0, info.cgnatDetected ? 1 : 0,
        info.upnpGateway.empty() ? "-" : info.upnpGateway.c_str(),
        info.upnpWanIp.empty() ? "-" : info.upnpWanIp.c_str(),
        info.stunIp.empty() ? "-" : info.stunIp.c_str(), info.stunPort,
        info.natType.empty() ? "-" : info.natType.c_str(),
        info.localIp.empty() ? "-" : info.localIp.c_str(),
        info.serverId.empty() ? "-" : info.serverId.c_str(),
        cliStatus.c_str());
}

void CmdNatJoin(IConsoleCmdArgs* args)
{
    const auto servers = CCoopMaster::GetServers();
    if (servers.empty())
    {
        NatLog("[CrysisCoop] NAT join: no cached master servers; run coop_master_refresh first");
        return;
    }

    int idx = 1;
    if (args && args->GetArgCount() >= 2)
    {
        const char* arg = args->GetArg(1);
        for (size_t i = 0; i < servers.size(); ++i)
        {
            if (servers[i].id == arg)
            {
                CCoopNat::ConnectToServerEntry(servers[i]);
                return;
            }
        }
        idx = atoi(arg);
    }

    if (idx < 1 || idx > static_cast<int>(servers.size()))
    {
        NatLog("[CrysisCoop] NAT join: invalid server index %d (count=%u)", idx, static_cast<unsigned>(servers.size()));
        return;
    }

    CCoopNat::ConnectToServerEntry(servers[static_cast<size_t>(idx - 1)]);
}

void CmdNatConnect(IConsoleCmdArgs* args)
{
    if (!args || args->GetArgCount() < 2)
    {
        NatLog("[CrysisCoop] coop_nat_connect <ip[:port]>");
        return;
    }
    CCoopNat::ConnectToAddress(args->GetArg(1));
}

// Same house / router LAN shortcut (avoids NAT hairpinning failures on routers that don't support it)
bool TryLanConnect(const SCoopServerEntry& server)
{
    const string myPublicIp = CCoopMaster::GetPublicIp();
    if (CCoopNat::IsForceNatEnabled() || myPublicIp.empty() || myPublicIp != server.ip || server.localIp.empty())
        return false;
    if (!IsValidConnectEndpoint(server.localIp, server.port) || !IsLanPrivateIpStr(server.localIp.c_str()))
        return false;
    string cmd;
    cmd.Format("connect %s:%d", server.localIp.c_str(), server.port);
    NatLog("[CrysisCoop] NAT client same public IP (%s) -> LAN connect %s", myPublicIp.c_str(), cmd.c_str());
    SetClientStatus("lan_direct");
    QueueConnectCommand(cmd);
    return true;
}

bool CanNatTraverse(const SCoopServerEntry& server)
{
    return CCoopNat::IsNatEnabled() && !MasterHostString().empty() &&
        IsValidServerId(server.id) && IsValidConnectEndpoint(server.stunIp, server.stunPort);
}

// A typed address may be the host's IP as the master saw it or its STUN endpoint (they differ behind some
// CGNATs), and the player may leave out the port.
const SCoopServerEntry* MatchTypedAddress(const std::vector<SCoopServerEntry>& servers, const string& host, int port, bool hasPort)
{
    const SCoopServerEntry* best = nullptr;
    for (const auto& e : servers)
    {
        if (e.ip != host && e.stunIp != host) continue;
        if (hasPort)
        {
            if (e.port == port || (e.stunIp == host && e.stunPort == port)) return &e;
        }
        else
        {
            if (e.port == 64087) return &e;
            if (!best) best = &e;
        }
    }
    return best;
}

struct SConnectAddressParams
{
    string addr;
    string host;
    int port = 64087;
    bool hasPort = false;
    LONG gen = 0;
};

// CONNECT by IP to a public address: look the host up in a fresh master list (a CGNAT host's IP changes between
// sessions, so the cached list is often stale) and join it like a list entry; otherwise connect directly.
DWORD WINAPI ConnectAddressThreadProc(LPVOID param)
{
    SConnectAddressParams* p = reinterpret_cast<SConnectAddressParams*>(param);
    if (!p) return 0;
    const SConnectAddressParams req = *p;
    delete p;

    SetClientStatus("lookup");
    std::vector<SCoopServerEntry> servers;
    if (!CCoopMaster::FetchServersNow(servers, 4000))
        servers = CCoopMaster::GetServers();
    if (InterlockedCompareExchange(&s_clientStop, 0, 0) != 0 || InterlockedCompareExchange(&s_clientGen, 0, 0) != req.gen)
        return 0;

    if (const SCoopServerEntry* match = MatchTypedAddress(servers, req.host, req.port, req.hasPort))
    {
        const SCoopServerEntry server = *match;
        if (TryLanConnect(server)) return 0;
        if (CanNatTraverse(server) && (!server.upnpOk || CCoopNat::IsForceNatEnabled()))
        {
            NatLog("[CrysisCoop] NAT JoinIP %s matched master server %s -> using NAT traversal",
                req.addr.c_str(), server.id.c_str());
            SClientBridgeParams* bp = new SClientBridgeParams();
            bp->server = server;
            return ClientBridgeThreadProc(bp);
        }
        if (!IsValidConnectEndpoint(server.ip, server.port))
        {
            NatLog("[CrysisCoop] NAT JoinIP rejected invalid server endpoint");
            return 0;
        }
        string cmd;
        cmd.Format("connect %s:%d", server.ip.c_str(), server.port);
        NatLog("[CrysisCoop] NAT JoinIP %s matched open server %s -> %s", req.addr.c_str(), server.id.c_str(), cmd.c_str());
        SetClientStatus("direct");
        QueueConnectCommand(cmd);
        return 0;
    }

    if (!IsValidConnectAddress(req.addr))
    {
        NatLog("[CrysisCoop] NAT JoinIP rejected invalid address");
        return 0;
    }
    string cmd;
    cmd.Format("connect %s", req.addr.c_str());
    NatLog("[CrysisCoop] NAT JoinIP %s not in master list -> direct connect", req.addr.c_str());
    SetClientStatus("direct");
    QueueConnectCommand(cmd);
    return 0;
}

} // namespace

// ---------------------------------------------------------------------------
// Public CCoopNat API
// ---------------------------------------------------------------------------

string CCoopNat::GenerateSessionKey()
{
    uint8_t raw[16];
    RandomBytes(raw, sizeof(raw));
    char hex[33];
    for (int i = 0; i < 16; ++i)
        sprintf_s(hex + i * 2, 3, "%02x", raw[i]);
    hex[32] = '\0';
    return string(hex);
}

string CCoopNat::GetOrCreateSessionKey()
{
    if (s_lockInit) EnterCriticalSection(&s_lock);
    if (s_hostInfo.sessionKey.empty())
    {
        if (gEnv && gEnv->pSystem && gEnv->pSystem->GetICmdLine())
        {
            if (const ICmdLineArg* arg = gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_session"))
                s_hostInfo.sessionKey = arg->GetValue();
        }
        if (s_hostInfo.sessionKey.empty())
            s_hostInfo.sessionKey = GenerateSessionKey();
    }
    string res = s_hostInfo.sessionKey;
    if (s_lockInit) LeaveCriticalSection(&s_lock);
    return res;
}

bool CCoopNat::IsUpnpEnabled()
{
    if (IsAutomatedProbe()) return false;
    return !s_cvarUpnp || s_cvarUpnp->GetIVal() != 0;
}

bool CCoopNat::IsNatEnabled()
{
    if (IsAutomatedProbe()) return false;
    return !s_cvarNat || s_cvarNat->GetIVal() != 0;
}

bool CCoopNat::IsForceNatEnabled()
{
    if (s_cvarNatForce && s_cvarNatForce->GetIVal() != 0) return true;
    if (gEnv && gEnv->pSystem && gEnv->pSystem->GetICmdLine())
        return gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_nat_force") != nullptr ||
            gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_turn_force") != nullptr;
    return false;
}

void CCoopNat::Init()
{
    s_mainThreadId = GetCurrentThreadId();
    if (!s_lockInit)
    {
        InitializeCriticalSection(&s_lock);
        s_lockInit = true;
    }

    if (gEnv && gEnv->pConsole)
    {
        s_cvarUpnp = gEnv->pConsole->RegisterInt("coop_upnp", 1, 0,
            "1 = automatically open UDP sv_port via UPnP IGD when hosting, 0 = disable.");
        s_cvarNat = gEnv->pConsole->RegisterInt("coop_nat", 1, 0,
            "1 = enable STUN UDP hole punching / NAT traversal, 0 = disable.");
        s_cvarNatForce = gEnv->pConsole->RegisterInt("coop_nat_force", 0, 0,
            "1 = force external STUN hole punching even on same LAN/public IP (testing).");
        gEnv->pConsole->AddCommand("coop_nat_status", &CmdNatStatus, VF_RESTRICTEDMODE, "Print UPnP and NAT traversal status.");
        gEnv->pConsole->AddCommand("coop_nat_join", &CmdNatJoin, VF_RESTRICTEDMODE, "Join a master server by index or id via NAT traversal.");
        gEnv->pConsole->AddCommand("coop_nat_connect", &CmdNatConnect, VF_RESTRICTEDMODE, "Join an address as the menu's CONNECT does (NAT traversal for listed hosts).");
    }

    if (s_lockInit) EnterCriticalSection(&s_lock);
    s_hostInfo.localIp = GetBestLocalLanIp();
    if (s_lockInit) LeaveCriticalSection(&s_lock);
    GetOrCreateSessionKey();

    NatLog("[CrysisCoop] NAT initialized upnp=%d nat=%d force=%d localIp=%s",
        IsUpnpEnabled() ? 1 : 0, IsNatEnabled() ? 1 : 0, IsForceNatEnabled() ? 1 : 0, s_hostInfo.localIp.c_str());
}

void CCoopNat::EnsureHostStarted(int svPort)
{
    if (s_hostRunning || svPort <= 0) return;
    const bool hasMaster = !MasterHostString().empty();
    if (!IsUpnpEnabled() && !(IsNatEnabled() && hasMaster)) return;

    GetOrCreateSessionKey();
    s_hostSvPort = svPort;
    s_hostRunning = true;
    InterlockedExchange(&s_hostStop, 0);

    if (IsNatEnabled() && hasMaster)
        s_hostUdpThread = CreateThread(nullptr, 0, HostUdpThreadProc, nullptr, 0, nullptr);
    s_hostCtrlThread = CreateThread(nullptr, 0, HostControlThreadProc, nullptr, 0, nullptr);

    NatLog("[CrysisCoop] NAT host started svPort=%d session=<redacted>", svPort);
}

bool CCoopNat::IsHostRunning()
{
    return s_hostRunning;
}

void CCoopNat::SetAnnouncedServerId(const string& serverId)
{
    if (serverId.empty()) return;
    bool changed = false;
    if (s_lockInit) EnterCriticalSection(&s_lock);
    changed = (s_hostInfo.serverId != serverId);
    s_hostInfo.serverId = serverId;
    if (s_lockInit) LeaveCriticalSection(&s_lock);
    if (changed || InterlockedCompareExchange(&s_hostInBackoff, 0, 0) != 0)
        InterlockedExchange(&s_hostPollWake, 1);
}

void CCoopNat::SetHostFull(bool isFull)
{
    const LONG prev = InterlockedExchange(&s_hostFull, isFull ? 1 : 0);
    if (prev != 0 && !isFull)
        InterlockedExchange(&s_hostPollWake, 1);
}

SCoopNatInfo CCoopNat::GetHostInfo()
{
    SCoopNatInfo copy;
    if (s_lockInit) EnterCriticalSection(&s_lock);
    copy = s_hostInfo;
    if (s_lockInit) LeaveCriticalSection(&s_lock);
    return copy;
}

void CCoopNat::StopHost()
{
    if (!s_hostRunning) return;
    s_hostRunning = false;
    InterlockedExchange(&s_hostStop, 1);
    InterlockedExchange(&s_hostFull, 0);
    InterlockedExchange(&s_hostPollWake, 0);
    InterlockedExchange(&s_hostInBackoff, 0);

    if (s_hostUdpThread)
    {
        WaitForSingleObject(s_hostUdpThread, 1500);
        CloseHandle(s_hostUdpThread);
        s_hostUdpThread = nullptr;
    }
    if (s_hostCtrlThread)
    {
        WaitForSingleObject(s_hostCtrlThread, 2500);
        CloseHandle(s_hostCtrlThread);
        s_hostCtrlThread = nullptr;
    }

    if (s_lockInit) EnterCriticalSection(&s_lock);
    s_hostInfo.serverId.clear();
    s_pendingPunches.clear();
    if (s_lockInit) LeaveCriticalSection(&s_lock);

    if (s_hostInfo.upnpMapped && s_hostSvPort > 0)
    {
        UpnpDeleteMapping(s_upnpGateway, s_hostSvPort);
        s_hostInfo.upnpMapped = false;
        s_hostInfo.upnpDirectOk = false;
    }
}

void CCoopNat::UpnpRemovePortAsync(int port)
{
    if (port <= 0 || !IsUpnpEnabled()) return;
    HANDLE h = CreateThread(nullptr, 0, UpnpRemoveAsyncProc, reinterpret_cast<LPVOID>(static_cast<intptr_t>(port)), 0, nullptr);
    if (h) CloseHandle(h);
}

void CCoopNat::StopClientBridge()
{
    InterlockedExchange(&s_clientStop, 1);
    InterlockedIncrement(&s_clientGen);
    if (s_clientThread)
    {
        WaitForSingleObject(s_clientThread, 1500);
        CloseHandle(s_clientThread);
        s_clientThread = nullptr;
    }
    if (s_lockInit) EnterCriticalSection(&s_lock);
    s_pendingConnectCmd.clear();
    s_clientStatus = "idle";
    if (s_lockInit) LeaveCriticalSection(&s_lock);
}

void CCoopNat::ConnectToServerEntry(const SCoopServerEntry& server)
{
    StopClientBridge();

    if (TryLanConnect(server))
        return;

    // Use STUN hole punching (+ optional TURN fallback) whenever host advertised a STUN endpoint
    if (CanNatTraverse(server))
    {
        InterlockedExchange(&s_clientStop, 0);
        SClientBridgeParams* p = new SClientBridgeParams();
        p->server = server;
        s_clientThread = CreateThread(nullptr, 0, ClientBridgeThreadProc, p, 0, nullptr);
        if (s_clientThread) return;
        delete p;
    }

    // Legacy / direct fallback
    if (!IsValidConnectEndpoint(server.ip, server.port))
    {
        NatLog("[CrysisCoop] NAT client rejected invalid server endpoint");
        return;
    }
    string cmd;
    cmd.Format("connect %s:%d", server.ip.c_str(), server.port);
    NatLog("[CrysisCoop] NAT client direct connect %s", cmd.c_str());
    SetClientStatus("direct");
    QueueConnectCommand(cmd);
}

void CCoopNat::ConnectToMasterServer(int oneBasedIndex, unsigned int fallbackIpNetOrder, int fallbackPort)
{
    const auto servers = CCoopMaster::GetServers();
    if (oneBasedIndex >= 1 && oneBasedIndex <= static_cast<int>(servers.size()))
    {
        const SCoopServerEntry& entry = servers[static_cast<size_t>(oneBasedIndex - 1)];
        const unsigned int entryIp = inet_addr(entry.ip.c_str());
        if (entryIp == fallbackIpNetOrder && entry.port == fallbackPort)
        {
            ConnectToServerEntry(entry);
            return;
        }
    }

    // Fallback search by IP + port in cached master list
    char ipBuf[32];
    sprintf_s(ipBuf, "%u.%u.%u.%u",
        fallbackIpNetOrder & 0xFF, (fallbackIpNetOrder >> 8) & 0xFF,
        (fallbackIpNetOrder >> 16) & 0xFF, (fallbackIpNetOrder >> 24) & 0xFF);
    for (const auto& entry : servers)
    {
        if (entry.ip == ipBuf && entry.port == fallbackPort)
        {
            ConnectToServerEntry(entry);
            return;
        }
    }

    StopClientBridge();
    string cmd;
    cmd.Format("connect %s:%d", ipBuf, fallbackPort);
    QueueConnectCommand(cmd);
}

void CCoopNat::ConnectToAddress(const char* addressText)
{
    if (!addressText || !*addressText) return;
    string addr(addressText);
    addr.Trim();
    if (!addr.empty() && addr[addr.size() - 1] == ':')
        addr = addr.substr(0, addr.size() - 1);
    if (!IsValidConnectAddress(addr))
    {
        NatLog("[CrysisCoop] NAT rejected invalid connect address");
        return;
    }

    // Split optional :port
    string host = addr;
    int port = 64087;
    bool hasPort = false;
    size_t colon = addr.find(':');
    if (colon != string::npos)
    {
        host = addr.substr(0, colon);
        int parsed = atoi(addr.c_str() + colon + 1);
        if (parsed > 0 && parsed <= 65535)
        {
            port = parsed;
            hasPort = true;
        }
    }

    StopClientBridge();

    // Public address: find the host in the master directory (fresh list, on a worker thread) and use NAT traversal
    if (IsNatEnabled() && !MasterHostString().empty() && !IsPrivateOrCgnatIp(host.c_str()))
    {
        InterlockedExchange(&s_clientStop, 0);
        SConnectAddressParams* p = new SConnectAddressParams();
        p->addr = addr;
        p->host = host;
        p->port = port;
        p->hasPort = hasPort;
        p->gen = InterlockedCompareExchange(&s_clientGen, 0, 0);
        s_clientThread = CreateThread(nullptr, 0, ConnectAddressThreadProc, p, 0, nullptr);
        if (s_clientThread) return;
        delete p;
    }

    string cmd;
    cmd.Format("connect %s", addr.c_str());
    QueueConnectCommand(cmd);
}

void CCoopNat::Update(float)
{
    // Main-thread dispatch of pending connect command once punch completes
    string cmd;
    bool notifyMaster = false;
    if (s_lockInit) EnterCriticalSection(&s_lock);
    if (!s_pendingConnectCmd.empty())
    {
        cmd = s_pendingConnectCmd;
        s_pendingConnectCmd.clear();
    }
    if (s_natNotifyPending)
    {
        notifyMaster = true;
        s_natNotifyPending = false;
    }
    std::vector<string> lines;
    lines.swap(s_logQueue);
    if (s_lockInit) LeaveCriticalSection(&s_lock);
    for (const string& line : lines)
        CryLogAlways("%s", line.c_str());

    if (notifyMaster && gEnv && gEnv->bServer)
        CCoopMaster::TriggerImmediateHeartbeat();

    if (!cmd.empty() && g_pGame && g_pGame->GetIGameFramework())
    {
        NatLog("[CrysisCoop] NAT executing %s", cmd.c_str());
        g_pGame->GetIGameFramework()->ExecuteCommandNextFrame(cmd.c_str());
    }
}

void CCoopNat::OnDisconnected(int cause)
{
    if (cause == eDC_UserRequested)
        StopClientBridge();
}

void CCoopNat::Shutdown()
{
    StopClientBridge();
    StopHost();

    if (gEnv && gEnv->pConsole)
    {
        gEnv->pConsole->RemoveCommand("coop_nat_status");
        gEnv->pConsole->RemoveCommand("coop_nat_join");
        gEnv->pConsole->RemoveCommand("coop_nat_connect");
    }

    if (s_lockInit)
    {
        DeleteCriticalSection(&s_lock);
        s_lockInit = false;
    }
}
