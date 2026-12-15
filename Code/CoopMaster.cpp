#include "StdAfx.h"
#include "CoopMaster.h"
#include "CoopMenu.h"
#include "CoopNat.h"
#include "BuildInfo.h"
#include "Game.h"
#include "GameCVars.h"
#include "GameRules.h"
#include "ILevelSystem.h"
#include "IGameRulesSystem.h"

#undef GetCommandLine
#undef GetUserName
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <winhttp.h>

#include <vector>
#include <string>

namespace
{
CRITICAL_SECTION s_serverLock;
bool s_lockInitialized = false;
volatile LONG s_isRefreshing = 0;
bool s_hasNewList = false;
std::vector<SCoopServerEntry> s_servers;
string s_publicIp;

constexpr float MasterHeartbeatIntervalSec = 55.0f;
float s_heartbeatTimer = MasterHeartbeatIntervalSec;
float s_fullCheckTimer = 0.0f;
bool s_lastHostFull = false;
int s_lastAnnouncedPlayers = 0;
int s_lastAnnouncedMaxPlayers = 0;
string s_lastAnnouncedMap;
int s_lastAnnouncedPort = 0;
bool s_wasAnnounced = false;

ICVar* s_cvarMasterHost = nullptr;
ICVar* s_cvarMasterAnnounce = nullptr;

constexpr size_t MaxHttpResponseBytes = 1024 * 1024;

bool IsValidIpv4(const char* text)
{
    if (!text || !*text) return false;
    int parts = 0;
    const char* p = text;
    while (*p)
    {
        if (parts >= 4) return false;
        if (*p < '0' || *p > '9') return false;
        int val = 0;
        int digits = 0;
        while (*p >= '0' && *p <= '9')
        {
            val = val * 10 + (*p - '0');
            if (++digits > 3 || val > 255) return false;
            ++p;
        }
        ++parts;
        if (*p == '.')
        {
            ++p;
            if (!*p) return false;
        }
        else if (*p != '\0')
        {
            return false;
        }
    }
    return parts == 4;
}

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

int ExtractJsonInt(const string& text, const char* key, int defVal)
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

std::wstring ToWide(const char* utf8)
{
    if (!utf8 || !*utf8) return L"";
    int req = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, nullptr, 0);
    if (req <= 0) return L"";
    std::wstring result(req - 1, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8, -1, &result[0], req);
    return result;
}

std::wstring MasterHost()
{
    const char* host = s_cvarMasterHost ? s_cvarMasterHost->GetString() : "";
    if (!host || !*host) return L"";
    return ToWide(host);
}

bool SendHttpRequest(const wchar_t* verb, const wchar_t* host, const wchar_t* path,
    const char* postData, size_t postDataLen, string& outResponse, int timeoutMs = 5000)
{
    if (!host || !*host) return false;
    wchar_t userAgent[128];
    swprintf_s(userAgent, L"CrysisCoop/%S", COOP_VERSION);

    HINTERNET hSession = WinHttpOpen(userAgent, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
        WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) return false;

    WinHttpSetTimeouts(hSession, timeoutMs, timeoutMs, timeoutMs, timeoutMs);

    INTERNET_PORT port = INTERNET_DEFAULT_HTTPS_PORT;
    DWORD openFlags = WINHTTP_FLAG_SECURE;

    // Check for localhost or custom port
    if (wcscmp(host, L"127.0.0.1") == 0 || wcscmp(host, L"localhost") == 0)
    {
        port = INTERNET_DEFAULT_HTTP_PORT;
        openFlags = 0;
    }

    HINTERNET hConnect = WinHttpConnect(hSession, host, port, 0);
    if (!hConnect)
    {
        WinHttpCloseHandle(hSession);
        return false;
    }

    HINTERNET hRequest = WinHttpOpenRequest(hConnect, verb, path, nullptr,
        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, openFlags);
    if (!hRequest)
    {
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return false;
    }

    LPCWSTR headers = L"Content-Type: application/json\r\nAccept: application/json\r\n";
    WinHttpAddRequestHeaders(hRequest, headers, (DWORD)-1, WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);

    const BOOL sent = WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
        (LPVOID)postData, (DWORD)postDataLen, (DWORD)postDataLen, 0);

    bool success = false;
    if (sent && WinHttpReceiveResponse(hRequest, nullptr))
    {
        DWORD statusCode = 0;
        DWORD statusSize = sizeof(statusCode);
        WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &statusSize, WINHTTP_NO_HEADER_INDEX);

        if (statusCode >= 200 && statusCode < 300)
        {
            success = true;
            char buffer[4096];
            DWORD bytesRead = 0;
            while (WinHttpReadData(hRequest, buffer, sizeof(buffer) - 1, &bytesRead) && bytesRead > 0)
            {
                if (outResponse.size() + bytesRead > MaxHttpResponseBytes)
                {
                    outResponse.clear();
                    success = false;
                    break;
                }
                buffer[bytesRead] = '\0';
                outResponse.append(buffer, bytesRead);
            }
        }
    }

    WinHttpCloseHandle(hRequest);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    return success;
}

