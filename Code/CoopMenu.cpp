#include "StdAfx.h"
#include "SplitScreen.h"
#include "CoopMenu.h"
#include "CoopMaster.h"
#include "CoopNat.h"
#include "CoopMode.h"
#include "CoopText.h"
#include "Game.h"
#include "IHardwareMouse.h"
#include "ILevelSystem.h"
#include "Menus/FlashMenuObject.h"
#include "Menus/FlashMenuScreen.h"
#include "Menus/MPHub.h"
#include "IPlayerProfiles.h"
#include <share.h>

#undef GetCommandLine
#undef GetUserName
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

namespace
{
const char ServerReadyMarker[] = "AI level ready role=0 server=1";
const float ServerStartSeconds = 180;
const int MaxPlayers = 4;

// A chapter without a level is not ported yet; the list still shows it.
// Names and descriptions are the texts chapter_<id> and desc_<id>.
struct SStart { const char* id; const char* level; const char* flags; };
// The campaign in mission order.
const SStart Starts[] = {
    { "Contact", "CoopIntro", "-coop_island -coop_intro" },
    { "Recovery", "CoopVillage", "-coop_village" },
    { "Relic", "CoopRescue", "-coop_rescue" },
    { "Assault", "CoopHarbor", "-coop_harbor" },
    { "Onslaught", "CoopTank", "-coop_tank" },
    { "Awakening", "CoopMine", "-coop_mine" },
    { "Core", "CoopCore", "-coop_core" },
    { "Paradise", "CoopIce", "-coop_ice" },
    { "Exodus", "CoopSphere", "-coop_sphere" },
    { "Ascension", "CoopAscension", "-coop_ascension" },
    { "Reckoning", "CoopFleet", "-coop_fleet" },
};
const int ChapterCount = int(sizeof(Starts) / sizeof(Starts[0]));
const int DefaultPort = 64087;

// Friends type the address, so the default port is left out.
string Address(const string& ip, int port)
{
    string address = ip;
    if (port != DefaultPort) address.Format("%s:%d", ip.c_str(), port);
    return address;
}

const SStart* FindStart(const char* id)
{
    for (const SStart& start : Starts)
        if (id && !stricmp(start.id, id)) return &start;
    return nullptr;
}

float Now() { return SplitScreen::Seconds(); }

// The difficulty last chosen for the campaign on this profile, as the original
// CFlashMenuObject::SetDifficulty reads it; Normal when none was chosen.
IPlayerProfile* CurrentProfile()
{
    IPlayerProfileManager* profiles = g_pGame->GetIGameFramework()->GetIPlayerProfileManager();
    return profiles ? profiles->GetCurrentProfile(profiles->GetCurrentUser()) : nullptr;
}

int HostDifficulty()
{
    int level = 2;
    IPlayerProfile* profile = CurrentProfile();
    TFlowInputData data;
    if (profile && profile->GetAttribute("Singleplayer.LastSelectedDifficulty", data, false))
        data.GetValueWithConversion(level);
    return level >= 1 && level <= 4 ? level : 2;
}

const char ShowKillsAttribute[] = "Coop.ShowKills";
}

bool CCoopMenu::HostShowKills()
{
    int show = 0;
    TFlowInputData data;
    IPlayerProfile* profile = CurrentProfile();
    if (profile && profile->GetAttribute(ShowKillsAttribute, data, false))
        data.GetValueWithConversion(show);
    return show != 0;
}

void CCoopMenu::SetHostShowKills(bool show)
{
    // The screen saves the profile afterwards, as it does for the difficulty.
    if (IPlayerProfile* profile = CurrentProfile())
        profile->SetAttribute(ShowKillsAttribute, TFlowInputData(int(show ? 1 : 0)));
}

const char* CCoopMenu::StartId(int index)
{
    return index >= 0 && index < ChapterCount ? Starts[index].id : "";
}

// Filled in Init, once the game's language is known.
char CCoopMenu::UnreachableText[1024] = "";

const char* CCoopMenu::StartName(const char* id)
{
    const SStart* start = FindStart(id);
    return start ? CoopText::Get(string("chapter_") + start->id) : id;
}

const char* CCoopMenu::StartDescription(const char* id)
{
    const SStart* start = FindStart(id);
    return start ? CoopText::Get(string("desc_") + start->id) : "";
}

string CCoopMenu::HostAddress() const
{
    if (!m_process) return string();
    const string publicIp = CCoopMaster::GetPublicIp();
    if (!publicIp.empty())
        return Address(publicIp, m_port);
    return Address(LocalAddress(), m_port);
}