void ParseServersJson(const char* json, std::vector<SCoopServerEntry>& outServers)
{
    outServers.clear();
    if (!json) return;
    const string doc(json);
    size_t colon = 0;
    if (!FindJsonKeyColon(doc, "servers", colon)) return;
    size_t pos = doc.find('[', colon + 1);
    if (pos == string::npos) return;
    ++pos;

    while (pos < doc.size())
    {
        while (pos < doc.size() && doc[pos] != '{' && doc[pos] != ']')
            ++pos;
        if (pos >= doc.size() || doc[pos] == ']') break;

        const size_t objStart = pos;
        int depth = 0;
        bool inString = false;
        bool escaped = false;
        size_t objEnd = string::npos;
        for (size_t i = objStart; i < doc.size(); ++i)
        {
            const char c = doc[i];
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

        const string objText = doc.substr(objStart, objEnd - objStart + 1);
        SCoopServerEntry entry;

        entry.id = ExtractJsonString(objText, "id");
        entry.ip = ExtractJsonString(objText, "ip");
        entry.port = ExtractJsonInt(objText, "port", 64087);
        entry.stunIp = ExtractJsonString(objText, "stun_ip");
        entry.stunPort = ExtractJsonInt(objText, "stun_port", 0);
        entry.localIp = ExtractJsonString(objText, "local_ip");
        entry.natType = ExtractJsonString(objText, "nat_type");
        entry.upnpOk = (ExtractJsonInt(objText, "upnp_ok", 0) != 0);
        entry.serverName = ExtractJsonString(objText, "server_name");
        entry.mapName = ExtractJsonString(objText, "map_name");
        entry.chapterName = ExtractJsonString(objText, "chapter_name");
        entry.difficulty = ExtractJsonInt(objText, "difficulty", 2);
        entry.playerCount = ExtractJsonInt(objText, "player_count", 1);
        entry.maxPlayers = ExtractJsonInt(objText, "max_players", 4);
        entry.hasPassword = (ExtractJsonInt(objText, "has_password", 0) != 0);
        entry.version = ExtractJsonString(objText, "version");
        entry.country = ExtractJsonString(objText, "country");
        entry.city = ExtractJsonString(objText, "city");
        entry.lastHeartbeat = ExtractJsonInt(objText, "last_heartbeat", 0);

        if (!entry.id.empty() && !IsValidServerId(entry.id))
            entry.id.clear();
        if (!entry.localIp.empty() && !IsValidIpv4(entry.localIp.c_str()))
            entry.localIp.clear();
        if (!entry.stunIp.empty() && (!IsValidIpv4(entry.stunIp.c_str()) || entry.stunPort < 1 || entry.stunPort > 65535))
        {
            entry.stunIp.clear();
            entry.stunPort = 0;
        }

        if (IsValidIpv4(entry.ip.c_str()) && entry.port >= 1 && entry.port <= 65535)
        {
            outServers.push_back(entry);
        }

        pos = objEnd + 1;
    }
}

struct SAnnounceParams
{
    int port;
    string serverName;
    string mapName;
    string chapterName;
    int difficulty;
    int playerCount;
    int maxPlayers;
    bool hasPassword;
    string stunIp;
    int stunPort;
    string localIp;
    string natType;
    bool upnpOk;
    string sessionKey;
};

DWORD WINAPI AnnounceThread(LPVOID param)
{
    SAnnounceParams* p = reinterpret_cast<SAnnounceParams*>(param);
    if (!p) return 0;

    string json;
    json.Format(
        "{\"port\":%d,\"server_name\":\"%s\",\"map_name\":\"%s\",\"chapter_name\":\"%s\","
        "\"difficulty\":%d,\"player_count\":%d,\"max_players\":%d,\"has_password\":%d,\"version\":\"%s\","
        "\"stun_ip\":\"%s\",\"stun_port\":%d,\"local_ip\":\"%s\",\"nat_type\":\"%s\",\"upnp_ok\":%d,\"session_key\":\"%s\"}",
        p->port, EscapeJson(p->serverName.c_str()).c_str(), EscapeJson(p->mapName.c_str()).c_str(),
        EscapeJson(p->chapterName.c_str()).c_str(), p->difficulty, p->playerCount, p->maxPlayers,
        p->hasPassword ? 1 : 0, COOP_VERSION,
        EscapeJson(p->stunIp.c_str()).c_str(), p->stunPort, EscapeJson(p->localIp.c_str()).c_str(),
        EscapeJson(p->natType.c_str()).c_str(), p->upnpOk ? 1 : 0, EscapeJson(p->sessionKey.c_str()).c_str());

    string response;
    const bool ok = SendHttpRequest(L"POST", MasterHost().c_str(), L"/api/servers/announce",
        json.c_str(), json.size(), response, 4000);

    if (ok)
    {
        string announcedIp = ExtractJsonString(response, "ip");
        string announcedId = ExtractJsonString(response, "id");
        if (!announcedIp.empty())
        {
            if (s_lockInitialized) EnterCriticalSection(&s_serverLock);
            s_publicIp = announcedIp;
            if (s_lockInitialized) LeaveCriticalSection(&s_serverLock);
        }
        if (!announcedId.empty())
        {
            CCoopNat::SetAnnouncedServerId(announcedId);
        }
    }

    CryLogAlways("[CrysisCoop] Master announce sent port=%d stun=%s:%d nat=%s upnp=%d ok=%d",
        p->port, p->stunIp.empty() ? "-" : p->stunIp.c_str(), p->stunPort,
        p->natType.empty() ? "-" : p->natType.c_str(), p->upnpOk ? 1 : 0, ok ? 1 : 0);

    delete p;
    return 0;
}

struct SRemoveParams
{
    int port;
    string sessionKey;
};

DWORD WINAPI RemoveThread(LPVOID param)
{
    SRemoveParams* p = reinterpret_cast<SRemoveParams*>(param);
    if (!p) return 0;
    string json;
    if (!p->sessionKey.empty())
        json.Format("{\"port\":%d,\"session_key\":\"%s\"}", p->port, EscapeJson(p->sessionKey.c_str()).c_str());
    else
        json.Format("{\"port\":%d}", p->port);

    string response;
    const bool ok = SendHttpRequest(L"POST", MasterHost().c_str(), L"/api/servers/remove",
        json.c_str(), json.size(), response, 4000);

    CryLogAlways("[CrysisCoop] Master remove sent port=%d ok=%d", p->port, ok ? 1 : 0);
    delete p;
    return 0;
}

bool FetchServerList(std::vector<SCoopServerEntry>& outServers, int timeoutMs)
{
    const std::wstring host = MasterHost();
    if (host.empty())
    {
        outServers.clear();
        return false;
    }

    string response;
    const bool ok = SendHttpRequest(L"GET", host.c_str(), L"/api/servers",
        nullptr, 0, response, timeoutMs);

    if (ok)
    {
        string clientIp = ExtractJsonString(response, "client_ip");
        outServers.clear();
        ParseServersJson(response.c_str(), outServers);

        if (s_lockInitialized) EnterCriticalSection(&s_serverLock);
        s_servers = outServers;
        s_hasNewList = true;
        if (!clientIp.empty()) s_publicIp = clientIp;
        if (s_lockInitialized) LeaveCriticalSection(&s_serverLock);

        CryLogAlways("[CrysisCoop] Master refresh OK, servers=%u", static_cast<unsigned>(outServers.size()));
    }
    else
    {
        CryLogAlways("[CrysisCoop] Master refresh failed");
    }
    return ok;
}

DWORD WINAPI RefreshThread(LPVOID)
{
    std::vector<SCoopServerEntry> parsed;
    FetchServerList(parsed, 5000);
    InterlockedExchange(&s_isRefreshing, 0);
    return 0;
}

void CmdMasterRefresh(IConsoleCmdArgs*)
{
    CCoopMaster::RequestRefresh();
}

void CmdMasterList(IConsoleCmdArgs*)
{
    const auto servers = CCoopMaster::GetServers();
    CryLogAlways("[CrysisCoop] Master server list count=%u", static_cast<unsigned>(servers.size()));
    for (size_t i = 0; i < servers.size(); ++i)
    {
        const auto& s = servers[i];
        CryLogAlways("  [%u] id=%s %s (%s:%d) stun=%s:%d nat=%s upnp=%d map=%s chapter=%s players=%d/%d pwd=%d loc=%s,%s ver=%s",
            static_cast<unsigned>(i + 1), s.id.c_str(), s.serverName.c_str(), s.ip.c_str(), s.port,
            s.stunIp.empty() ? "-" : s.stunIp.c_str(), s.stunPort,
            s.natType.empty() ? "-" : s.natType.c_str(), s.upnpOk ? 1 : 0,
            s.mapName.c_str(), s.chapterName.c_str(), s.playerCount, s.maxPlayers,
            s.hasPassword ? 1 : 0, s.country.c_str(), s.city.c_str(), s.version.c_str());
    }
}

void CmdMasterAnnounceNow(IConsoleCmdArgs*)
{
    ICVar* portVar = gEnv->pConsole->GetCVar("sv_port");
    const int port = portVar ? portVar->GetIVal() : 64087;
    ICVar* serverNameVar = gEnv->pConsole->GetCVar("sv_servername");
    const char* name = serverNameVar && serverNameVar->GetString() ? serverNameVar->GetString() : "CrysisCoop Server";

    auto* framework = g_pGame ? g_pGame->GetIGameFramework() : nullptr;
    ILevel* level = framework && framework->GetILevelSystem() ? framework->GetILevelSystem()->GetCurrentLevel() : nullptr;
    const char* map = level ? level->GetLevelInfo()->GetName() : "CoopIntro";

    CCoopMaster::Announce(port, name, map, "Contact", 2, 1, 4, false);
}

void TriggerServerHeartbeat()
{
    auto* framework = g_pGame ? g_pGame->GetIGameFramework() : nullptr;
    if (!framework) return;
    ILevel* level = framework->GetILevelSystem() ? framework->GetILevelSystem()->GetCurrentLevel() : nullptr;
    if (!level || !framework->IsGameStarted()) return;

    ICVar* portVar = gEnv->pConsole->GetCVar("sv_port");
    const int port = portVar ? portVar->GetIVal() : 64087;

    ICVar* serverNameVar = gEnv->pConsole->GetCVar("sv_servername");
    string name = serverNameVar && serverNameVar->GetString() ? serverNameVar->GetString() : "CrysisCoop Server";
    name.replace('_', ' ');

    const char* map = level->GetLevelInfo()->GetName();
    const char* chapter = CCoopMenu::StartName(map);
    if (!chapter || !*chapter) chapter = map;
    const int difficulty = g_pGameCVars ? g_pGameCVars->g_difficultyLevel : 2;

    CGameRules* rules = g_pGame ? g_pGame->GetGameRules() : nullptr;
    const int players = rules ? max(1, rules->GetPlayerCount()) : 1;

    ICVar* maxPlayersVar = gEnv->pConsole->GetCVar("sv_maxplayers");
    const int maxPlayers = maxPlayersVar ? maxPlayersVar->GetIVal() : 4;

    const bool isFull = (maxPlayers > 0 && players >= maxPlayers);
    s_lastHostFull = isFull;
    s_lastAnnouncedPlayers = players;
    s_lastAnnouncedMaxPlayers = maxPlayers;
    s_lastAnnouncedMap = map;
    CCoopNat::SetHostFull(isFull);

    ICVar* passVar = gEnv->pConsole->GetCVar("sv_password");
    const bool hasPass = (passVar && passVar->GetString() && passVar->GetString()[0] != '\0');

    CCoopMaster::Announce(port, name.c_str(), map, chapter, difficulty, players, maxPlayers, hasPass);
}

} // namespace

void CCoopMaster::Init()
{
    if (!s_lockInitialized)
    {
        InitializeCriticalSection(&s_serverLock);
        s_lockInitialized = true;
    }

    IConsole* console = gEnv->pConsole;
    s_cvarMasterHost = console->RegisterString("coop_master_host", "", 0,
        "Master server hostname for co-op lobby directory (empty = disabled).");
    s_cvarMasterAnnounce = console->RegisterInt("coop_master_announce", 1, 0,
        "1 = announce this server to master server directory when hosting, 0 = disable.");

    console->AddCommand("coop_master_refresh", &CmdMasterRefresh, VF_RESTRICTEDMODE, "Fetch public servers from master server.");
    console->AddCommand("coop_master_list", &CmdMasterList, VF_RESTRICTEDMODE, "Print cached master server list.");
    console->AddCommand("coop_master_announce_now", &CmdMasterAnnounceNow, VF_RESTRICTEDMODE, "Manually trigger server announce to master.");

    const char* hostStr = (s_cvarMasterHost && s_cvarMasterHost->GetString() && s_cvarMasterHost->GetString()[0])
        ? s_cvarMasterHost->GetString()
        : "(disabled)";
    CryLogAlways("[CrysisCoop] Master server initialized host=%s announce=%d",
        hostStr,
        s_cvarMasterAnnounce ? s_cvarMasterAnnounce->GetIVal() : 1);
}