void CCoopMenu::ShowStarts(IFlashPlayer* player)
{
    const char ScreenPath[] = "_root.Root.MainMenu.MultiPlayer.CreateGame_M.CreateGame.CreateGame_Controls.";
    for (const SStart& start : Starts)
    {
        SFlashVarValue level[2] = { start.id, StartName(start.id) };
        player->Invoke("addMultiplayerLevel", level, 2);
        string number, count, players;
        number.Format("%d", int(&start - Starts) + 1);
        count.Format("%d", ChapterCount);
        players.Format("%d", MaxPlayers);
        string details = CoopText::Format("detail_chapter", number, count) + "|" +
            CoopText::Format("detail_status", CoopText::Get(start.level ? "detail_playable" : "detail_soon"));
        if (start.level) details += "|" + CoopText::Format("detail_players", players);
        SFlashVarValue info[4] = { start.id, details.c_str(), StartDescription(start.id), start.level != nullptr };
        player->Invoke((string(ScreenPath) + "coopSetStart").c_str(), info, 4);
    }
    player->Invoke1((string(ScreenPath) + "coopSetDifficulty").c_str(), HostDifficulty());
    player->Invoke1((string(ScreenPath) + "coopSetShowKills").c_str(), HostShowKills());
    ICVar* port = gEnv->pConsole->GetCVar("sv_port");
    const int hostPort = port ? port->GetIVal() : DefaultPort;
    const string publicIp = CCoopMaster::GetPublicIp();
    string addressStr = Address(LocalAddress(), hostPort);
    if (!publicIp.empty())
        addressStr = Address(publicIp, hostPort);
    player->Invoke1((string(ScreenPath) + "coopSetAddress").c_str(), addressStr.c_str());
}

string CCoopMenu::LocalAddress()
{
    // Prefer a private LAN address; a VPN or public address is only a fallback.
    char host[256];
    addrinfo hints = {}, *found = nullptr;
    hints.ai_family = AF_INET;
    if (gethostname(host, sizeof(host)) || getaddrinfo(host, nullptr, &hints, &found)) return "127.0.0.1";
    string best, fallback;
    for (addrinfo* entry = found; entry; entry = entry->ai_next)
    {
        const unsigned char* ip = reinterpret_cast<const unsigned char*>(&reinterpret_cast<sockaddr_in*>(entry->ai_addr)->sin_addr);
        if (ip[0] == 127 || (ip[0] == 169 && ip[1] == 254)) continue;
        string text;
        text.Format("%d.%d.%d.%d", ip[0], ip[1], ip[2], ip[3]);
        const bool lan = ip[0] == 10 || (ip[0] == 172 && ip[1] >= 16 && ip[1] < 32) || (ip[0] == 192 && ip[1] == 168);
        if (lan && best.empty()) best = text;
        if (fallback.empty()) fallback = text;
    }
    freeaddrinfo(found);
    if (!best.empty()) return best;
    return !fallback.empty() ? fallback : string("127.0.0.1");
}

void CCoopMenu::Init()
{
    strncpy_s(UnreachableText, CoopText::Get("unreachable"), _TRUNCATE);
    const ICmdLine* command = gEnv->pSystem->GetICmdLine();
    if (ICVar* maxPlayers = gEnv->pConsole->GetCVar("sv_maxplayers"))
        if (CoopMode::MenuFlow()) maxPlayers->Set(MaxPlayers);
    if (const ICmdLineArg* capture = command->FindArg(eCLAT_Pre, "coop_menucapture"))
        m_capturePath = capture->GetValue();
    if (const ICmdLineArg* script = command->FindArg(eCLAT_Pre, "coop_menuscript"))
    {
        if (FILE* file = fopen(script->GetValue(), "r"))
        {
            char line[256];
            while (fgets(line, sizeof(line), file))
            {
                string text = line;
                text.TrimRight("\r\n ");
                if (!text.empty()) m_script.push_back(text);
            }
            fclose(file);
        }
        CryLogAlways("[CrysisCoop] MENU script lines=%u", static_cast<unsigned>(m_script.size()));
    }
}