void CCoopMaster::Shutdown()
{
    if (s_wasAnnounced && s_lastAnnouncedPort > 0)
    {
        s_wasAnnounced = false;
        SRemoveParams* p = new SRemoveParams();
        p->port = s_lastAnnouncedPort;
        p->sessionKey = CCoopNat::GetOrCreateSessionKey();
        HANDLE thread = CreateThread(nullptr, 0, RemoveThread, p, 0, nullptr);
        if (thread)
        {
            WaitForSingleObject(thread, 1500);
            CloseHandle(thread);
        }
        else
        {
            delete p;
        }
    }

    if (gEnv && gEnv->pConsole)
    {
        gEnv->pConsole->RemoveCommand("coop_master_refresh");
        gEnv->pConsole->RemoveCommand("coop_master_list");
        gEnv->pConsole->RemoveCommand("coop_master_announce_now");
    }

    if (s_lockInitialized)
    {
        DeleteCriticalSection(&s_serverLock);
        s_lockInitialized = false;
    }
}

bool CCoopMaster::IsAnnounceEnabled()
{
    if (!s_cvarMasterAnnounce || s_cvarMasterAnnounce->GetIVal() == 0) return false;
    if (MasterHost().empty()) return false;

    const ICmdLine* cmd = gEnv->pSystem->GetICmdLine();
    if (cmd->FindArg(eCLAT_Pre, "coop_nat_force") || cmd->FindArg(eCLAT_Pre, "coop_nat_test"))
        return true;

    // Do not announce during automated test probes
    if (cmd->FindArg(eCLAT_Pre, "coop_smoketest") ||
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
        cmd->FindArg(eCLAT_Pre, "coop_transitionprobe"))
    {
        return false;
    }

    return true;
}

void CCoopMaster::Announce(int port, const char* serverName, const char* mapName, const char* chapterName,
    int difficulty, int playerCount, int maxPlayers, bool hasPassword)
{
    s_lastAnnouncedPort = port;
    s_wasAnnounced = true;

    const SCoopNatInfo nat = CCoopNat::GetHostInfo();

    SAnnounceParams* p = new SAnnounceParams();
    p->port = port;
    p->serverName = serverName ? serverName : "CrysisCoop Server";
    p->mapName = mapName ? mapName : "CoopIntro";
    p->chapterName = chapterName ? chapterName : "Contact";
    p->difficulty = difficulty;
    p->playerCount = playerCount;
    p->maxPlayers = maxPlayers;
    p->hasPassword = hasPassword;
    p->stunIp = nat.stunIp;
    p->stunPort = nat.stunPort;
    p->localIp = nat.localIp;
    p->natType = nat.natType;
    p->upnpOk = nat.upnpDirectOk;
    p->sessionKey = CCoopNat::GetOrCreateSessionKey();

    HANDLE thread = CreateThread(nullptr, 0, AnnounceThread, p, 0, nullptr);
    if (thread) CloseHandle(thread);
    else delete p;
}

void CCoopMaster::Remove(int port, const char* sessionKey)
{
    s_wasAnnounced = false;
    SRemoveParams* p = new SRemoveParams();
    p->port = port;
    p->sessionKey = (sessionKey && *sessionKey) ? string(sessionKey) : CCoopNat::GetOrCreateSessionKey();
    HANDLE thread = CreateThread(nullptr, 0, RemoveThread, p, 0, nullptr);
    if (thread) CloseHandle(thread);
    else delete p;
}

void CCoopMaster::TriggerImmediateHeartbeat()
{
    if (gEnv && gEnv->bServer && IsAnnounceEnabled())
    {
        s_heartbeatTimer = 0.0f;
        TriggerServerHeartbeat();
    }
}

void CCoopMaster::RequestRefresh()
{
    if (MasterHost().empty())
    {
        if (s_lockInitialized)
        {
            EnterCriticalSection(&s_serverLock);
            s_servers.clear();
            s_hasNewList = true;
            LeaveCriticalSection(&s_serverLock);
        }
        return;
    }
    if (InterlockedCompareExchange(&s_isRefreshing, 1, 0) == 0)
    {
        HANDLE thread = CreateThread(nullptr, 0, RefreshThread, nullptr, 0, nullptr);
        if (thread) CloseHandle(thread);
        else InterlockedExchange(&s_isRefreshing, 0);
    }
}