bool CCoopMenu::Host(ILevelRotation* rotation, CMPHub* hub)
{
    // A start just added to the rotation is the choice; the list has no removal.
    string id;
    rotation->First();
    do id = rotation->GetNextLevel(); while (rotation->Advance());
    const SStart* start = FindStart(id);
    if (!start) return false;
    const char* level = start->level;
    StopServer();
    m_hub = hub;
    if (!level)
    {
        Failed(CoopText::Get("not_ported"));
        return true;
    }
    IConsole* console = gEnv->pConsole;
    ICVar* portVar = console->GetCVar("sv_port");
    ICVar* maxPlayers = console->GetCVar("sv_maxplayers");
    ICVar* password = console->GetCVar("sv_password");
    ICVar* serverName = console->GetCVar("sv_servername");
    m_port = portVar ? portVar->GetIVal() : DefaultPort;
    const string secret = password ? password->GetString() : "";
    // Values are passed on the server command line; a quote would alter how
    // Windows parses the following arguments and can prevent startup.
    if (secret.find(' ') != string::npos || secret.find('"') != string::npos ||
        secret.find(';') != string::npos || secret.find('\r') != string::npos ||
        secret.find('\n') != string::npos)
    {
        Failed(CoopText::Get("err_password"));
        return true;
    }
    string name = serverName ? serverName->GetString() : "";
    name.replace(' ', '_');
    name.replace('"', '_');
    name.replace(';', '_');
    name.replace('\r', '_');
    name.replace('\n', '_');

    char exePath[MAX_PATH];
    GetModuleFileNameA(nullptr, exePath, MAX_PATH);
    string root = exePath;
    root = root.substr(0, root.rfind('\\'));
    const string bin = root;
    root = root.substr(0, root.rfind('\\'));
    char userPath[MAX_PATH];
    const string userFolder = gEnv->pCryPak->AdjustFileName("%USER%/CoopServer", userPath, 0);
    CreateDirectoryA(userFolder.c_str(), nullptr);
    m_gameRoot = root;
    m_serverLog = userFolder + "\\CoopServer.log";
    DeleteFileA(m_serverLog.c_str());
    DeleteFileA((root + "\\CoopServer.log").c_str());
    m_logOffset = 0;

    // The game waits in the lobby until every player says ready.
    CCoopNat::StopClientBridge();
    m_sessionKey = CCoopNat::GenerateSessionKey();
    string command;
    command.Format("\"%s\\CrysisHeadlessServer.exe\" -root \"%s\" -mod CrysisCoop -coop_ai -coop_quietlog -coop_session %s %s%s -coop_lobby %d -coop_difficulty %d -userpath \"%s\" -logfile CoopServer.log "
        "+con_restricted 0 +g_startFirstTime 0 +sv_port %d +sv_lanonly 1 +sv_cheatprotection 0 +sv_gamerules InstantAction +sv_maxplayers %d +g_timelimit 0 +g_friendlyfireratio %.3f",
        bin.c_str(), userFolder.c_str(), m_sessionKey.c_str(), start->flags, HostShowKills() ? " -coop_showkills" : "", int(start - Starts), HostDifficulty(), userFolder.c_str(), m_port, min(maxPlayers ? maxPlayers->GetIVal() : MaxPlayers, MaxPlayers),
        console->GetCVar("g_friendlyfireratio")->GetFVal());
    if (!name.empty()) command += string(" +sv_servername ") + name;
    if (!secret.empty()) command += string(" +sv_password ") + secret;
    // As the original Create Game's DX10 option: "x" gives the server the single-player
    // physics, procedural breaking and destruction, replicated to the (DX10) clients.
    const bool immersive = gEnv->pRenderer && gEnv->pRenderer->GetRenderType() == eRT_DX10;
    command += string(" +map \"") + level + (immersive ? " x\"" : "\"");

    m_job = CreateJobObjectA(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = {};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (m_job) SetInformationJobObject(m_job, JobObjectExtendedLimitInformation, &limits, sizeof(limits));

    STARTUPINFOA startup = {};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process = {};
    string mutableCommand = command;
    if (!m_job || !CreateProcessA(nullptr, mutableCommand.begin(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW | CREATE_SUSPENDED,
        nullptr, root.c_str(), &startup, &process))
    {
        CryLogAlways("[CrysisCoop] MENU server launch failed error=%lu", GetLastError());
        Failed(CoopText::Get("err_server_exe"));
        return true;
    }
    // Without job ownership the host would keep running after the player
    // leaves the lobby, holding the port and preventing the next game.
    if (!AssignProcessToJobObject(m_job, process.hProcess))
    {
        const DWORD error = GetLastError();
        TerminateProcess(process.hProcess, 1);
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
        CryLogAlways("[CrysisCoop] MENU server job assignment failed error=%lu", error);
        Failed(CoopText::Get("err_server_prepare"));
        return true;
    }
    if (ResumeThread(process.hThread) == DWORD(-1))
    {
        const DWORD error = GetLastError();
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
        CryLogAlways("[CrysisCoop] MENU server resume failed error=%lu", error);
        Failed(CoopText::Get("err_server_start"));
        return true;
    }
    CloseHandle(process.hThread);
    m_process = process.hProcess;
    m_starting = true;
    m_startedAt = Now();
    m_nextPoll = m_startedAt + 0.5f;
    // Loading the island takes a while; say so rather than "connecting".
    hub->ShowLoadingDlg(CoopText::Format("preparing", StartName(start->id)).c_str());
    CryLogAlways("[CrysisCoop] MENU server starting start=%s level=%s port=%d difficulty=%d showkills=%d", start->id, level, m_port, HostDifficulty(), int(HostShowKills()));
    return true;
}

bool CCoopMenu::ServerReady()
{
    FILE* log = _fsopen(m_serverLog.c_str(), "rb", _SH_DENYNO);
    if (!log) return false;
    fseek(log, m_logOffset, SEEK_SET);
    string text;
    char buffer[4096];
    for (size_t read; (read = fread(buffer, 1, sizeof(buffer), log)) > 0;) text.append(buffer, read);
    fclose(log);
    // Keep a marker that is cut by this read inside the next one.
    m_logOffset += max(0L, static_cast<long>(text.size()) - static_cast<long>(sizeof(ServerReadyMarker)));
    return text.find(ServerReadyMarker) != string::npos;
}

void CCoopMenu::ProvideTexts()
{
    // A screen that is loaded again starts without them.
    CFlashMenuObject* menu = g_pGame->GetMenu();
    if (!menu) return;
    for (const auto id : { CFlashMenuObject::MENUSCREEN_FRONTENDSTART, CFlashMenuObject::MENUSCREEN_FRONTENDINGAME })
    {
        CFlashMenuScreen* screen = menu->GetMenuScreen(id);
        IFlashPlayer* player = screen && screen->IsLoaded() ? screen->GetFlashPlayer() : nullptr;
        SFlashVarValue texts(false);
        const bool present = player && player->GetVariable("_root.CoopTexts", &texts) &&
            (texts.GetType() == SFlashVarValue::eConstStrPtr || texts.GetType() == SFlashVarValue::eConstWstrPtr);
        if (player && !present)
            player->SetVariable("_root.CoopTexts", SFlashVarValue(CoopText::Packed().c_str()));
    }
}

void CCoopMenu::Update()
{
    // bClient describes an active game context and can be false in the initial
    // front end. Menus need their texts before the player joins any game.
    if (!gEnv->pSystem->IsDedicated()) ProvideTexts();
    UpdateScript();
    if (!m_starting || Now() < m_nextPoll) return;
    m_nextPoll = Now() + 0.5f;
    if (WaitForSingleObject(m_process, 0) == WAIT_OBJECT_0)
    {
        Failed(CoopText::Get("err_server_stopped"));
        return;
    }
    if (ServerReady())
    {
        m_starting = false;
        if (!m_serverLog.empty() && !m_gameRoot.empty())
            CopyFileA(m_serverLog.c_str(), (m_gameRoot + "\\CoopServer.log").c_str(), FALSE);
        string connect;
        connect.Format("connect 127.0.0.1 %d", m_port);
        CryLogAlways("[CrysisCoop] MENU server ready after %.1f seconds", Now() - m_startedAt);
        g_pGame->GetIGameFramework()->ExecuteCommandNextFrame(connect.c_str());
    }
    else if (Now() - m_startedAt > ServerStartSeconds)
    {
        Failed(CoopText::Get("err_server_timeout"));
    }
}

static void EnsureWindowFocus()
{
    if (!gEnv->pRenderer) return;
    HWND hwnd = (HWND)gEnv->pRenderer->GetHWND();
    if (!hwnd) return;
    HWND fg = GetForegroundWindow();
    if (fg != hwnd)
    {
        DWORD fgThread = fg ? GetWindowThreadProcessId(fg, NULL) : 0;
        DWORD myThread = GetCurrentThreadId();
        if (fgThread && fgThread != myThread) AttachThreadInput(fgThread, myThread, TRUE);
        SetForegroundWindow(hwnd);
        SetFocus(hwnd);
        if (fgThread && fgThread != myThread) AttachThreadInput(fgThread, myThread, FALSE);
    }
}

void CCoopMenu::UpdateScript()
{
    if (m_scriptLine >= m_script.size() || Now() < m_scriptWait) return;
    EnsureWindowFocus();
    IHardwareMouse* mouse = gEnv->pSystem->GetIHardwareMouse();
    // Flash needs each step of a click in a frame of its own.
    if (m_clickStep)
    {
        mouse->Event(m_clickX, m_clickY, m_clickStep == 2 ? HARDWAREMOUSEEVENT_LBUTTONDOWN : HARDWAREMOUSEEVENT_LBUTTONUP);
        --m_clickStep;
        m_scriptWait = Now() + 0.3f;
        return;
    }
    const string line = m_script[m_scriptLine++];
    const char* args = strchr(line.c_str(), ' ');
    args = args ? args + 1 : "";
    const string verb = line.substr(0, line.find(' '));
    if (verb == "waitconnected" || verb == "waitlevel")
    {
        auto* framework = g_pGame->GetIGameFramework();
        ILevel* level = framework->GetILevelSystem()->GetCurrentLevel();
        const bool rightLevel = verb != "waitlevel" || (level && !stricmp(level->GetLevelInfo()->GetName(), args));
        if (!rightLevel || !framework->GetClientChannel() || !framework->GetClientActor() || !framework->IsGameStarted())
        {
            --m_scriptLine;
            m_scriptWait = Now() + 0.5f;
            return;
        }
    }
    CryLogAlways("[CrysisCoop] MENU script %s", line.c_str());
    if (verb == "wait")
    {
        m_scriptWait = Now() + static_cast<float>(atof(args));
    }
    else if (verb == "click")
    {
        sscanf(args, "%d %d", &m_clickX, &m_clickY);
        mouse->Event(m_clickX, m_clickY, HARDWAREMOUSEEVENT_MOVE);
        m_clickStep = 2;
        m_scriptWait = Now() + 0.3f;
    }
    else if (verb == "fs")
    {
        const char* fsArgs = strchr(args, ' ');
        const string name = fsArgs ? string(args, fsArgs - args) : string(args);
        if (CFlashMenuObject* menu = g_pGame->GetMenu()) menu->HandleFSCommand(name.c_str(), fsArgs ? fsArgs + 1 : "");
    }
    else if (verb == "cmd")
    {
        g_pGame->GetIGameFramework()->ExecuteCommandNextFrame(args);
    }
    else if (verb == "dropconnection")
    {
        // Exercise an unexpected disconnect, including the menu host's server
        // ownership path; the normal disconnect command means intentional leave.
        if (INetChannel* channel = g_pGame->GetIGameFramework()->GetClientChannel())
            channel->Disconnect(eDC_Timeout, "Menu test connection drop");
    }
    else if (verb == "set")
    {
        // Typing is not scripted; this fills a Flash text field instead.
        const char* value = strchr(args, ' ');
        CFlashMenuObject* menu = g_pGame->GetMenu();
        CFlashMenuScreen* screen = menu ? menu->GetMenuScreen(CFlashMenuObject::MENUSCREEN_FRONTENDSTART) : nullptr;
        if (screen && value) screen->SetVariable(string(args, value - args).c_str(), value + 1);
    }
    else if (verb == "shot" && !m_capturePath.empty() && gEnv->pRenderer)
    {
        string filename;
        filename.Format("%s\\%s.jpg", m_capturePath.c_str(), args);
        const bool saved = gEnv->pRenderer->ScreenShot(filename.c_str());
        CryLogAlways("[CrysisCoop] MENU capture saved=%d file=%s", saved ? 1 : 0, filename.c_str());
    }
    else if (verb == "quit")
    {
        gEnv->pSystem->Quit();
    }
}

void CCoopMenu::Failed(const char* message)
{
    CryLogAlways("[CrysisCoop] MENU failed: %s", message);
    if (!m_serverLog.empty() && !m_gameRoot.empty())
        CopyFileA(m_serverLog.c_str(), (m_gameRoot + "\\CoopServer.log").c_str(), FALSE);
    StopServer();
    if (m_hub)
    {
        m_hub->CloseLoadingDlg();
        m_hub->ShowError(message);
    }
}

void CCoopMenu::OnDisconnected(int cause)
{
    // A dropped host must be able to rejoin the running campaign. Keep the
    // server on network errors; an intentional leave, new host or quit ends it.
    if (m_process && !m_starting)
    {
        if (cause == eDC_UserRequested) StopServer();
        else CryLogAlways("[CrysisCoop] MENU server kept for rejoin cause=%d", cause);
    }
}

void CCoopMenu::StopServer()
{
    m_starting = false;
    if (m_process && m_port > 0)
    {
        CCoopMaster::Remove(m_port, m_sessionKey.c_str());
        CCoopNat::UpnpRemovePortAsync(m_port);
    }
    if (m_process) CloseHandle(m_process);
    if (m_job) CloseHandle(m_job); // Closing the kill-on-close job ends the server.
    m_process = m_job = nullptr;
    m_sessionKey.clear();
}

void CCoopMenu::Shutdown()
{
    StopServer();
}