bool CCoopMaster::FetchServersNow(std::vector<SCoopServerEntry>& outServers, int timeoutMs)
{
    return FetchServerList(outServers, timeoutMs);
}

bool CCoopMaster::IsRefreshing()
{
    return s_isRefreshing != 0;
}

bool CCoopMaster::HasNewList()
{
    if (!s_lockInitialized) return false;
    EnterCriticalSection(&s_serverLock);
    const bool res = s_hasNewList;
    s_hasNewList = false;
    LeaveCriticalSection(&s_serverLock);
    return res;
}

std::vector<SCoopServerEntry> CCoopMaster::GetServers()
{
    std::vector<SCoopServerEntry> copy;
    if (s_lockInitialized)
    {
        EnterCriticalSection(&s_serverLock);
        copy = s_servers;
        LeaveCriticalSection(&s_serverLock);
    }
    return copy;
}

string CCoopMaster::GetPublicIp()
{
    string ip;
    if (s_lockInitialized) EnterCriticalSection(&s_serverLock);
    ip = s_publicIp;
    if (s_lockInitialized) LeaveCriticalSection(&s_serverLock);
    return ip;
}

void CCoopMaster::Update(float dt)
{
    if (gEnv->bServer && IsAnnounceEnabled())
    {
        auto* framework = g_pGame ? g_pGame->GetIGameFramework() : nullptr;
        if (framework && framework->IsGameStarted())
        {
            ICVar* portVar = gEnv->pConsole->GetCVar("sv_port");
            const int port = portVar ? portVar->GetIVal() : 64087;
            CCoopNat::EnsureHostStarted(port);

            s_fullCheckTimer += dt;
            if (s_fullCheckTimer >= 1.0f)
            {
                s_fullCheckTimer = 0.0f;
                CGameRules* rules = g_pGame ? g_pGame->GetGameRules() : nullptr;
                const int players = rules ? max(1, rules->GetPlayerCount()) : 1;
                ICVar* maxPlayersVar = gEnv->pConsole->GetCVar("sv_maxplayers");
                const int maxPlayers = maxPlayersVar ? maxPlayersVar->GetIVal() : 4;
                ILevel* level = framework->GetILevelSystem() ? framework->GetILevelSystem()->GetCurrentLevel() : nullptr;
                const char* map = (level && level->GetLevelInfo()) ? level->GetLevelInfo()->GetName() : "";
                const bool isFull = (maxPlayers > 0 && players >= maxPlayers);
                if (isFull != s_lastHostFull)
                {
                    s_lastHostFull = isFull;
                    CCoopNat::SetHostFull(isFull);
                }
                const bool stateChanged = s_wasAnnounced &&
                    (players != s_lastAnnouncedPlayers ||
                     maxPlayers != s_lastAnnouncedMaxPlayers ||
                     (map[0] != '\0' && s_lastAnnouncedMap != map));
                if (stateChanged)
                {
                    s_heartbeatTimer = 0.0f;
                    TriggerServerHeartbeat();
                }
            }
        }

        s_heartbeatTimer += dt;
        if (s_heartbeatTimer >= MasterHeartbeatIntervalSec)
        {
            s_heartbeatTimer = 0.0f;
            TriggerServerHeartbeat();
        }
    }
    else
    {
        auto* framework = g_pGame ? g_pGame->GetIGameFramework() : nullptr;
        if (gEnv->bServer && framework && framework->IsGameStarted() && CCoopNat::IsUpnpEnabled())
        {
            ICVar* portVar = gEnv->pConsole->GetCVar("sv_port");
            const int port = portVar ? portVar->GetIVal() : 64087;
            CCoopNat::EnsureHostStarted(port);
        }
        else if (CCoopNat::IsHostRunning())
        {
            CCoopNat::StopHost();
        }
        if (s_wasAnnounced && s_lastAnnouncedPort > 0)
            CCoopMaster::Remove(s_lastAnnouncedPort);
        s_lastHostFull = false;
        s_lastAnnouncedPlayers = 0;
        s_lastAnnouncedMaxPlayers = 0;
        s_lastAnnouncedMap.clear();
        s_fullCheckTimer = 0.0f;
        s_heartbeatTimer = MasterHeartbeatIntervalSec;
    }
}
