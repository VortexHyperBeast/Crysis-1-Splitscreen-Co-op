#include "StdAfx.h"
#include "SplitScreen.h"
#include "SplitCost.h"
#include "SplitChatGame.h"
#include "SplitLook.h"
#include "SplitButtons.h"
#include "SplitControls.h"
#include "SplitPlayers.h"

#include <ICmdLine.h>
#include <IInput.h>
#include <IGameFramework.h>
#include <ILevelSystem.h>
#include "Game.h"
#include "GameCVars.h"
#include "GameRules.h"
#include "SplitTest.h"
#include "CoopRevive.h"
#include <ISound.h>
#include <windows.h>
#include <shlobj.h>
#include <cstdio>
#include <map>
#include <vector>
#include <io.h>
#include <cstring>

// See SplitScreen.h. Every client is a whole game of its own; this file only
// makes it behave like one view of a split screen: its window covers its
// region without a frame, it reads only its own pad, and it keeps running and
// reading that pad while another player's window has the keyboard focus.
namespace
{
int g_player = 0;          // 1-based; 0 = split-screen off
int g_profile = 0;         // -split_profile: whose folder it uses; 0 = that of its own number
int g_pad = -1;            // XInput user index owned by this player
bool g_kbm = false;        // owns keyboard and mouse
bool g_mute = false;
bool g_tags = false;
bool g_tagsSetup = false;   // as the setup screen has it
int g_keptLook = -1, g_keptInvert = -1;   // the player's own from pausemenu.cfg, -1 = the profile's
float g_keepAt = -1;        // the original menu changed one of them: keep it then
SplitPlayers::List g_players;       // as the server last told them
SplitPlayers::Name g_names[4];     // the last known ones
bool g_expected[4] = {};           // on the way into the game: a line says when they are there
float g_playersAt = -1;
string g_ownName;
bool g_nameChanged = false;
int g_subtitles = -1;     // hud_subtitles for every window, -1 = profile's
bool g_padSwitched = false;     // another pad since the last read: start clean with it
DWORD g_padGoneAt = 0;          // this player's pad was given away and there is none now
int g_session = 0;              // -split_session: the launcher whose session.cfg counts
RECT g_rect = {};
bool g_hasRect = false;
// -split_cinema: this window covers the monitor while a cutscene plays (the first player on it).
RECT g_cinema = {};
bool g_hasCinema = false;
bool g_cinemaOn = false;   // this player has a scene
bool g_covering = false;   // this window covers the monitor now
HWND g_behind = nullptr;   // the window that covers it, if it is another player's
float g_settleUntil = -1;  // the renderer may move the window once more after a new size
int g_autoStart = 0;       // server side

HWND g_window = nullptr;
WNDPROC g_previousProc = nullptr;
bool g_devicesApplied = false;
bool g_foregroundDone = false;
float g_nextWindowCheck = 0;
int g_renameTries = 0;
int g_focusTries = 0;

const char* Arg(const char* name)
{
    const ICmdLineArg* arg = gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, name);
    return arg ? arg->GetValue() : nullptr;
}

bool Flag(const char* name)
{
    const ICmdLineArg* arg = gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, name);
    if (!arg) return false;
    const char* value = arg->GetValue();
    return !value || !*value || *value == '-' || atoi(value) != 0;
}

// "\\progress.cfg"; online games have four saves of their own: "\\online-progress.cfg", "\\online-progress-2.cfg" and so on.
string SaveFile(const char* what)
{
    string file;
    if (!Flag("split_online")) { file.Format("\\%s.cfg", what); return file; }
    const char* save = Arg("split_save");
    const int number = save ? atoi(save) : 1;
    if (number > 1 && number <= 4) file.Format("\\online-%s-%d.cfg", what, number); else file.Format("\\online-%s.cfg", what);
    return file;
}

// ---------------------------------------------------------------------------
// Import table patching. CryInput.dll imports XInput by ordinal (1.2.1:
// 2 = XInputGetState, 3 = XInputSetState, 4 = XInputGetCapabilities);
// other modules import USER32 functions by name.
bool PatchImport(HMODULE module, const char* dll, const char* name, WORD ordinal, void* replacement, void** original)
{
    if (!module) return false;
    auto* base = reinterpret_cast<unsigned char*>(module);
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    const IMAGE_DATA_DIRECTORY& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress) return false;
    bool patched = false;
    for (auto* desc = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress); desc->Name; ++desc)
    {
        if (_stricmp(reinterpret_cast<const char*>(base + desc->Name), dll) != 0) continue;
        if (!desc->OriginalFirstThunk || !desc->FirstThunk) continue;
        auto* lookup = reinterpret_cast<IMAGE_THUNK_DATA*>(base + desc->OriginalFirstThunk);
        auto* address = reinterpret_cast<IMAGE_THUNK_DATA*>(base + desc->FirstThunk);
        for (; lookup->u1.AddressOfData; ++lookup, ++address)
        {
            bool match = false;
            if (IMAGE_SNAP_BY_ORDINAL(lookup->u1.Ordinal))
                match = ordinal && IMAGE_ORDINAL(lookup->u1.Ordinal) == ordinal;
            else if (name)
                match = std::strcmp(reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(base + lookup->u1.AddressOfData)->Name, name) == 0;
            if (!match) continue;
            void* current = reinterpret_cast<void*>(address->u1.Function);
            if (current == replacement) { patched = true; continue; }
            if (original && !*original) *original = current;
            DWORD protection = 0;
            if (!VirtualProtect(&address->u1.Function, sizeof(address->u1.Function), PAGE_READWRITE, &protection)) continue;
            address->u1.Function = reinterpret_cast<ULONG_PTR>(replacement);
            VirtualProtect(&address->u1.Function, sizeof(address->u1.Function), protection, &protection);
            patched = true;
        }
    }
    return patched;
}

// ---------------------------------------------------------------------------
// Server: when one window closes, Windows answers the server's next packets to it with
// "port unreachable", which a UDP socket reports on its next receive (WSAECONNRESET).
// CryNetwork then sometimes dropped another window too (test27, 1 in 15). Turn that
// report off on each socket the network layer reads from (SIO_UDP_CONNRESET).
using RecvFromFn = int(WINAPI*)(UINT_PTR, char*, int, int, void*, int*);
using WSARecvFromFn = int(WINAPI*)(UINT_PTR, void*, DWORD, DWORD*, DWORD*, void*, int*, void*, void*);
using WSAIoctlFn = int(WINAPI*)(UINT_PTR, DWORD, void*, DWORD, void*, DWORD, DWORD*, void*, void*);
RecvFromFn g_recvFrom = nullptr;
WSARecvFromFn g_wsaRecvFrom = nullptr;
UINT_PTR g_quietSockets[32] = {};

void QuietSocket(UINT_PTR socket)
{
    for (UINT_PTR known : g_quietSockets)
        if (known == socket) return;
    static WSAIoctlFn ioctl = reinterpret_cast<WSAIoctlFn>(GetProcAddress(GetModuleHandleA("ws2_32.dll"), "WSAIoctl"));
    if (!ioctl) return;
    BOOL report = FALSE;
    DWORD bytes = 0;
    const DWORD SioUdpConnReset = 0x9800000C;   // _WSAIOW(IOC_VENDOR, 12)
    const int result = ioctl(socket, SioUdpConnReset, &report, sizeof(report), nullptr, 0, &bytes, nullptr, nullptr);
    for (UINT_PTR& slot : g_quietSockets)
        if (!slot) { slot = socket; break; }
    CryLogAlways("[SplitScreen] UDP socket %llu: unreachable reports off (%d)", (unsigned long long)socket, result);
}

int WINAPI SplitRecvFrom(UINT_PTR socket, char* buffer, int length, int flags, void* from, int* fromLength)
{
    QuietSocket(socket);
    return g_recvFrom(socket, buffer, length, flags, from, fromLength);
}

int WINAPI SplitWSARecvFrom(UINT_PTR socket, void* buffers, DWORD count, DWORD* received, DWORD* flags, void* from, int* fromLength, void* overlapped, void* completion)
{
    QuietSocket(socket);
    return g_wsaRecvFrom(socket, buffers, count, received, flags, from, fromLength, overlapped, completion);
}

// A player's window only talks to the server on this PC. CryNetwork opens its sockets for all
// networks, which can bring up Windows Firewall's question; keep them on this PC.
struct SocketAddress { WORD family; WORD port; DWORD address; };   // sockaddr_in up to the address
using BindFn = int(WINAPI*)(UINT_PTR, const void*, int);
BindFn g_bind = nullptr;

int WINAPI SplitBind(UINT_PTR socket, const void* name, int length)
{
    char local[128];
    auto* address = reinterpret_cast<SocketAddress*>(local);
    if (!name || length < 16 || length > int(sizeof(local))) return g_bind(socket, name, length);
    std::memcpy(local, name, length);
    if (address->family == 2 && address->address == 0) address->address = 0x0100007F;   // AF_INET: 0.0.0.0 -> 127.0.0.1
    const int result = g_bind(socket, local, length);
    CryLogAlways("[SplitScreen] Socket on this PC only (%d)", result);
    return result;
}

void HookBind()
{
    HMODULE network = GetModuleHandleA("CryNetwork.dll");
    int hooked = 0;
    for (const char* ws : {"WS2_32.dll", "WSOCK32.dll"})
        hooked += PatchImport(network, ws, "bind", 2, reinterpret_cast<void*>(&SplitBind), reinterpret_cast<void**>(&g_bind)) ? 1 : 0;
    CryLogAlways("[SplitScreen] Bind hook %s", hooked ? "installed" : "NOT FOUND");
}

void HookUdp()
{
    HMODULE network = GetModuleHandleA("CryNetwork.dll");
    int hooked = 0;
    for (const char* ws : {"WS2_32.dll", "WSOCK32.dll"})
    {
        hooked += PatchImport(network, ws, "recvfrom", 17, reinterpret_cast<void*>(&SplitRecvFrom), reinterpret_cast<void**>(&g_recvFrom)) ? 1 : 0;
        hooked += PatchImport(network, ws, "WSARecvFrom", 0, reinterpret_cast<void*>(&SplitWSARecvFrom), reinterpret_cast<void**>(&g_wsaRecvFrom)) ? 1 : 0;
    }
    CryLogAlways("[SplitScreen] UDP hook %s", hooked ? "installed" : "NOT FOUND");
}

// ---------------------------------------------------------------------------
// Pads: the game sees this player's pad as pad 0 and no other pad.
struct PadState { DWORD packet; WORD buttons; BYTE lt, rt; SHORT lx, ly, rx, ry; };
using XInputGetStateFn = DWORD(WINAPI*)(DWORD, void*);
using XInputSetStateFn = DWORD(WINAPI*)(DWORD, void*);
using XInputGetCapabilitiesFn = DWORD(WINAPI*)(DWORD, DWORD, void*);
XInputGetStateFn g_getState = nullptr;
XInputSetStateFn g_setState = nullptr;
XInputGetCapabilitiesFn g_getCapabilities = nullptr;

// The pause menu has the pad: the game sees it at rest, so whatever was held is let go. Buttons
// still down when the menu closes (A on RESUME) reach the game only after they were released, each
// on its own: the trigger pressed while A is still down drives on at once.
bool g_padPaused = false;
WORD g_padWaits = 0;                       // buttons still down since the menu closed
bool g_leftWaits = false, g_rightWaits = false;   // the same for the triggers
DWORD g_backSeen = 0;   // BACK was last down on the player's own pad
DWORD g_testBackAt = 0, g_testBackFor = 0;   // SplitScreen::TestHoldBack
DWORD g_testAimAt = 0, g_testAimFor = 0;     // SplitScreen::TestHoldAim
bool g_testAimSecond = false;
// In a scene that can be skipped B, START and BACK belong to the vote (TakeSkipPress).
const WORD kSkipButtons = 0x2000 | 0x0010 | 0x0020;
bool g_skipVote = false, g_skipPressed = false;
DWORD g_skipTakeUntil = 0, g_skipCountsFrom = 0;
bool SkipTakes() { return g_skipTakeUntil && int(g_skipTakeUntil - GetTickCount()) > 0; }
bool TestBackDown() { return g_testBackFor && int(GetTickCount() - g_testBackAt) >= 0 && GetTickCount() - g_testBackAt < g_testBackFor; }

// Asking for a pad that is not there is slow (Windows looks for the device each time), and several places ask every frame:
// with a flat battery the player's whole view would stutter until it is back. Gone for a second: four times a second is enough.
DWORD AskOwnPad(void* state)
{
    static int s_pad = -1;
    static DWORD s_goneSince = 0, s_asked = 0;
    const DWORD now = GetTickCount();
    if (s_pad != g_pad) { s_pad = g_pad; s_goneSince = 0; }
    if (s_goneSince && now - s_goneSince > 1000 && now - s_asked < 250) return ERROR_DEVICE_NOT_CONNECTED;
    s_asked = now;
    const DWORD result = g_getState(DWORD(g_pad), state);
    if (result == ERROR_SUCCESS) s_goneSince = 0;
    else if (!s_goneSince) s_goneSince = now ? now : 1;
    return result;
}

// The player's own pad as the rest of this file makes it: at rest in the pause menu, without the buttons of a vote.
DWORD ReadOwnPad(DWORD user, void* state)
{
    if (user != 0 || !g_getState) return ERROR_DEVICE_NOT_CONNECTED;
    if (g_pad < 0)
    {
        // Moved to another player: whatever was held on it is let go first, as below.
        if (!g_padGoneAt || GetTickCount() - g_padGoneAt > 500) return ERROR_DEVICE_NOT_CONNECTED;
        PadState rest = {};
        rest.packet = GetTickCount();
        *static_cast<PadState*>(state) = rest;
        return ERROR_SUCCESS;
    }
    // The engine keeps the last stick and buttons of a pad that goes away (flat battery, pulled
    // cable), so the player would run on. Hand it a pad at rest for a moment first.
    static PadState s_last = {};
    static DWORD s_lostAt = 0;
    static bool s_present = false;
    const DWORD result = AskOwnPad(state);
    if (result == ERROR_SUCCESS)
    {
        // X (use) leaves a trace: whether a press reached this window at all.
        static DWORD s_loggedAt = 0;
        PadState& read = *static_cast<PadState*>(state);
        if (g_padSwitched)
        {
            // A pad that came from another view: its buttons count here once they were let go.
            g_padSwitched = false;
            s_last = read;
            g_padWaits = read.buttons;
            g_leftWaits = read.lt >= 30;
            g_rightWaits = read.rt >= 30;
        }
        if (TestBackDown())
        {
            read.buttons |= 0x0020;
            read.packet = GetTickCount();
        }
        if (g_testAimFor && GetTickCount() - g_testAimAt < g_testAimFor)
        {
            // Up to test176 LT: on the standard layout that is the suit menu, no vehicle's second weapon ever got a press.
            const int second = SplitControls::Own().slots[SplitPads::F_VAim].button;
            if (!g_testAimSecond) { read.rx = 32767; read.rt = 255; }
            else if (second == SplitPads::LT) read.lt = 255;
            else if (second == SplitPads::RT) read.rt = 255;
            else read.buttons |= SplitPads::Mask(second);
            read.ry = 0;
            read.packet = GetTickCount();
        }
        // The same for BACK, with how long it was held: the vote, the map and the pause menu share it.
        static DWORD s_backAt = 0;
        if (read.buttons & ~s_last.buttons & 0x0020)
        {
            s_backAt = GetTickCount();
            CryLogAlways("[SplitScreen] Pad %d: BACK pressed", g_pad);
        }
        else if (s_last.buttons & ~read.buttons & 0x0020)
            CryLogAlways("[SplitScreen] Pad %d: BACK released after %.1f s", g_pad, (GetTickCount() - s_backAt) / 1000.0f);
        if ((read.buttons & ~s_last.buttons & 0x4000) && GetTickCount() - s_loggedAt > 1000)
        {
            s_loggedAt = GetTickCount();
            CryLogAlways("[SplitScreen] Pad %d: X pressed", g_pad);
        }
        if (SkipTakes())
        {
            if ((read.buttons & ~s_last.buttons & kSkipButtons) && g_skipVote && int(GetTickCount() - g_skipCountsFrom) >= 0) g_skipPressed = true;
            g_padWaits |= read.buttons & kSkipButtons;
        }
        s_last = read;
        if (read.buttons & 0x0020) { const DWORD tick = GetTickCount(); g_backSeen = tick ? tick : 1; }
        s_present = true;
        s_lostAt = 0;
        if (g_padPaused)
        {
            g_padWaits = read.buttons;
            g_leftWaits = read.lt >= 30;
            g_rightWaits = read.rt >= 30;
            PadState rest = {};
            rest.packet = GetTickCount();
            *static_cast<PadState*>(state) = rest;
            return result;
        }
        g_padWaits &= read.buttons;
        g_leftWaits = g_leftWaits && read.lt >= 30;
        g_rightWaits = g_rightWaits && read.rt >= 30;
        if (g_padWaits || g_leftWaits || g_rightWaits)
        {
            PadState& handed = *static_cast<PadState*>(state);
            handed.packet = GetTickCount();
            handed.buttons &= ~g_padWaits;
            if (g_leftWaits) handed.lt = 0;
            if (g_rightWaits) handed.rt = 0;
        }
        return result;
    }
    if (!s_present) return result;
    const DWORD now = GetTickCount();
    if (!s_lostAt)
    {
        s_lostAt = now ? now : 1;
        CryLogAlways("[SplitScreen] Pad %d disconnected: input released", g_pad);
    }
    if (now - s_lostAt > 500) { s_present = false; return result; }
    PadState rest = {};
    rest.packet = s_last.packet + 1 + (now - s_lostAt);
    *static_cast<PadState*>(state) = rest;
    return ERROR_SUCCESS;
}

// What the game gets: the last step puts the player's own buttons in the place of the game's (SplitControls.cpp).
DWORD WINAPI SplitXInputGetState(DWORD user, void* state)
{
    const SplitCost::Scope cost(SplitCost::P_Pad);
    if (g_padSwitched || g_padPaused || g_pad < 0) SplitControls::RestPad();
    const DWORD result = ReadOwnPad(user, state);
    if (result != ERROR_SUCCESS) { SplitControls::RestPad(); return result; }
    if (g_padPaused || g_pad < 0) return result;
    PadState& read = *static_cast<PadState*>(state);
    SplitPads::Raw pad;
    pad.buttons = read.buttons; pad.lt = read.lt; pad.rt = read.rt;
    pad.lx = read.lx; pad.ly = read.ly; pad.rx = read.rx; pad.ry = read.ry;
    SplitControls::MapPad(pad);
    if (pad.buttons != read.buttons || pad.lt != read.lt || pad.rt != read.rt || pad.lx != read.lx || pad.ly != read.ly || pad.rx != read.rx || pad.ry != read.ry)
    {
        read.buttons = pad.buttons; read.lt = pad.lt; read.rt = pad.rt;
        read.lx = pad.lx; read.ly = pad.ly; read.rx = pad.rx; read.ry = pad.ry;
    }
    // A tap ends by itself, without a change of the pad: the game may go by the packet's number.
    if (!SplitControls::Own().Plain()) read.packet = GetTickCount();
    return result;
}

// Vibration. A motor runs until somebody sets it to 0, so the last word is ours: what the game asked for is kept, and the pad
// gets it only while its player really plays (UpdateMotors). The longest effect of the game lasts a few seconds: the same
// strength for longer than kMotorsMost is a stop that got lost.
const DWORD kMotorsMost = 8000;
WORD g_motorsAsked[2] = {}, g_motorsSent[2] = {};
DWORD g_motorsSince = 0;
bool g_motorsSure = false;                 // the pad really has g_motorsSent
const char* g_motorsQuiet = "start";       // why it has to be still, or null

DWORD SendMotors(bool always)
{
    if (g_pad < 0 || !g_setState) return ERROR_DEVICE_NOT_CONNECTED;
    const bool still = g_motorsQuiet || g_padPaused || GetTickCount() - g_motorsSince > kMotorsMost;
    const unsigned percent = still ? 0 : SplitControls::Vibration();
    WORD motors[2] = {WORD(g_motorsAsked[0] * percent / 100), WORD(g_motorsAsked[1] * percent / 100)};
    const bool same = g_motorsSure && motors[0] == g_motorsSent[0] && motors[1] == g_motorsSent[1];
    // 0 again is not sent: it would cut off the short try on the CONTROLS page.
    if (same && (!always || (!motors[0] && !motors[1]))) return ERROR_SUCCESS;
    const DWORD result = g_setState(DWORD(g_pad), motors);
    g_motorsSent[0] = motors[0];
    g_motorsSent[1] = motors[1];
    g_motorsSure = true;
    return result;
}

DWORD WINAPI SplitXInputSetState(DWORD user, void* vibration)
{
    if (user != 0 || g_pad < 0 || !g_setState || !vibration) return ERROR_DEVICE_NOT_CONNECTED;
    const WORD* motors = static_cast<const WORD*>(vibration);
    if (motors[0] != g_motorsAsked[0] || motors[1] != g_motorsAsked[1])
    {
        g_motorsAsked[0] = motors[0];
        g_motorsAsked[1] = motors[1];
        g_motorsSince = GetTickCount();
    }
    return SendMotors(true);
}

DWORD WINAPI SplitXInputGetCapabilities(DWORD user, DWORD flags, void* capabilities)
{
    if (user != 0 || g_pad < 0 || !g_getCapabilities) return ERROR_DEVICE_NOT_CONNECTED;
    return g_getCapabilities(DWORD(g_pad), flags, capabilities);
}

void HookPads()
{
    const char* modules[] = {"CryInput.dll", "CryAction.dll", "CrySystem.dll"};
    const char* xinputs[] = {"XINPUT1_3.dll", "XINPUT1_4.dll", "XINPUT9_1_0.dll"};
    int hooked = 0;
    for (const char* moduleName : modules)
    {
        HMODULE module = GetModuleHandleA(moduleName);
        for (const char* xinput : xinputs)
        {
            hooked += PatchImport(module, xinput, "XInputGetState", 2, reinterpret_cast<void*>(&SplitXInputGetState), reinterpret_cast<void**>(&g_getState)) ? 1 : 0;
            PatchImport(module, xinput, "XInputSetState", 3, reinterpret_cast<void*>(&SplitXInputSetState), reinterpret_cast<void**>(&g_setState));
            PatchImport(module, xinput, "XInputGetCapabilities", 4, reinterpret_cast<void*>(&SplitXInputGetCapabilities), reinterpret_cast<void**>(&g_getCapabilities));
        }
    }
    CryLogAlways("[SplitScreen] Pad hook %s: player %d reads pad %d", hooked ? "installed" : "NOT FOUND", g_player, g_pad);
}

// ---------------------------------------------------------------------------
// Focus: only one window can have the keyboard focus. A player without the
// keyboard is told their window is always the active one, so the engine keeps
// polling their pad, and their window never takes the focus or the cursor.
using HwndFn = HWND(WINAPI*)();
HwndFn g_getForeground = nullptr, g_getActive = nullptr, g_getFocus = nullptr;
using ClipCursorFn = BOOL(WINAPI*)(const RECT*);
using SetCursorPosFn = BOOL(WINAPI*)(int, int);
ClipCursorFn g_clipCursor = nullptr;
SetCursorPosFn g_setCursorPos = nullptr;

HWND WINAPI SplitGetForegroundWindow() { return g_window ? g_window : g_getForeground(); }
HWND WINAPI SplitGetActiveWindow() { return g_window ? g_window : g_getActive(); }
HWND WINAPI SplitGetFocus() { return g_window ? g_window : g_getFocus(); }
BOOL WINAPI SplitClipCursor(const RECT*) { return TRUE; }
BOOL WINAPI SplitSetCursorPos(int, int) { return TRUE; }

void HookFocus()
{
    g_getForeground = &GetForegroundWindow;
    g_getActive = &GetActiveWindow;
    g_getFocus = &GetFocus;
    g_clipCursor = &ClipCursor;
    g_setCursorPos = &SetCursorPos;
    const char* modules[] = {nullptr, "CrySystem.dll", "CryAction.dll", "CryInput.dll", "CryRenderD3D10.dll", "CryRenderD3D9.dll", "CrySoundSystem.dll", "Cry3DEngine.dll"};
    int hooked = 0;
    for (const char* moduleName : modules)
    {
        HMODULE module = moduleName ? GetModuleHandleA(moduleName) : GetModuleHandleA(nullptr);
        hooked += PatchImport(module, "USER32.dll", "GetForegroundWindow", 0, reinterpret_cast<void*>(&SplitGetForegroundWindow), nullptr) ? 1 : 0;
        hooked += PatchImport(module, "USER32.dll", "GetActiveWindow", 0, reinterpret_cast<void*>(&SplitGetActiveWindow), nullptr) ? 1 : 0;
        hooked += PatchImport(module, "USER32.dll", "GetFocus", 0, reinterpret_cast<void*>(&SplitGetFocus), nullptr) ? 1 : 0;
        PatchImport(module, "USER32.dll", "ClipCursor", 0, reinterpret_cast<void*>(&SplitClipCursor), nullptr);
        PatchImport(module, "USER32.dll", "SetCursorPos", 0, reinterpret_cast<void*>(&SplitSetCursorPos), nullptr);
    }
    CryLogAlways("[SplitScreen] Focus hook: %d imports", hooked);
}

// A window that was closed goes, also when the game is in the middle of loading or joining.
DWORD WINAPI CloseForSure(void*)
{
    Sleep(12000);
    TerminateProcess(GetCurrentProcess(), 0);
    return 0;
}
void CloseInAnyCase()
{
    static bool s_closing = false;
    if (s_closing) return;
    s_closing = true;
    if (HANDLE thread = CreateThread(nullptr, 0, &CloseForSure, nullptr, 0, nullptr)) CloseHandle(thread);
}

LRESULT CALLBACK SplitWindowProc(HWND window, UINT message, WPARAM wparam, LPARAM lparam)
{
    if (message == WM_SYSKEYDOWN && wparam == VK_F4)
    {
        CryLogAlways("[SplitScreen] Alt+F4");
        PostMessage(window, WM_CLOSE, 0, 0);
        return 0;
    }
    if (g_kbm && message != WM_CLOSE) return CallWindowProc(g_previousProc, window, message, wparam, lparam);
    switch (message)
    {
    case WM_ACTIVATE:
        if (LOWORD(wparam) == WA_INACTIVE) return 0;
        break;
    case WM_ACTIVATEAPP:
        if (!wparam) return 0;
        break;
    case WM_KILLFOCUS:
        return 0;
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_CLOSE:
        SplitScreen::OnClosing();
        CloseInAnyCase();
        // Say goodbye: without it the server keeps this player for its 30 s timeout.
        if (gEnv->pConsole && g_pGame && g_pGame->GetIGameFramework()->GetClientChannel())
        {
            CryLogAlways("[SplitScreen] Window closed: disconnecting");
            gEnv->pConsole->ExecuteString("disconnect");
            Sleep(200);   // the network thread sends it
        }
        break;
    }
    return CallWindowProc(g_previousProc, window, message, wparam, lparam);
}

void SubclassWindow()
{
    if (g_previousProc || !g_window) return;
    g_previousProc = reinterpret_cast<WNDPROC>(SetWindowLongPtr(g_window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&SplitWindowProc)));
    // The keyboard player's window keeps real focus handling (only WM_CLOSE is ours).
    if (g_kbm) return;
    // This window may have lost the focus to a later player's window before
    // the hook was in place; tell the engine it is active again.
    CallWindowProc(g_previousProc, g_window, WM_ACTIVATEAPP, TRUE, 0);
    CallWindowProc(g_previousProc, g_window, WM_ACTIVATE, WA_ACTIVE, 0);
    CallWindowProc(g_previousProc, g_window, WM_SETFOCUS, 0, 0);
    CryLogAlways("[SplitScreen] Window kept active without keyboard focus");
}

void ApplyDevices()
{
    if (g_devicesApplied || !gEnv->pInput) return;
    g_devicesApplied = true;
    if (!g_kbm)
    {
        gEnv->pInput->EnableDevice(eDI_Keyboard, false);
        gEnv->pInput->EnableDevice(eDI_Mouse, false);
    }
    if (g_pad < 0) gEnv->pInput->EnableDevice(eDI_XI, false);
    if (g_mute && gEnv->pSoundSystem) gEnv->pSoundSystem->Mute(true);
    // The cutscene bars are a 16:9 Flash movie and only cover the middle of a
    // wide split-screen view; split-screen shows cutscenes without bars.
    if (ICVar* bars = gEnv->pConsole->GetCVar("hud_panoramicHeight")) bars->Set(0);
    // The mod draws its own teammate tags: hide the engine's small multiplayer name labels.
    for (const char* name : { "hud_mpNamesFarDistance", "hud_mpNamesNearDistance" })
        if (ICVar* tags = gEnv->pConsole->GetCVar(name)) tags->Set(0);
    CryLogAlways("[SplitScreen] Devices: keyboard+mouse=%d pad=%d mute=%d", g_kbm ? 1 : 0, g_pad, g_mute ? 1 : 0);
}

// Every window tells the others on the PC how it stands with scenes, as a property of the window: a scene
// covers the monitor only when all players on it have one, and nobody rises above it before it is over.
enum { Scene_Unknown = 1, Scene_Playing = 2, Scene_On = 3, Scene_StateMask = 3, Scene_Covers = 4 };   // the player number above that
const char* const kSceneProp = "CrysisSplitScene";
const char* const kSceneTimeProp = "CrysisSplitSceneTime";

struct SceneSearch
{
    HMONITOR monitor;
    char name[128];
    HWND cover = nullptr;   // the window that covers the monitor
    int playing = 0;        // a player there who is not in a scene
};

BOOL CALLBACK FindScenes(HWND window, LPARAM param)
{
    SceneSearch& search = *reinterpret_cast<SceneSearch*>(param);
    char name[128] = {};
    if (window == g_window || !IsWindowVisible(window) || !GetClassNameA(window, name, sizeof(name)) || strcmp(name, search.name) != 0 ||
        MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST) != search.monitor) return TRUE;
    const unsigned value = unsigned(reinterpret_cast<UINT_PTR>(GetPropA(window, kSceneProp)));
    if (!value) return TRUE;
    // A window that stopped answering (loading, or hanging) has no say.
    const DWORD age = GetTickCount() - DWORD(reinterpret_cast<UINT_PTR>(GetPropA(window, kSceneTimeProp)));
    if ((value & Scene_Covers) && age < 8000) search.cover = window;
    if ((value & Scene_StateMask) == Scene_Playing && age < 3000) search.playing = int(value >> 4);
    return TRUE;
}

SceneSearch LookForScenes()
{
    SceneSearch search;
    search.monitor = MonitorFromRect(&g_rect, MONITOR_DEFAULTTONEAREST);
    if (GetClassNameA(g_window, search.name, sizeof(search.name))) EnumWindows(&FindScenes, reinterpret_cast<LPARAM>(&search));
    return search;
}

string PlayerFile(const char* file)
{
    const string folder = SplitScreen::DataFolder();
    string path;
    if (g_player && !folder.empty()) path.Format("%s\\Player%d\\%s", folder.c_str(), SplitScreen::Profile(), file);
    return path;
}

void LoadSettings()
{
    const string path = PlayerFile("pausemenu.cfg");
    FILE* file = path.empty() ? nullptr : fopen(path.c_str(), "r");
    if (!file) return;
    char key[64] = {};
    int value = 0, tags = -1, setup = -1;
    while (fscanf(file, "%63s %d", key, &value) == 2)
    {
        if (!strcmp(key, "look")) g_keptLook = value < 10 ? 10 : value > 100 ? 100 : value;
        else if (!strcmp(key, "invert")) g_keptInvert = value ? 1 : 0;
        else if (!strcmp(key, "tags")) tags = value ? 1 : 0;
        else if (!strcmp(key, "tagssetup")) setup = value ? 1 : 0;
    }
    fclose(file);
    if (tags >= 0 && setup == (g_tagsSetup ? 1 : 0)) g_tags = tags != 0;
}

// The profile brings its own look speed and invert at the start: the player's come after it, in every level.
void UpdateSettings(float now)
{
    static bool s_there = false;
    const bool there = g_pGame && !g_pGame->GetIGameFramework()->IsInLevelLoad() && g_pGame->GetIGameFramework()->GetClientActor();
    if (there && !s_there && g_keptLook >= 0 && g_keptInvert >= 0)
    {
        char value[16];
        sprintf_s(value, "%d", g_keptLook);
        if (ICVar* look = gEnv->pConsole->GetCVar("cl_controllersensitivity")) look->Set(value);
        if (g_pGameCVars) g_pGameCVars->cl_controllersensitivity = float(g_keptLook);
        if (ICVar* invert = gEnv->pConsole->GetCVar("cl_invertController")) invert->Set(g_keptInvert);
        CryLogAlways("[SplitScreen] Settings applied: look=%d invert=%d tags=%d", g_keptLook, g_keptInvert, g_tags ? 1 : 0);
    }
    s_there = there;
    if (g_keepAt >= 0 && now >= g_keepAt) { g_keepAt = -1; SplitScreen::KeepSettings(); }
}

// Every window of this PC has player 1's graphics (the owner's wish): player 1's window writes down what it has, the others
// follow within about 2 s, and what somebody changes in another window does not count. The launcher gives the levels at the start
// (MenuGraphics in Launcher.cs); antialiasing is kept in each player's own profile, so only this way brings it over.
// Not the size and place of the window.
const std::vector<string>& GraphicsNames()
{
    static std::vector<string> s_names;
    if (!s_names.empty()) return s_names;
    std::vector<const char*> groups(gEnv->pConsole->GetSortedVars(nullptr, 0, "sys_spec_"));
    groups.resize(gEnv->pConsole->GetSortedVars(groups.data(), groups.size(), "sys_spec_"));
    for (const char* group : groups)
        if (stricmp(group, "sys_spec_Full")) s_names.push_back(group);
    for (const char* name : { "r_FSAA", "r_FSAA_samples", "r_FSAA_quality", "r_VSync", "r_Gamma", "r_Brightness", "r_Contrast" })
        if (gEnv->pConsole->GetCVar(name)) s_names.push_back(name);
    return s_names;
}
void UpdateGraphics(float now)
{
    static float s_next = 0;
    if (now < s_next) return;
    s_next = now + 1;
    if (!g_pGame || g_pGame->GetIGameFramework()->IsInLevelLoad() || !g_pGame->GetIGameFramework()->GetClientActor()) return;
    const string folder = SplitScreen::DataFolder();
    if (folder.empty()) return;
    // Our tests only: "name value", as if it had been changed in this window's menu.
    if (SplitTest::Enabled())
    {
        const string path = PlayerFile("graphics-test.txt");
        char name[64] = {}, value[32] = {};
        bool read = false;
        if (FILE* file = fopen(path.c_str(), "r")) { read = fscanf(file, "%63s %31s", name, value) == 2; fclose(file); }
        ICVar* var = read ? gEnv->pConsole->GetCVar(name) : nullptr;
        if (var)
        {
            DeleteFileA(path.c_str());
            var->Set(value);
            CryLogAlways("[SplitTest] GRAPHICS changed here: %s %s", name, var->GetString());
        }
    }
    const string path = folder + "\\Player1\\graphics.cfg";
    if (SplitScreen::Profile() == 1)
    {
        string text;
        for (const string& name : GraphicsNames())
            if (ICVar* var = gEnv->pConsole->GetCVar(name.c_str())) text += name + " " + var->GetString() + "\n";
        // Written once it has stood still for a second: the menu changes several at once.
        static string s_before, s_written;
        if (text == s_before && text != s_written && SplitScreen::SaveText(path, text)) s_written = text;
        s_before = text;
    }
    else
    {
        struct Level { string name, wanted, got; };   // got: what the engine made of it, so that a value it refuses is not set for ever
        static std::vector<Level> s_levels;
        static FILETIME s_time = {};
        WIN32_FILE_ATTRIBUTE_DATA info = {};
        if (GetFileAttributesExA(path.c_str(), GetFileExInfoStandard, &info) && CompareFileTime(&info.ftLastWriteTime, &s_time))
            if (FILE* file = fopen(path.c_str(), "r"))
            {
                s_time = info.ftLastWriteTime;
                std::vector<Level> levels;
                char name[64], value[32];
                while (fscanf(file, "%63s %31s", name, value) == 2)
                {
                    Level level;
                    level.name = name;
                    level.wanted = value;
                    for (const string& known : GraphicsNames())
                        // Level 0 = mixed by hand; that is no level to pass on.
                        if (known == level.name && (strncmp(name, "sys_spec_", 9) || atoi(value) > 0)) { levels.push_back(level); break; }
                }
                fclose(file);
                s_levels = levels;
            }
        for (Level& level : s_levels)
        {
            ICVar* var = gEnv->pConsole->GetCVar(level.name.c_str());
            if (!var) continue;
            const string is = var->GetString();
            if (is == level.wanted || (!level.got.empty() && is == level.got)) continue;
            var->Set(level.wanted.c_str());
            level.got = var->GetString();
            CryLogAlways("[SplitScreen] Graphics as player 1 has them: %s %s -> %s", level.name.c_str(), is.c_str(), level.got.c_str());
        }
    }
    if (SplitTest::Enabled())
    {
        static string s_logged;
        string all;
        for (const string& name : GraphicsNames())
            if (ICVar* var = gEnv->pConsole->GetCVar(name.c_str())) all += " " + name + "=" + var->GetString();
        if (all != s_logged) CryLogAlways("[SplitTest] GRAPHICS now%s", all.c_str());
        s_logged = all;
    }
}

// The launcher's places are real pixels. Windows gives a program other numbers once the display scaling
// changes under it (often together with the resolution), unless the thread asks for the real ones.
struct RealPixels
{
    typedef HANDLE (WINAPI *SetContext)(HANDLE);
    static SetContext Function()
    {
        static const SetContext s_set = reinterpret_cast<SetContext>(GetProcAddress(GetModuleHandleA("user32.dll"), "SetThreadDpiAwarenessContext"));   // Windows 10 1607
        return s_set;
    }
    HANDLE before;
    RealPixels() : before(Function() ? Function()(reinterpret_cast<HANDLE>(INT_PTR(-3))) : nullptr) {}   // per monitor
    ~RealPixels() { if (before) Function()(before); }
};

// Is a visible window above this one that lies over it? Our own order must not be set again and again without
// need: every change makes Windows put the whole picture together anew.
bool Overlapped()
{
    RECT own = {};
    GetWindowRect(g_window, &own);
    for (HWND above = GetWindow(g_window, GW_HWNDPREV); above; above = GetWindow(above, GW_HWNDPREV))
    {
        RECT rect = {}, both;
        if (IsWindowVisible(above) && GetWindowRect(above, &rect) && IntersectRect(&both, &rect, &own)) return true;
    }
    return false;
}

// Behind a scene a window shows nothing at all, so that it cannot shine through whatever happens to the order.
void ShowNothing(bool nothing)
{
    static bool s_nothing = false;
    if (nothing == s_nothing) return;
    s_nothing = nothing;
    // Windows owns the region from here on.
    SetWindowRgn(g_window, nothing ? CreateRectRgn(0, 0, 0, 0) : nullptr, TRUE);
}

// Windows can refuse the place on top to a program that is not in front. Ask again as part of the program that is,
// and the second time come to the front as a click would do. That takes the keyboard from its player for a moment:
// three times at most, then only the plain way until it has been on top for a while.
void ForceTopmost()
{
    static int s_tries = 0, s_hard = 0;
    static DWORD s_last = 0;
    if (GetTickCount() - s_last > 60000) s_hard = 0;
    s_last = GetTickCount();
    const UINT keep = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER;
    auto onTop = [] { return (GetWindowLongPtr(g_window, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0; };
    HWND front = g_getForeground ? g_getForeground() : GetForegroundWindow();
    const DWORD own = GetCurrentThreadId(), other = front ? GetWindowThreadProcessId(front, nullptr) : 0;
    const bool joined = other && other != own && !IsHungAppWindow(front) && AttachThreadInput(own, other, TRUE);
    SetWindowPos(g_window, HWND_NOTOPMOST, 0, 0, 0, 0, keep);
    SetWindowPos(g_window, HWND_TOPMOST, 0, 0, 0, 0, keep);
    if (!onTop() && !g_behind && s_hard++ < 3)
    {
        keybd_event(VK_MENU, 0, 0, 0);
        keybd_event(VK_MENU, 0, KEYEVENTF_KEYUP, 0);
        SetForegroundWindow(g_window);
        SetWindowPos(g_window, HWND_TOPMOST, 0, 0, 0, 0, keep & ~SWP_NOACTIVATE);
    }
    if (joined) AttachThreadInput(own, other, FALSE);
    if (s_tries++ < 20) CryLogAlways("[SplitScreen] Window was not on top: asked again, now %s", onTop() ? "on top" : "STILL NOT");
}

// Once a second in play: is this player's view what one sees at its place? Another program's window over it goes to the log.
void CheckSeen(float now)
{
    static float s_next = 0;
    static int s_logged = 0;
    static HWND s_over = nullptr;
    if (now < s_next || g_behind || g_covering || s_logged >= 40) return;
    s_next = now + 1;
    RECT own = {};
    if (!GetWindowRect(g_window, &own)) return;
    HWND over = WindowFromPoint({(own.left + own.right) / 2, (own.top + own.bottom) / 2});
    if (over == g_window || over == s_over) { if (over == g_window) s_over = nullptr; return; }
    s_over = over;
    ++s_logged;
    char name[128] = {};
    if (over) GetClassNameA(over, name, sizeof(name));
    CryLogAlways("[SplitScreen] This view is covered by %s (player %d); topmost %d", name, over ? int(reinterpret_cast<UINT_PTR>(GetPropA(over, "CrysisSplitScene")) >> 4) : 0,
        GetWindowLongPtr(g_window, GWL_EXSTYLE) & WS_EX_TOPMOST ? 1 : 0);
}

void ApplyWindow()
{
    if (!g_hasRect || !g_window) return;
    const RealPixels pixels;
    const LONG_PTR style = GetWindowLongPtr(g_window, GWL_STYLE);
    const LONG_PTR wanted = (style & ~(WS_OVERLAPPEDWINDOW | WS_DLGFRAME | WS_BORDER)) | WS_POPUP | WS_VISIBLE;
    LONG_PTR exStyle = GetWindowLongPtr(g_window, GWL_EXSTYLE);
    LONG_PTR wantedEx = exStyle & ~(WS_EX_WINDOWEDGE | WS_EX_CLIENTEDGE | WS_EX_DLGMODALFRAME);
    if (!g_kbm) wantedEx |= WS_EX_NOACTIVATE;
    const RECT& rect = g_covering ? g_cinema : g_rect;
    RECT current = {};
    GetWindowRect(g_window, &current);
    const bool moved = current.left != rect.left || current.top != rect.top || current.right != rect.right || current.bottom != rect.bottom;
    // During a cutscene the other windows on the monitor show nothing at all (ShowNothing), so their order does
    // not matter: it is left alone. They stay topmost, which a window without the keyboard focus cannot get
    // back afterwards. Placing them behind the covering window could cost them that: Windows takes it away
    // from a window that is put behind one that is not topmost at that moment (its size is just changing).
    if (g_behind && !moved && (exStyle & WS_EX_TOPMOST)) return;
    // Above the taskbar, like a fullscreen game.
    const bool topmost = (exStyle & WS_EX_TOPMOST) != 0;
    if (style == wanted && (exStyle | WS_EX_TOPMOST) == (wantedEx | WS_EX_TOPMOST) && topmost && !moved)
    {
        // The taskbar is topmost too and comes back above us when another
        // window is activated; stay at the top of the topmost band.
        if (Overlapped()) SetWindowPos(g_window, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
        return;
    }
    SetWindowLongPtr(g_window, GWL_STYLE, wanted);
    SetWindowLongPtr(g_window, GWL_EXSTYLE, wantedEx);
    SetWindowPos(g_window, HWND_TOPMOST, rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top,
        SWP_NOACTIVATE | SWP_FRAMECHANGED | SWP_SHOWWINDOW);
    CryLogAlways("[SplitScreen] Window placed at %ld,%ld %ldx%ld", rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top);
    if (!(GetWindowLongPtr(g_window, GWL_EXSTYLE) & WS_EX_TOPMOST)) ForceTopmost();
}
}

// ---------------------------------------------------------------------------
// The team as the launcher has it (session.cfg): players drop in and out, pads change hands and
// the views move, all while the game runs.
namespace
{
SplitScreen::Team g_team;
string g_notice;
float g_noticeAt = -100;

string DataFile(const char* file)
{
    const string folder = SplitScreen::DataFolder();
    return folder.empty() ? folder : folder + "\\" + file;
}

void ShowNotice(const string& text)
{
    g_notice = text;
    g_noticeAt = gEnv->pTimer ? SplitScreen::Seconds() : 0;
    CryLogAlways("[SplitScreen] Notice: %s", text.c_str());
}

// Half a file (the launcher is writing it) or one of another session is not read: false.
bool ReadTeamFile(SplitScreen::Team& team, RECT (&cinema)[4])
{
    static string s_path;
    if (s_path.empty()) s_path = DataFile("session.cfg");
    FILE* file = s_path.empty() ? nullptr : fopen(s_path.c_str(), "r");
    if (!file) return false;
    char line[256];
    int session = 0, end = -1;
    while (fgets(line, sizeof(line), file))
    {
        char key[32] = {};
        int v[10] = {};
        const int count = sscanf(line, "%31s %d %d %d %d %d %d %d %d %d %d", key, &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7], &v[8], &v[9]) - 1;
        if (count < 1) continue;
        if (!strcmp(key, "session")) session = v[0];
        else if (!strcmp(key, "seq")) team.seq = v[0];
        else if (!strcmp(key, "keyboard")) team.keyboard = v[0];
        else if (!strcmp(key, "layout")) team.layout = v[0];
        else if (!strcmp(key, "joining")) team.joining = v[0];
        else if (!strcmp(key, "sound")) team.sound = v[0];
        else if (!strcmp(key, "online")) team.online = v[0];
        else if (!strcmp(key, "begin")) team.begin = v[0] != 0;
        else if (!strcmp(key, "remote")) team.remote = unsigned(v[0]);
        else if (!strcmp(key, "connected")) team.connected = unsigned(v[0]);
        else if (!strcmp(key, "end")) end = v[0];
        else if (key[0] == 'p' && key[1] >= '1' && key[1] <= '4' && !key[2] && count == 10)
        {
            SplitScreen::TeamPlayer& player = team.players[key[1] - '1'];
            player.in = v[0] != 0;
            player.pad = v[1] >= 0 && v[1] < 4 ? v[1] : -1;
            player.x = v[2]; player.y = v[3]; player.w = v[4]; player.h = v[5];
            cinema[key[1] - '1'] = {v[6], v[7], v[6] + v[8], v[7] + v[9]};
        }
    }
    fclose(file);
    return session == g_session && team.seq > 0 && end == team.seq;
}

// The size the game draws at: this player's part of the screen, or the whole monitor in a scene.
void SetViewSize()
{
    const RECT& rect = g_covering ? g_cinema : g_rect;
    if (ICVar* width = gEnv->pConsole->GetCVar("r_Width"))
        if (width->GetIVal() != int(rect.right - rect.left)) width->Set(int(rect.right - rect.left));
    if (ICVar* height = gEnv->pConsole->GetCVar("r_Height"))
        if (height->GetIVal() != int(rect.bottom - rect.top)) height->Set(int(rect.bottom - rect.top));
}

// Ten times a second: does this window cover the monitor, or wait behind one that does?
void UpdateCover(float now)
{
    static float s_next = 0;
    if (!g_hasRect || !g_window || !g_pGame) return;
    const RealPixels pixels;
    if (now < g_settleUntil) ApplyWindow();
    if (now < s_next) return;
    s_next = now + 0.1f;
    IGameFramework* framework = g_pGame->GetIGameFramework();
    IActor* local = framework->GetClientActor();
    const bool loading = framework->IsInLevelLoad() || SplitScreen::LobbyWaiting() || !local;
    const SceneSearch others = LookForScenes();
    // Somebody whose scene ends first waits up to 1.5 s for the others. A player who really plays on
    // gets the view back, and it stays that way for a while instead of going to and fro.
    static float s_playing = -1, s_notBefore = 0;
    if (!others.playing) s_playing = -1;
    else if (s_playing < 0) s_playing = now;
    const bool blocked = others.playing && (!g_covering || now - s_playing > 1.5f);
    if (blocked && g_covering) s_notBefore = now + 5;
    // No new size while the level loads: the renderer could take it badly.
    const bool cover = framework->IsInLevelLoad() ? g_covering : g_hasCinema && g_cinemaOn && !blocked && !others.cover && now >= s_notBefore;
    HWND behind = cover ? nullptr : others.cover;
    // The covering window may be loading the next chapter and silent, like this one.
    if (!behind && loading && g_behind && !cover && IsWindow(g_behind) &&
        (reinterpret_cast<UINT_PTR>(GetPropA(g_behind, kSceneProp)) & Scene_Covers)) behind = g_behind;
    const unsigned state = g_cinemaOn ? Scene_On : loading || local->GetHealth() <= 0 ? Scene_Unknown : Scene_Playing;
    const bool changed = cover != g_covering, moved = behind != g_behind;
    g_covering = cover;
    g_behind = behind;
    SetPropA(g_window, kSceneProp, reinterpret_cast<HANDLE>(UINT_PTR(state | (cover ? Scene_Covers : 0) | unsigned(g_player) << 4)));
    SetPropA(g_window, kSceneTimeProp, reinterpret_cast<HANDLE>(UINT_PTR(GetTickCount())));
    if (changed)
    {
        SetViewSize();
        g_settleUntil = now + 1;
        CryLogAlways("[SplitScreen] Scene %s the monitor", cover ? "covers" : "no longer covers");
    }
    if (g_behind) ShowNothing(true);   // before its place changes, and shown again after
    if (changed || moved) ApplyWindow();
    ShowNothing(g_behind != nullptr);
    // Whatever lies over a scene goes to the log, with its place on the monitor.
    static int s_logged = 0;
    static HWND s_over = nullptr;
    for (int i = 0; cover && !changed && i < 4 && s_logged < 40; ++i)
    {
        const LONG w = g_cinema.right - g_cinema.left, h = g_cinema.bottom - g_cinema.top;
        const POINT at = {g_cinema.left + w * (i % 2 ? 3 : 1) / 4, g_cinema.top + h * (i / 2 ? 3 : 1) / 4};
        HWND over = WindowFromPoint(at);
        if (over == g_window) { if (i == 3) s_over = nullptr; continue; }
        if (over == s_over) break;
        s_over = over;
        ++s_logged;
        char name[128] = {};
        RECT rect = {};
        if (over) { GetClassNameA(over, name, sizeof(name)); GetWindowRect(over, &rect); }
        CryLogAlways("[SplitScreen] Over the scene at %ld,%ld: %s player=%d rect=%ld,%ld,%ld,%ld", at.x, at.y, name,
            int(reinterpret_cast<UINT_PTR>(GetPropA(over, kSceneProp)) >> 4), rect.left, rect.top, rect.right, rect.bottom);
        break;
    }
    static int s_waits = 0;
    const int waits = g_hasCinema && g_cinemaOn && !cover ? others.playing : 0;
    if (waits && waits != s_waits) CryLogAlways("[SplitScreen] Scene stays in this view: player %d is not in one", waits);
    s_waits = waits;
}

void SwitchPad(int pad)
{
    CryLogAlways("[SplitScreen] Player %d: pad %d -> %d", g_player, g_pad, pad);
    // It must not go on rumbling for the player it leaves.
    WORD still[2] = {};
    if (g_setState && g_pad >= 0) g_setState(DWORD(g_pad), still);
    g_motorsAsked[0] = g_motorsAsked[1] = 0;
    g_motorsSure = false;
    g_pad = pad;
    g_padSwitched = pad >= 0;
    g_padGoneAt = pad < 0 ? GetTickCount() | 1 : 0;
    g_backSeen = 0;
    if (pad >= 0 && gEnv->pInput) gEnv->pInput->EnableDevice(eDI_XI, true);
}

void UpdateTeam()
{
    static float s_next = 0;
    if (!g_session || !gEnv->pTimer || !gEnv->pConsole) return;
    const float now = SplitScreen::Seconds();
    if (now < s_next) return;
    s_next = now + 0.2f;
    // A new size while the level loads could hit the renderer at a bad moment: afterwards.
    if (g_player && g_pGame && g_pGame->GetIGameFramework()->IsInLevelLoad()) return;
    SplitScreen::Team team;
    RECT cinema[4] = {};
    if (!ReadTeamFile(team, cinema) || team.seq == g_team.seq) return;
    const SplitScreen::Team before = g_team;
    g_team = team;
    int players = 0;
    for (int p = 0; p < 4; ++p) players += team.players[p].in || (team.remote & (1u << p)) ? 1 : 0;
    if (g_autoStart > 0 && players > 0 && players != g_autoStart)
    {
        CryLogAlways("[SplitScreen] Team: %d players now (%d before)", players, g_autoStart);
        g_autoStart = players;
    }
    if (!g_player || g_player > 4) return;
    const SplitScreen::TeamPlayer& own = team.players[g_player - 1];
    if (own.in)
    {
        const RECT rect = {own.x, own.y, own.x + own.w, own.y + own.h};
        const RECT& scene = cinema[g_player - 1];
        if (own.w > 0 && own.h > 0 && (!EqualRect(&rect, &g_rect) || !EqualRect(&scene, &g_cinema)))
        {
            g_rect = rect;
            g_hasRect = true;
            g_cinema = scene;
            g_hasCinema = scene.right > scene.left;
            if (!g_hasCinema) g_covering = false;
            SetViewSize();
            ApplyWindow();
            g_settleUntil = now + 1;
            CryLogAlways("[SplitScreen] View now %ld,%ld %dx%d, scenes %s", rect.left, rect.top, own.w, own.h, g_hasCinema ? "cover the monitor" : "in it or behind");
        }
        if (own.pad != g_pad) SwitchPad(own.pad);
        if (gEnv->pSoundSystem && team.sound != before.sound)
        {
            const bool mute = team.sound > 0 && team.sound != g_player;
            if (mute != g_mute) gEnv->pSoundSystem->Mute(mute);
            g_mute = mute;
        }
    }
    if (!before.seq) return;   // the start of this window is no news
    string text;
    for (int p = 0; p < 4; ++p)
    {
        const SplitScreen::TeamPlayer& is = team.players[p];
        const SplitScreen::TeamPlayer& was = before.players[p];
        // Somebody on another PC (online co-op).
        const bool away = (team.remote & (1u << p)) != 0, wasAway = (before.remote & (1u << p)) != 0;
        // Who comes is announced here, and once more with their name when they are in the game (SetPlayers).
        if ((is.in || away) && !was.in && !wasAway) SplitScreen::Expect(p + 1);
        if (away != wasAway && !is.in && !was.in) { if (away) text.Format("PLAYER %d IS JOINING", p + 1); else text.Format("%s LEFT", SplitScreen::PlayerName(p + 1)); continue; }
        if (!is.in && was.in) text.Format("%s LEFT", SplitScreen::PlayerName(p + 1));
        else if (is.in && !was.in && !before.joining) text.Format("PLAYER %d IS JOINING", p + 1);
        else if (is.in && was.in && is.pad != was.pad && is.pad >= 0 && (text.empty() || p == g_player - 1))
            text.Format("PAD %d NOW PLAYS %s", is.pad + 1, SplitScreen::PlayerName(p + 1));
    }
    if (team.joining && team.joining != before.joining) text.Format("PLAYER %d IS JOINING", team.joining);
    if (text.empty())
        for (int pad = 0; pad < 4 && players < 4; ++pad)
        {
            bool taken = false;
            for (const SplitScreen::TeamPlayer& player : team.players) taken = taken || (player.in && player.pad == pad);
            if (!taken && (team.connected & ~before.connected & (1u << pad))) text.Format(SplitButtons::Hint("PAD %d CONNECTED: PRESS {START} TO JOIN"), pad + 1);
        }
    if (!text.empty()) ShowNotice(text);
}

// One line for the launcher, in this player's own folder.
bool WriteRequest(const string& text)
{
    const string path = PlayerFile("request.txt");
    FILE* file = path.empty() || !g_session ? nullptr : fopen(path.c_str(), "w");
    if (!file) return false;
    fprintf(file, "%s end\n", text.c_str());
    fclose(file);
    CryLogAlways("[SplitScreen] Asked the launcher: %s", text.c_str());
    return true;
}
}

int SplitScreen::Profile() { return g_profile > 0 ? g_profile : g_player; }
// Documents\My Games\Crysis SplitScreen. -split_data B: a second one beside it ("Crysis SplitScreen B"),
// for tests of online co-op with two launchers on one PC.
string SplitScreen::DataFolder()
{
    char documents[MAX_PATH] = {};
    if (FAILED(SHGetFolderPathA(nullptr, CSIDL_PERSONAL, nullptr, SHGFP_TYPE_CURRENT, documents))) return string();
    const string folder = string(documents) + "\\My Games\\Crysis SplitScreen";
    const char* other = Arg("split_data");
    return other && *other ? folder + " " + other : folder;
}
const SplitScreen::Team& SplitScreen::CurrentTeam() { return g_team; }
bool SplitScreen::RequestPads(const int (&pads)[4])
{
    string text = "pads";
    for (int pad : pads)
    {
        char value[8];
        sprintf_s(value, pad < 0 ? " x" : " %d", pad);
        text += value;
    }
    // What this window knew when it asked: the launcher refuses it if the pads have changed since.
    string seq;
    seq.Format(" seq %d", g_team.seq);
    return WriteRequest(text + seq);
}
bool SplitScreen::RequestLayout(int layout) { return WriteRequest(layout == 1 ? "layout Vertical" : "layout Horizontal"); }
bool SplitScreen::RequestBegin() { return WriteRequest("begin"); }
bool SplitScreen::MayBegin() { return !Flag("split_online") || g_team.begin; }
float SplitScreen::Notice(string& text)
{
    const float age = gEnv->pTimer ? SplitScreen::Seconds() - g_noticeAt : 100;
    if (age < 0 || age > 5 || g_notice.empty()) return 0;
    text = g_notice;
    return age > 4.5f ? (5 - age) * 2 : 1.0f;
}

void SplitScreen::Init()
{
    if (const char* session = Arg("split_session")) g_session = atoi(session);
    if (const char* players = Arg("split_players")) g_autoStart = atoi(players);
    if (const char* profile = Arg("split_profile")) g_profile = atoi(profile);
    if (g_autoStart > 0) HookUdp();
    if (gEnv->pSystem->IsDedicated()) return;
    const char* player = Arg("split_player");
    if (!player || atoi(player) <= 0) return;
    g_player = atoi(player);
    if (const char* pad = Arg("split_pad")) g_pad = atoi(pad);
    g_kbm = Flag("split_kbm");
    g_mute = Flag("split_mute");
    if (const char* subtitles = Arg("split_subtitles")) g_subtitles = atoi(subtitles);
    if (const char* tags = Arg("split_tags")) g_tags = g_tagsSetup = atoi(tags) != 0;
    LoadSettings();
    SplitButtons::Current() = ReadButtons(Profile());
    SplitControls::Init();
    if (g_player) { g_ownName = ReadName(Profile()); SplitLook::Load(); }
    if (const char* cinema = Arg("split_cinema"))
    {
        int x = 0, y = 0, w = 0, h = 0;
        if (sscanf(cinema + (*cinema == 'r'), "%d,%d,%d,%d", &x, &y, &w, &h) == 4 && w > 0 && h > 0)
        {
            g_cinema = {x, y, x + w, y + h};
            g_hasCinema = true;
        }
    }
    if (const char* rect = Arg("split_rect"))
    {
        int x = 0, y = 0, w = 0, h = 0;
        if (sscanf(rect + (*rect == 'r'), "%d,%d,%d,%d", &x, &y, &w, &h) == 4 && w > 0 && h > 0)
        {
            g_rect = {x, y, x + w, y + h};
            g_hasRect = true;
        }
    }
    CryLogAlways("[SplitScreen] Player %d: pad=%d keyboard+mouse=%d rect=%s", g_player, g_pad, g_kbm ? 1 : 0, g_hasRect ? "yes" : "no");
    HookPads();
    HookBind();
    if (!g_kbm) HookFocus();
    // While a level loads, Windows would put a "not responding" copy over this window, and that copy
    // takes the keys: Alt+F4 pressed then would be lost. Without it the key waits for the game.
    DisableProcessWindowsGhosting();
}

namespace
{
// Writes it down; false = could not be written. Chapters we do not know count as written.
bool KeepChapter(const char* name)
{
    static const char* const maps[][2] = { {"CoopIntro", "0"}, {"CoopIsland", "0"}, {"CoopVillage", "1"}, {"CoopRescue", "2"},
        {"CoopHarbor", "3"}, {"CoopTank", "4"}, {"CoopMine", "5"}, {"CoopCore", "6"}, {"CoopIce", "7"}, {"CoopSphere", "8"},
        {"CoopAscension", "9"}, {"CoopFleet", "10"} };
    const char* chapter = nullptr;
    for (const auto& map : maps)
        if (!stricmp(map[0], name)) chapter = map[1];
    if (!chapter) return true;
    const string folder = SplitScreen::DataFolder();
    if (folder.empty()) return true;
    SHCreateDirectoryExA(nullptr, folder.c_str(), nullptr);
    string text;
    text.Format("chapter %s\nlevel %s\n", chapter, name);
    const bool kept = SplitScreen::SaveText(folder + SaveFile("progress"), text);
    static bool s_failed = false;
    if (kept) CryLogAlways("[SplitScreen] Progress: chapter %s (%s)", chapter, name);
    else if (!s_failed) CryLogAlways("[SplitScreen] Progress: chapter %s could NOT be written, trying again", chapter);
    s_failed = !kept;
    return kept;
}

// Server: the chapter the team has reached, for the menu's CONTINUE (Documents\My Games\Crysis SplitScreen\progress.cfg).
// Checkpoints themselves live in the server's memory only; a chapter is where a new session can pick up.
void UpdateProgress()
{
    static float next = 0;
    static string written;
    if (!gEnv->bServer || g_autoStart <= 0 || !gEnv->pTimer) return;
    const float now = SplitScreen::Seconds();
    if (now < next) return;
    next = now + 5;
    ILevel* level = g_pGame->GetIGameFramework()->GetILevelSystem()->GetCurrentLevel();
    const char* name = level && level->GetLevelInfo() ? level->GetLevelInfo()->GetName() : nullptr;
    if (!name || written == name || g_pGame->GetIGameFramework()->IsInLevelLoad()) return;
    written = KeepChapter(name) ? name : "";   // again in five seconds
}

// between.txt is there while the server loads the next chapter. A window that waits then is no fault, however slow the PC is.
// The launcher takes it over to the PCs of the guests (Launcher.cs).
string g_loads;          // server: the level that is on its way
float g_loadsSince = 0;
void UpdateServerLoads()
{
    if (!gEnv->bServer || g_loads.empty() || !gEnv->pTimer) return;
    ILevel* level = g_pGame->GetIGameFramework()->GetILevelSystem()->GetCurrentLevel();
    const char* name = level && level->GetLevelInfo() ? level->GetLevelInfo()->GetName() : nullptr;
    const float since = SplitScreen::Seconds() - g_loadsSince;
    const bool there = name && !stricmp(name, g_loads.c_str()) && !g_pGame->GetIGameFramework()->IsInLevelLoad();
    if (!there && since < 600) return;
    CryLogAlways("[SplitScreen] The server %s %s after %.1f s", there ? "is in" : "does NOT get into", g_loads.c_str(), since);
    DeleteFileA((SplitScreen::DataFolder() + "\\between.txt").c_str());
    g_loads = "";
}

// Server test hook: lines written to Documents\My Games\Crysis SplitScreen\Server\commands.txt
// run in the hidden server's console (god mode, Lua teleports, killing enemies for test runs).
void UpdateServerCommands()
{
    static float next = 0;
    if (!gEnv->bServer || g_autoStart <= 0 || !gEnv->pTimer || !gEnv->pConsole) return;
    const float now = SplitScreen::Seconds();
    if (now < next) return;
    next = now + 1;
    const string folder = SplitScreen::DataFolder();
    if (folder.empty()) return;
    const string path = folder + "\\Server\\commands.txt";
    FILE* file = fopen(path.c_str(), "r");
    if (!file) return;
    char line[2048];
    std::vector<string> lines;
    while (fgets(line, sizeof(line), file))
    {
        string command = line;
        command.Trim();
        if (!command.empty()) lines.push_back(command);
    }
    fclose(file);
    DeleteFileA(path.c_str());
    for (const string& command : lines)
    {
        CryLogAlways("[SplitScreen] server command: %s", command.c_str());
        const SplitCost::Scope cost(SplitCost::P_Test);
        gEnv->pConsole->ExecuteString(command.c_str());
    }
}
}

namespace
{
int g_disconnectCause = -1;
bool g_exitNoted = false;
bool g_leaveChosen = false;   // LEAVE GAME in the pause menu

// One line in the player's own folder that tells the launcher how this window ended. A crash,
// a hang or a killed process leaves none, which is how the launcher knows them.
void NoteExit(const char* file, int cause, bool connected, bool toMenu)
{
    if (g_exitNoted || !g_player) return;
    g_exitNoted = true;
    const string path = PlayerFile(file);
    if (path.empty()) return;
    if (FILE* out = fopen(path.c_str(), "w"))
    {
        fprintf(out, "cause %d connected %d menu %d\n", cause, connected ? 1 : 0, toMenu ? 1 : 0);
        fclose(out);
    }
}

// Every frame: is there a reason for the pad to be still? In a scene, while down or dead, while a level loads, without a game.
void UpdateMotors()
{
    IGameFramework* framework = g_pGame ? g_pGame->GetIGameFramework() : nullptr;
    IActor* local = framework ? framework->GetClientActor() : nullptr;
    g_motorsQuiet = g_exitNoted || g_leaveChosen ? "leaving" : !framework || framework->IsInLevelLoad() ? "loading" : !local ? "no player" :
        g_cinemaOn || g_behind ? "scene" : local->GetHealth() <= 0 ? "dead" : CCoopRevive::Downed(local->GetEntityId()) ? "down" : nullptr;
    SendMotors(false);
    if (!SplitTest::Enabled()) return;
    // For the driver's group "rumble": once a second, how long the motors ran and what was asked for.
    static DWORD s_last = 0, s_logged = 0, s_on = 0;
    const DWORD now = GetTickCount();
    if (s_last && (g_motorsSent[0] || g_motorsSent[1])) s_on += now - s_last;
    s_last = now;
    if (now - s_logged < 1000) return;
    if (s_on || g_motorsAsked[0] || g_motorsAsked[1])
        CryLogAlways("[SplitTest] RUMBLE pad=%d on=%u ms of %u asked=%u,%u sent=%u,%u still=%s", g_pad, unsigned(s_on), unsigned(now - s_logged),
            g_motorsAsked[0], g_motorsAsked[1], g_motorsSent[0], g_motorsSent[1], g_motorsQuiet ? g_motorsQuiet : g_padPaused ? "pause" : "no");
    s_logged = now;
    s_on = 0;
}

// A split window that lost its game (server gone, connection dropped, "leave game") would sit in
// its part of the screen showing the main menu, which has nothing to offer there. It closes
// instead. Unless the player chose to leave, it asks the launcher to bring it back.
void UpdateLeave()
{
    static bool s_connected = false, s_leaving = false;
    static float s_since = -1;
    if (s_leaving || !gEnv->pTimer || !gEnv->pConsole || !g_pGame) return;
    IGameFramework* framework = g_pGame->GetIGameFramework();
    const float now = SplitScreen::Seconds();
    static bool s_disconnected = false;
    // Not in the middle of a level load: the wish waits until the level is there.
    if (g_leaveChosen && !s_disconnected && !framework->IsInLevelLoad())
    {
        s_disconnected = true;
        // Noted first: whatever happens on the way out, the player has left. The last one gets the main menu.
        NoteExit("left.txt", eDC_UserRequested, true, true);
        gEnv->pConsole->ExecuteString("disconnect");
        return;
    }
    if (framework->GetClientChannel()) { s_connected = true; s_since = -1; g_disconnectCause = -1; return; }
    if (framework->IsInLevelLoad()) { s_since = -1; return; }
    if (s_since < 0) { s_since = now; return; }
    const bool chosen = g_leaveChosen || g_disconnectCause == eDC_UserRequested || g_disconnectCause == eDC_Kicked;
    if (now - s_since < (chosen ? 1.0f : s_connected ? 6.0f : 90.0f)) return;
    s_leaving = true;
    NoteExit(chosen ? "left.txt" : "rejoin.txt", g_disconnectCause, s_connected, chosen);
    CryLogAlways("[SplitScreen] No game any more (cause %d, was connected %d): closing%s", g_disconnectCause, s_connected ? 1 : 0, chosen ? "" : ", asking to rejoin");
    // -split_testhang 1: hangs here; 2: hangs without the time limit, for the launcher to clear up.
    const char* hang = SplitTest::Enabled() ? Arg("split_testhang") : nullptr;
    if (!hang || atoi(hang) != 2) CloseInAnyCase();
    if (hang && atoi(hang) > 0) Sleep(INFINITE);
    gEnv->pConsole->ExecuteString("quit");
}

// Tests: every step of every connection, on the server and in the windows. A window that does not get into a chapter stops at one of them.
void LogSteps()
{
    if (!SplitTest::Enabled() || !g_pGame) return;
    IGameFramework* framework = g_pGame->GetIGameFramework();
    static std::map<int, std::vector<int>> s_known;
    for (int channel = 0; channel <= 32; ++channel)   // 0: a window's own, to the server
    {
        if (channel > 0 && !gEnv->bServer) break;
        INetChannel* net = channel ? framework->GetNetChannel(channel) : gEnv->bServer ? nullptr : framework->GetClientChannel();
        std::vector<int> now;
        if (net)
        {
            now.push_back(net->GetContextViewState());
            now.push_back(net->GetChannelConnectionState());
            now.push_back(net->GetContextViewStateDebugCode());
            now.push_back(net->IsInTransition() ? 1 : 0);
        }
        std::vector<int>& known = s_known[channel];
        if (now == known) continue;
        known = now;
        static int s_lines = 0;
        if (++s_lines > 3000) return;
        if (now.empty()) CryLogAlways("[SplitTest] STEP channel=%d gone at %.1f", channel, SplitScreen::Seconds());
        else CryLogAlways("[SplitTest] STEP channel=%d view=%d connection=%d code=%d (0x%08x) transition=%d loading=%d at %.1f", channel, now[0], now[1], now[2], unsigned(now[2]), now[3], framework->IsInLevelLoad() ? 1 : 0, SplitScreen::Seconds());
    }
}

// Tests: which variables of the engine change all the time. A synchronised one is sent to every window again each time.
struct BusyVars : IConsoleVarSink
{
    std::map<string, int> changes;
    std::map<string, string> values;
    bool OnBeforeVarChange(ICVar*, const char*) override { return true; }
    void OnAfterVarChange(ICVar* var) override
    {
        if (!var || GetCurrentThreadId() != thread) return;
        const string value = var->GetString();
        string& known = values[var->GetName()];
        if (value == known) return;
        known = value;
        ++changes[var->GetName()];
    }
    DWORD thread = 0;
};
BusyVars* g_busyVars = nullptr;

void LogBusyVars()
{
    if (!SplitTest::Enabled() || !gEnv->pConsole) return;
    static float s_next = 0;
    const float now = SplitScreen::Seconds();
    if (!g_busyVars)
    {
        g_busyVars = new BusyVars;
        g_busyVars->thread = GetCurrentThreadId();
        gEnv->pConsole->AddConsoleVarSink(g_busyVars);
        s_next = now + 10;
    }
    if (now < s_next) return;
    s_next = now + 10;
    for (const auto& entry : g_busyVars->changes)
        if (entry.second >= 4)
            if (ICVar* var = gEnv->pConsole->GetCVar(entry.first.c_str()))
                CryLogAlways("[SplitTest] BUSY %s changed %d times in 10 s, now %s, %s", entry.first.c_str(), entry.second, var->GetString(), var->GetFlags() & VF_NOT_NET_SYNCED ? "local" : "SENT TO ALL");
    g_busyVars->changes.clear();
}

// On test187 both windows of a guest stayed for ever between two chapters: still connected, the old chapter gone, the new one never
// begun (the engine had told them the new game rules and then nothing more). The connection lives, so nothing else notices. Such a
// window closes and asks to be brought back, and then joins the new chapter as somebody who comes back.
// Ten seconds (the owner's wish), but of standstill, not of waiting: a healthy window on a slow PC or line may need longer, and then
// its joining goes from step to step and objects arrive. What does not count: the server's loading, its own, a break of the line.
void UpdateBetween()
{
    static bool s_played = false, s_leaving = false, s_loaded = false;
    static float s_last = -1, s_gone = 0, s_waited = 0, s_still = 0, s_stillest = 0;
    static int s_step[4] = { -1, -1, -1, -1 }, s_stillestStep = -1;
    if (s_leaving || g_exitNoted || !gEnv->pTimer || !gEnv->pConsole || !g_pGame) return;
    IGameFramework* framework = g_pGame->GetIGameFramework();
    const float now = SplitScreen::Seconds(), passed = s_last < 0 ? 0 : now - s_last;
    if (s_last < 0) s_gone = now;
    s_last = now;
    if (framework->GetClientActor() && g_pGame->GetGameRules())
    {
        // How long this PC takes from one chapter into the next (the first time: from its start), the loading included.
        if (s_gone >= 0)
        {
            CryLogAlways("[SplitScreen] In the chapter after %.1f s, waited %.1f s of it, stood still for %.1f s at most (step %d)", now - s_gone, s_waited, s_stillest, s_stillestStep);
        }
        s_played = true;
        s_gone = -1;
        s_waited = s_still = s_stillest = 0;
        s_stillestStep = -1;
        s_loaded = false;
        return;
    }
    if (s_gone < 0) s_gone = now;
    INetChannel* net = framework->GetClientChannel();
    // A level loads in one go, and this may not run meanwhile: then the load is known by the long frame that it was.
    if (framework->IsInLevelLoad() || passed > 3) s_loaded = true;
    if (!net || framework->IsInLevelLoad()) { s_still = 0; return; }
    static float s_look = 0;
    static bool s_serverLoads = false;
    if (now >= s_look)
    {
        s_look = now + 0.5f;
        s_serverLoads = GetFileAttributesA((SplitScreen::DataFolder() + "\\between.txt").c_str()) != INVALID_FILE_ATTRIBUTES;
    }
    const float waited = min(passed, 0.5f);   // a level that loads holds everything up: that is no waiting
    const int step[4] = { int(net->GetContextViewState()), int(net->GetChannelConnectionState()), net->GetContextViewStateDebugCode(), int(gEnv->pEntitySystem->GetNumEntities()) };
    const bool moved = memcmp(step, s_step, sizeof(step)) != 0;
    memcpy(s_step, step, sizeof(step));
    s_waited += waited;
    if (moved || s_serverLoads) s_still = 0;
    else if (!net->IsSufferingHighLatency(gEnv->pTimer->GetAsyncTime())) s_still += waited;
    if (s_still > s_stillest) { s_stillest = s_still; s_stillestStep = step[0]; }
    // Before its own loading begins: there the two stood. A window that was just opened has more to do then, and on a slow line (170 ms, 3 %
    // lost, test194) one stood for 20 s, and healthy ones needed up to 100 s on earlier builds; another new one has no better chance, so it gets two minutes. After its loading a healthy one waited
    // for up to 8.9 s in all on the test handheld (test192), and nobody was ever seen to stay there: room for slower PCs.
    float limit = !s_played ? 120.0f : s_loaded ? 30.0f : 10.0f;
    // Our tests: as if it had stayed.
    if (SplitTest::Enabled() && s_waited > 0.3f && GetFileAttributesA(PlayerFile("stay.txt").c_str()) != INVALID_FILE_ATTRIBUTES)
    {
        DeleteFileA(PlayerFile("stay.txt").c_str());
        limit = 0;
    }
    if (limit > 0 && s_serverLoads) { s_waited = s_still = 0; return; }   // it counts from when the server is in the new chapter
    // Something moves all the time and still the chapter does not begin: three minutes are too long for any PC. A window that was just opened
    // has more to do, and closing one that gets on means that it begins again from nothing: five minutes.
    if (s_still < limit && s_waited < (s_played ? 180 : 300)) return;
    s_leaving = true;
    NoteExit("rejoin.txt", g_disconnectCause, true, false);
    CryLogAlways("[SplitScreen] The next chapter does not begin here after %.1f s, stood still for %.1f s %s loading (step %d, connection %d, code %d, objects %d): closing, asking to rejoin", s_waited, s_still, s_loaded ? "after its" : "before its", step[0], step[1], step[2], step[3]);
    CloseInAnyCase();
    gEnv->pConsole->ExecuteString("disconnect");   // without a goodbye the server keeps this player for its 30 s
    Sleep(200);   // the network thread sends it
    gEnv->pConsole->ExecuteString("quit");
}
}

void SplitScreen::OnDisconnected(int cause)
{
    if (g_player) g_disconnectCause = cause;
}

// The window is closing in an orderly way (closed, or quit from the menu): the player chose it.
void SplitScreen::OnClosing()
{
    QuietPad();
    NoteExit("left.txt", g_disconnectCause, true, false);
}

static bool SameGameProcess(DWORD pid);
// Every window says which launcher's game it belongs to, by the folder of its settings.
static const char* const kGroup = "CrysisCoopGame";
static HANDLE WindowGroup()
{
    size_t sum = 5381;
    const string folder = SplitScreen::DataFolder();
    for (const char* c = folder.c_str(); *c; ++c) sum = (sum * 33 + static_cast<unsigned char>(*c)) & 0x3FFFFFFF;
    return reinterpret_cast<HANDLE>(sum | 0x40000000);
}

// Behind a scene nobody sees this window: it draws the world only now and then (so that animations and
// streaming keep up) and runs at 20 frames a second, which leaves the graphics card to the scene.
static void RestBehind()
{
    static int s_frame = 0;
    static DWORD s_last = 0;
    static bool s_resting = false;
    ICVar* render = gEnv->pConsole->GetCVar("e_render");
    if (!render) return;
    const bool loading = !g_pGame || g_pGame->GetIGameFramework()->IsInLevelLoad();
    const bool rest = g_behind && !loading;
    if (rest != s_resting)
    {
        s_resting = rest;
        s_frame = 0;
        s_last = GetTickCount();
        if (!rest) render->Set(1);
        CryLogAlways("[SplitScreen] Behind the scene: %s", rest ? "resting" : "drawing again");
    }
    if (!rest) return;
    render->Set(s_frame++ % 5 == 0 ? 1 : 0);
    const DWORD spent = GetTickCount() - s_last;
    if (spent < 50) Sleep(50 - spent);
    s_last = GetTickCount();
}

// The main menu. Windows refuses the exclusive full screen to a game that does not start in front (after player 1
// ended the game, test144); it then stays an ordinary window with a title bar. Take the bar off and fill the monitor.
static void KeepMenuBorderless()
{
    static const bool s_menu = Flag("split_menu");
    static float s_next = 0;
    const float now = gEnv->pTimer ? SplitScreen::Seconds() : 0;
    if (!s_menu || now < s_next || !gEnv->pRenderer) return;
    s_next = now + 0.5f;
    HWND window = static_cast<HWND>(gEnv->pRenderer->GetHWND());
    if (!window || !IsWindowVisible(window) || IsIconic(window)) return;
    const LONG_PTR style = GetWindowLongPtr(window, GWL_STYLE);
    if ((style & WS_CAPTION) != WS_CAPTION) return;
    const RealPixels pixels;
    MONITORINFO monitor = {};
    monitor.cbSize = sizeof(monitor);
    if (!GetMonitorInfo(MonitorFromWindow(window, MONITOR_DEFAULTTOPRIMARY), &monitor)) return;
    const RECT& to = monitor.rcMonitor;
    SetWindowLongPtr(window, GWL_STYLE, (style & ~(WS_OVERLAPPEDWINDOW | WS_DLGFRAME | WS_BORDER)) | WS_POPUP | WS_VISIBLE);
    SetWindowPos(window, HWND_TOP, to.left, to.top, to.right - to.left, to.bottom - to.top, SWP_FRAMECHANGED | SWP_SHOWWINDOW);
    SetForegroundWindow(window);
    static int s_logged = 0;
    if (s_logged++ < 5) CryLogAlways("[SplitScreen] Main menu was a window with a title bar: now %ldx%ld without", to.right - to.left, to.bottom - to.top);
}

// The main menu takes the keyboard once after its start; without that, keys go to the program behind it.
static void FocusMenu()
{
    static const bool s_menu = Flag("split_menu");
    static bool s_done = false;
    static int s_tries = 0;
    static float s_next = 0;
    const float now = gEnv->pTimer ? SplitScreen::Seconds() : 0;
    if (!s_menu || s_done || now < s_next || !gEnv->pRenderer) return;
    s_next = now + 0.5f;
    HWND window = static_cast<HWND>(gEnv->pRenderer->GetHWND());
    if (!window || !IsWindowVisible(window)) return;
    HWND front = GetForegroundWindow();
    if (front == window || ++s_tries > 20)
    {
        s_done = true;
        CryLogAlways("[SplitScreen] Main menu has the keyboard: %s, after %d tries", front == window ? "yes" : "NO", s_tries);
        return;
    }
    if (s_tries == 1)
    {
        char name[64] = "";
        if (front) GetClassNameA(front, name, sizeof(name));
        CryLogAlways("[SplitScreen] Main menu started without the keyboard; in front: %s", front ? name : "nothing");
    }
    // Windows may refuse this to a program in the background; a tap on Alt is the usual way around it.
    if (s_tries > 3)
    {
        keybd_event(VK_MENU, 0, 0, 0);
        keybd_event(VK_MENU, 0, KEYEVENTF_KEYUP, 0);
    }
    SetForegroundWindow(window);
}

// The server has no window to close: without its launcher and without players it ends by itself.
static void UpdateServerAlone()
{
    static HANDLE s_launcher = nullptr;
    static bool s_asked = false, s_quit = false;
    static float s_next = 0, s_since = -1;
    if (g_autoStart <= 0 || !g_session || s_quit || !gEnv->pTimer) return;
    const float now = SplitScreen::Seconds();
    if (now < s_next) return;
    s_next = now + 2;
    if (!s_asked) { s_asked = true; s_launcher = OpenProcess(SYNCHRONIZE, FALSE, DWORD(g_session)); }
    if (!s_launcher || WaitForSingleObject(s_launcher, 0) != WAIT_OBJECT_0) return;
    CGameRules* rules = g_pGame ? g_pGame->GetGameRules() : nullptr;
    if (rules && rules->GetPlayerCount() > 0) { s_since = -1; return; }
    if (s_since < 0) { s_since = now; CryLogAlways("[SplitScreen] The launcher is gone and nobody plays: the server ends in 60 s"); return; }
    if (now - s_since < 60) return;
    s_quit = true;
    CryLogAlways("[SplitScreen] The server ends: no launcher, no players");
    CloseInAnyCase();
    gEnv->pConsole->ExecuteString("quit");
}

void SplitScreen::Update()
{
    SplitControls::UpdateRumble();
    UpdateServerAlone();
    UpdateProgress();
    UpdateServerLoads();
    UpdateServerCommands();
    UpdateTeam();
    LogSteps();
    LogBusyVars();
    if (!g_player) { KeepMenuBorderless(); FocusMenu(); return; }
    UpdateLeave();
    UpdateBetween();
    UpdateBackHold();
    if (!g_window && gEnv->pRenderer)
    {
        g_window = static_cast<HWND>(gEnv->pRenderer->GetHWND());
        if (g_window) SetPropA(g_window, kGroup, WindowGroup());
        if (g_window) SubclassWindow();
    }
    ApplyDevices();
    const float now = gEnv->pTimer ? SplitScreen::Seconds() : 0;
    UpdateSettings(now);
    UpdateGraphics(now);
    SplitControls::Update();
    UpdateCover(now);
    UpdateMotors();
    RestBehind();
    if (now >= g_nextWindowCheck)
    {
        g_nextWindowCheck = now + 0.5f;
        ApplyWindow();
        CheckSeen(now);
        // Profiles and level starts can bring the cutscene bars back; keep them off.
        if (ICVar* bars = gEnv->pConsole->GetCVar("hud_panoramicHeight"))
            if (bars->GetIVal() != 0) bars->Set(0);
        // The engine updates particles in a thread of its own, which can still use an effect's geometry
        // after the game has freed it: access violation in CParticleContainer::EmitParticles (Ascension's
        // opening scene, test118). Without the thread the particles are updated while drawing.
        if (ICVar* thread = gEnv->pConsole->GetCVar("e_particles_thread"))
            if (thread->GetIVal() != 0)
            {
                thread->Set(0);
                CryLogAlways("[SplitScreen] Particle thread off (now %d)", thread->GetIVal());
            }
        // Every window shows subtitles the same way, whatever its profile says.
        if (g_subtitles >= 0)
            if (ICVar* subtitles = gEnv->pConsole->GetCVar("hud_subtitles"))
                if (subtitles->GetIVal() != g_subtitles) subtitles->Set(g_subtitles);
        // "+name" on the command line runs before the player exists; name the
        // player once they have spawned so the team sees Player1, Player2...
        IActor* actor = g_pGame ? g_pGame->GetIGameFramework()->GetClientActor() : nullptr;
        if (actor && g_renameTries < 10)
        {
            string wanted;
            wanted.Format("Player%d", g_player);
            if (stricmp(actor->GetEntity()->GetName(), wanted.c_str()) == 0) g_renameTries = 10;
            else
            {
                ++g_renameTries;
                gEnv->pConsole->ExecuteString(("name " + wanted).c_str());
            }
        }
        // The keyboard player's window takes the focus. Windows refuses that to
        // a window started in the background, so tap Alt first (the usual way
        // around the foreground lock) and retry until it has it.
        if (g_kbm && g_window && !g_foregroundDone)
        {
            if (GetForegroundWindow() == g_window || ++g_focusTries > 40) g_foregroundDone = true;
            else
            {
                keybd_event(VK_MENU, 0, 0, 0);
                keybd_event(VK_MENU, 0, KEYEVENTF_KEYUP, 0);
                SetForegroundWindow(g_window);
                BringWindowToTop(g_window);
                SetFocus(g_window);
            }
        }
        // A window opened later (somebody drops in, or comes back after a crash) takes the focus with it,
        // and the keyboard would go dead for its player: take it back from our own game's windows only.
        // Not in a scene, where another player's window may have to stay on top.
        else if (g_kbm && g_window && g_foregroundDone && !g_cinemaOn)
        {
            if (OwnGameInFront())
            {
                CryLogAlways("[SplitScreen] Keyboard focus taken back from another player's window");
                g_foregroundDone = false;
                g_focusTries = 0;
            }
        }
    }
}

void SplitScreen::StopWatchingVars()
{
    if (g_busyVars && gEnv->pConsole) gEnv->pConsole->RemoveConsoleVarSink(g_busyVars);
}

float SplitScreen::Seconds()
{
    if (!gEnv->pTimer) return 0;
    const CTimeValue now = gEnv->pTimer->GetAsyncTime();
    static const CTimeValue s_first = now;
    return 1000 + (now - s_first).GetSeconds();
}

// Everything that is kept for the next time goes through here. Written beside the old file first, which stays whole until
// the new one is on the disk: a crash, a killed window or a power cut in between costs the change, not the file.
bool SplitScreen::SaveText(const string& path, const string& text)
{
    const string fresh = path + ".new";
    FILE* file = fopen(fresh.c_str(), "w");
    if (!file) return false;
    const bool written = fputs(text.c_str(), file) >= 0 && fflush(file) == 0 && _commit(_fileno(file)) == 0;
    if (fclose(file) == 0 && written)
        // The launcher or a virus scanner may have the old one open for a moment.
        for (int i = 0; i < 10; ++i)
        {
            if (MoveFileExA(fresh.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return true;
            Sleep(10);
        }
    DeleteFileA(fresh.c_str());
    return false;
}

static string TeamFile()
{
    const string folder = SplitScreen::DataFolder();
    if (folder.empty()) return "";
    SHCreateDirectoryExA(nullptr, folder.c_str(), nullptr);
    return folder + SaveFile("team");
}
void SplitScreen::WriteTeam(const string& text)
{
    const string path = TeamFile();
    if (!path.empty() && !SaveText(path, text)) CryLogAlways("[SplitScreen] The team's weapons could NOT be written");
}
string SplitScreen::ReadTeam()
{
    string text;
    const string path = TeamFile();
    FILE* file = path.empty() ? nullptr : fopen(path.c_str(), "r");
    if (!file) return text;
    char line[256];
    while (fgets(line, sizeof(line), file)) text += line;
    fclose(file);
    return text;
}
bool SplitScreen::Enabled() { return g_player > 0; }
bool SplitScreen::PadPlayer() { return g_player > 0 && !g_kbm; }
bool SplitScreen::PauseByPad() { return g_player > 0 && (!g_kbm || (g_backSeen && GetTickCount() - g_backSeen < 500)); }
string SplitScreen::ReadName(int profile)
{
    char path[MAX_PATH + 64], line[64] = {};
    sprintf_s(path, "%s\\Player%d\\name.cfg", DataFolder().c_str(), profile);
    if (FILE* file = fopen(path, "r"))
    {
        if (!fgets(line, sizeof(line), file)) line[0] = 0;
        fclose(file);
    }
    return SplitPlayers::Clean(line).text;
}
void SplitScreen::WriteName(int profile, const string& name)
{
    const string folder = DataFolder();
    if (folder.empty() || profile < 1) return;
    char path[MAX_PATH + 64];
    sprintf_s(path, "%s\\Player%d", folder.c_str(), profile);
    SHCreateDirectoryExA(nullptr, path, nullptr);
    strcat_s(path, "\\name.cfg");
    SaveText(path, string(SplitPlayers::Clean(name.c_str()).text) + "\n");
}
const string& SplitScreen::OwnName() { return g_ownName; }
void SplitScreen::SetOwnName(const string& name)
{
    g_ownName = SplitPlayers::Clean(name.c_str()).text;
    g_nameChanged = true;
    WriteName(Profile(), g_ownName);
    CryLogAlways("[SplitScreen] Own name: %s", g_ownName.empty() ? "(none)" : g_ownName.c_str());
}
void SplitScreen::SendOwnAgain() { g_nameChanged = true; }
bool SplitScreen::NameToSend(bool known)
{
    if (known && !g_nameChanged) return false;
    g_nameChanged = false;
    return true;
}
const char* SplitScreen::PlayerName(int number)
{
    static char s_names[5][16];
    if (number < 1 || number > 4) return "";
    if (g_names[number - 1].text[0]) return g_names[number - 1].text;
    // The own name before the server has said anything (the waiting screen).
    if (number == g_player && !g_ownName.empty() && !g_players.players[number - 1].known) return g_ownName.c_str();
    sprintf_s(s_names[number], "PLAYER %d", number);
    return s_names[number];
}
const char* SplitScreen::EntityName(const char* name)
{
    const bool player = name && !strnicmp(name, "Player", 6) && name[6] >= '1' && name[6] <= '4' && !name[7];
    return player ? PlayerName(name[6] - '0') : name;
}
void SplitScreen::Expect(int number)
{
    g_expected[number - 1] = true;
    g_names[number - 1] = SplitPlayers::Name();   // not the one of who had this number before
}
void SplitScreen::SetPlayers(const char* text)
{
    g_players = SplitPlayers::Read(text);
    g_playersAt = SplitScreen::Seconds();
    string all;
    for (int p = 0; p < 4; ++p)
    {
        const SplitPlayers::Entry& entry = g_players.players[p];
        if (!entry.in) continue;   // the name stays for "... LEFT"
        g_names[p] = entry.name;
        string one;
        one.Format("%s%d=%s%s", all.empty() ? "" : ", ", p + 1, PlayerName(p + 1), entry.quiet ? " (quiet)" : "");
        all += one;
        if (!entry.known || !g_expected[p]) continue;
        g_expected[p] = false;
        if (p + 1 != g_player) ShowNotice(string(PlayerName(p + 1)) + " JOINED");
    }
    static string s_logged;
    if (all != s_logged) CryLogAlways("[SplitScreen] Players: %s", all.c_str());
    s_logged = all;
}
const SplitPlayers::List& SplitScreen::Players() { return g_players; }
float SplitScreen::PlayersAge() { return g_playersAt < 0 ? -1 : SplitScreen::Seconds() - g_playersAt; }
int SplitScreen::ReadButtons(int profile)
{
    char path[MAX_PATH + 64], word[32] = {};
    sprintf_s(path, "%s\\Player%d\\buttons.cfg", DataFolder().c_str(), profile);
    if (FILE* file = fopen(path, "r"))
    {
        if (fscanf(file, "names %31s", word) != 1) word[0] = 0;
        fclose(file);
    }
    return stricmp(word, "playstation") ? SplitButtons::Style_Xbox : SplitButtons::Style_PlayStation;
}
void SplitScreen::WriteButtons(int profile, int style)
{
    const string folder = DataFolder();
    if (folder.empty() || profile < 1) return;
    char path[MAX_PATH + 64];
    sprintf_s(path, "%s\\Player%d", folder.c_str(), profile);
    SHCreateDirectoryExA(nullptr, path, nullptr);
    strcat_s(path, "\\buttons.cfg");
    SaveText(path, style == SplitButtons::Style_PlayStation ? "names playstation\n" : "names xbox\n");
}
void SplitScreen::SetButtons(int style)
{
    SplitButtons::Current() = style;
    WriteButtons(Profile(), style);
    CryLogAlways("[SplitScreen] Button names: %s", SplitButtons::StyleName(style));
}
void SplitScreen::KeepSettings()
{
    ICVar* invert = gEnv->pConsole->GetCVar("cl_invertController");
    if (!invert || !g_pGameCVars) return;
    g_keptLook = int(g_pGameCVars->cl_controllersensitivity + 0.5f);
    g_keptInvert = invert->GetIVal() ? 1 : 0;
    const string path = PlayerFile("pausemenu.cfg");
    // The setup screen's tags setting is noted too: once the team changes it there, that counts again.
    string text;
    text.Format("look %d\ninvert %d\ntags %d\ntagssetup %d\n", g_keptLook, g_keptInvert, g_tags ? 1 : 0, g_tagsSetup ? 1 : 0);
    const bool kept = !path.empty() && SaveText(path, text);
    CryLogAlways("[SplitScreen] Settings kept=%d: look=%d invert=%d tags=%d", kept ? 1 : 0, g_keptLook, g_keptInvert, g_tags ? 1 : 0);
}
void SplitScreen::SetPadPaused(bool paused)
{
    g_padPaused = paused;
}
bool SplitScreen::PadPaused() { return g_padPaused; }
bool SplitScreen::ReadPad(unsigned short& buttons, float& lx, float& ly)
{
    PadState state = {};
    const bool there = g_pad >= 0 && g_getState && AskOwnPad(&state) == ERROR_SUCCESS;
    buttons = state.buttons;
    lx = state.lx / 32767.0f;
    ly = state.ly / 32767.0f;
    return there;
}
bool SplitScreen::ReadPad(SplitPads::Raw& pad)
{
    PadState state = {};
    const bool there = g_pad >= 0 && g_getState && AskOwnPad(&state) == ERROR_SUCCESS;
    pad.buttons = state.buttons; pad.lt = state.lt; pad.rt = state.rt;
    pad.lx = state.lx; pad.ly = state.ly; pad.rx = state.rx; pad.ry = state.ry;
    return there;
}
void SplitScreen::LeaveGame()
{
    // Asked from the game rules' own update, and disconnecting deletes them: UpdateLeave does it.
    g_leaveChosen = true;
}
SplitScreen::EMenuCommand SplitScreen::MenuCommand(const char* command)
{
    if (!g_player || !command) return MenuCommand_Allowed;
    for (const char* name : { "cl_controllersensitivity", "cl_invertController" })
        if (!stricmp(command, name) && gEnv->pTimer) g_keepAt = SplitScreen::Seconds() + 0.5f;
    for (const char* name : { "SetVideoMode", "r_Fullscreen" })
        if (!stricmp(command, name)) return MenuCommand_Ignored;
    for (const char* name : { "LoadMod", "UnloadMOD", "LoadGame", "SaveGame", "DeleteSaveGame", "StartSingleplayerGame", "Restart",
        "MP_InternetGame", "MP_QuickGame", "StartServer", "JoinServer", "ConnectToServerIP", "JoinServerWithPassword", "JoinBuddy" })
        if (!stricmp(command, name)) return MenuCommand_Refused;
    return MenuCommand_Allowed;
}
int SplitScreen::Player() { return g_player; }
int SplitScreen::Pad() { return g_pad; }
void SplitScreen::QuietPad()
{
    if (!g_player) return;
    g_motorsQuiet = "loading";
    g_motorsAsked[0] = g_motorsAsked[1] = 0;
    g_motorsSure = false;
    SendMotors(true);
}
int SplitScreen::AutoStartPlayers() { return g_autoStart; }

void SplitScreen::AspectViewport(int& width, int& height)
{
    if (!g_player) return;
    width = 1600;
    height = 900;
}

namespace { float g_skipVoteSeen = -100; bool g_backHeldSinceVote = false; }
void SplitScreen::NoteSkipVote() { g_skipVoteSeen = gEnv->pTimer ? SplitScreen::Seconds() : 0; }
// Every frame: BACK held for the skip vote may be let go only after the scene ended; that
// release must not count as a tap that opens the menu. Reserved while held, and 1 s after.
void SplitScreen::UpdateBackHold()
{
    const float now = gEnv->pTimer ? SplitScreen::Seconds() : 0;
    struct { DWORD packet; WORD buttons; BYTE lt, rt; SHORT lx, ly, rx, ry; } state = {};
    const bool held = g_pad >= 0 && g_getState && AskOwnPad(&state) == ERROR_SUCCESS && ((state.buttons & 0x0020) || TestBackDown());
    // The full-screen view stays a few seconds longer than the vote: the scene is not over for the players.
    if (CinemaOn()) NoteSkipVote();
    if (held && now - g_skipVoteSeen < 0.5f) g_backHeldSinceVote = true;
    if (g_backHeldSinceVote && !held) { g_backHeldSinceVote = false; g_skipVoteSeen = now - 2.0f; }
}
// The player's own pad has these buttons down right now (XINPUT_GAMEPAD_* mask).
bool SplitScreen::PadButtonDown(unsigned short mask)
{
    struct { DWORD packet; WORD buttons; BYTE lt, rt; SHORT lx, ly, rx, ry; } state = {};
    return !g_padPaused && g_pad >= 0 && g_getState && AskOwnPad(&state) == ERROR_SUCCESS && (state.buttons & mask) == mask;
}
// Asking for a pad that is not there is slow: twice a second is enough.
static bool PadPresent()
{
    static bool s_present = false;
    static float s_next = 0;
    static int s_pad = -1;
    const float now = SplitScreen::Seconds();
    if (now < s_next && s_pad == g_pad) return s_present;
    s_next = now + 0.5f;
    s_pad = g_pad;
    PadState state = {};
    return s_present = AskOwnPad(&state) == ERROR_SUCCESS;
}
bool SplitScreen::NoInput()
{
    if (g_player <= 0 || g_kbm || !g_getState || !gEnv->pTimer) return false;
    return g_pad < 0 || !PadPresent();
}
// The keyboard player sees it only for a while: they may have put the pad away.
bool SplitScreen::PadLost()
{
    static bool s_seen = false, s_lost = false;
    static float s_since = 0;
    if (g_pad < 0 || !g_getState || !gEnv->pTimer) return false;
    const bool present = PadPresent();
    s_seen = s_seen || present;
    const bool lost = s_seen && !present;
    const float now = SplitScreen::Seconds();
    if (lost != s_lost)
    {
        s_since = now;
        CryLogAlways("[SplitScreen] Pad %d %s", g_pad, lost ? "lost: notice shown" : "is back");
    }
    s_lost = lost;
    return lost && (!g_kbm || now - s_since < 20);
}
// The button that this player fires with.
bool SplitScreen::PadFire() { return !g_padPaused && g_pad >= 0 && SplitControls::FireDown(); }
// The keyboard player's left mouse button, only while their window has the focus.
static bool SameGameProcess(DWORD pid)
{
    // Looked up at run time: the game's headers target an older Windows than this call.
    typedef BOOL (WINAPI* QueryName)(HANDLE, DWORD, LPSTR, PDWORD);
    static QueryName query = reinterpret_cast<QueryName>(GetProcAddress(GetModuleHandleA("kernel32.dll"), "QueryFullProcessImageNameA"));
    if (!query) return false;
    HANDLE process = OpenProcess(0x1000 /* PROCESS_QUERY_LIMITED_INFORMATION */, FALSE, pid);
    if (!process) return false;
    char other[MAX_PATH] = {}, mine[MAX_PATH] = {};
    DWORD otherSize = MAX_PATH, mineSize = MAX_PATH;
    const bool ok = query(process, 0, other, &otherSize) && query(GetCurrentProcess(), 0, mine, &mineSize) && _stricmp(other, mine) == 0;
    CloseHandle(process);
    return ok;
}
// The credits: the keyboard player's click, Space or Enter skips them, whichever split window of this
// game is in front (the covering cutscene window may be another player's).
bool SplitScreen::KbmSkip()
{
    if (!g_kbm || SplitChat::Typing()) return false;
    if (!((GetAsyncKeyState(VK_LBUTTON) | GetAsyncKeyState(VK_SPACE) | GetAsyncKeyState(VK_RETURN)) & 0x8000)) return false;
    HWND front = GetForegroundWindow();
    if (!front) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(front, &pid);
    return pid == GetCurrentProcessId() || SameGameProcess(pid);
}
bool SplitScreen::OwnGameInFront()
{
    HWND front = GetForegroundWindow();
    DWORD pid = 0;
    if (front && front != g_window) GetWindowThreadProcessId(front, &pid);
    if (!pid || pid == GetCurrentProcessId() || !SameGameProcess(pid)) return false;
    // The windows of a second launcher on this PC (tests) have their own keyboard player: never fight them for the focus.
    const HANDLE group = GetPropA(front, kGroup);
    return !group || group == WindowGroup();
}
bool SplitScreen::KbmFire()
{
    return g_kbm && !SplitChat::Typing() && g_window && GetForegroundWindow() == g_window && (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
}
// Called every frame with whether the player's control is taken for a scene. Waits a moment
// both ways so the views do not flicker between shots.
void SplitScreen::SetCinema(bool scene)
{
    if (!g_player || !g_hasRect || !gEnv->pTimer) return;
    static float s_since = -1;
    const float now = SplitScreen::Seconds();
    if (scene == g_cinemaOn) { s_since = -1; return; }
    if (s_since < 0) { s_since = now; return; }
    if (now - s_since < (scene ? 0.3f : 1.0f)) return;
    s_since = -1;
    g_cinemaOn = scene;
    // The window follows in UpdateCover, once everybody on this monitor has the scene.
    CryLogAlways("[SplitScreen] Cutscene view %s (%s)", scene ? "on" : "off", g_hasCinema ? "covers the monitor" : "behind");
}
bool SplitScreen::CinemaOn() { return g_cinemaOn; }
bool SplitScreen::Behind() { return g_behind != nullptr; }
bool SplitScreen::InSkipScene() { return g_player > 0 && g_skipVote; }
bool SplitScreen::TakeSkipPress(bool vote)
{
    if (!g_player) return false;
    const DWORD now = GetTickCount();
    const bool on = vote && (g_cinemaOn || g_behind);   // also a dead player who watches another one's scene
    if (on && !g_skipVote)
    {
        // A button that was meant for the game a moment ago does not skip the scene.
        g_skipCountsFrom = now + 700;
        g_skipPressed = false;
    }
    if (on) g_skipTakeUntil = (now + 1500) | 1;
    g_skipVote = on;
    const bool pressed = on && g_skipPressed;
    g_skipPressed = false;
    return pressed;
}
void SplitScreen::TestHoldBack(float after, float hold)
{
    g_testBackAt = GetTickCount() + DWORD(after * 1000);
    g_testBackFor = DWORD(hold * 1000);
}
void SplitScreen::TestHoldAim(float hold, bool second)
{
    g_testAimSecond = second;
    g_testAimAt = GetTickCount();
    g_testAimFor = DWORD(hold * 1000);
}
bool SplitScreen::KeyboardPlayer() { return g_kbm; }
static bool InFront() { return g_kbm && g_window && GetForegroundWindow() == g_window; }
// Letting go always goes through, so that nothing stays pressed.
bool SplitScreen::TestKey(int scan, bool down)
{
    if (down ? !InFront() : !g_kbm) return false;
    keybd_event(0, BYTE(scan), 0x0008 /* KEYEVENTF_SCANCODE */ | (down ? 0 : KEYEVENTF_KEYUP), 0);
    return true;
}
bool SplitScreen::TestMouse(int x, int y)
{
    if (!InFront()) return false;
    mouse_event(MOUSEEVENTF_MOVE, DWORD(x), DWORD(y), 0, 0);
    return true;
}
bool SplitScreen::TestClick(bool down)
{
    if (!down && g_kbm) { mouse_event(MOUSEEVENTF_LEFTUP, 0, 0, 0, 0); return true; }
    if (!InFront()) return false;
    // The click lands where the cursor is: never on something else than a window of this game.
    POINT at = {};
    GetCursorPos(&at);
    DWORD pid = 0;
    if (HWND under = WindowFromPoint(at)) GetWindowThreadProcessId(under, &pid);
    if (pid != GetCurrentProcessId() && (!pid || !SameGameProcess(pid)))
    {
        CryLogAlways("[SplitTest] KEYS no click: the cursor at %ld,%ld is not on the game", at.x, at.y);
        return false;
    }
    mouse_event(MOUSEEVENTF_LEFTDOWN, 0, 0, 0, 0);
    return true;
}
bool SplitScreen::BackReserved()
{
    const float now = gEnv->pTimer ? SplitScreen::Seconds() : 0;
    const bool reserved = g_backHeldSinceVote || now - g_skipVoteSeen < 3.0f;
    if (reserved) CryLogAlways("[SplitScreen] BACK belongs to the skip vote (held=%d, vote or scene view %.1f s ago)", g_backHeldSinceVote ? 1 : 0, now - g_skipVoteSeen);
    return reserved;
}

namespace { bool g_menuOpen = false; }
bool SplitScreen::MenuOpen() { return g_menuOpen; }
void SplitScreen::SetMenuOpen(bool open) { g_menuOpen = open; }

namespace { bool g_menuVideo = false; }
void SplitScreen::SetMenuVideo(bool playing) { g_menuVideo = playing; }
bool SplitScreen::MenuVideo() { return g_menuVideo; }
bool SplitScreen::NoVideos() { return Flag("split_novideos"); }
bool SplitScreen::SkipsVideo(const SInputEvent& event)
{
    if (event.state != eIS_Pressed) return false;
    if (event.deviceId == eDI_Keyboard) return true;
    switch (event.keyId)
    {
    case eKI_Mouse1: case eKI_Mouse2: case eKI_Mouse3:
    case eKI_XI_A: case eKI_XI_B: case eKI_XI_X: case eKI_XI_Y: case eKI_XI_Start: case eKI_XI_Back:
        return true;
    default:
        return false;
    }
}

namespace { bool g_lobbyWaiting = false; float g_lobbyEnded = 0; }
void SplitScreen::SetLobbyWaiting(bool waiting)
{
    if (g_lobbyWaiting == waiting) return;
    g_lobbyWaiting = waiting;
    g_lobbyEnded = waiting ? 0 : SplitScreen::Seconds();
    CryLogAlways("[SplitScreen] Lobby: waiting=%d", waiting ? 1 : 0);
    // The player cannot walk around the level while the others still load.
    if (IActionMapManager* maps = g_pGame->GetIGameFramework()->GetIActionMapManager())
        maps->EnableActionMap("player", !waiting);
}
bool SplitScreen::LobbyWaiting() { return g_lobbyWaiting; }
float SplitScreen::LobbyEnded() { return g_lobbyEnded; }

SplitScreen::EdgePanel& SplitScreen::Edge()
{
    static EdgePanel s_panel;
    return s_panel;
}

SplitScreen::DownedPanel& SplitScreen::Downed()
{
    static DownedPanel panel;
    return panel;
}

bool SplitScreen::TeammateTags() { return g_tags; }
void SplitScreen::SetTeammateTags(bool on) { g_tags = on; }

// The launcher keeps fresh.txt up to date while Windows is short of memory. The next chapter then begins with new programs, which
// gives everything back: the launcher sees fresh-go.txt, ends the server and starts all of it again at the chapter written down here.
void SplitScreen::ServerLoads(const char* map)
{
    const string folder = DataFolder();
    if (g_autoStart <= 0 || folder.empty()) return;
    g_loads = map;
    g_loadsSince = Seconds();
    SaveText(folder + "\\between.txt", string(map) + "\n");
}
bool SplitScreen::FreshStart(const char* map)
{
    // The island belongs to the same chapter as the opening before it: a new start would play the opening again, and again.
    if (!gEnv->bServer || g_autoStart <= 0 || !stricmp(map, "CoopIsland")) return false;
    const string folder = DataFolder();
    WIN32_FILE_ATTRIBUTE_DATA file;
    if (folder.empty() || !GetFileAttributesExA((folder + "\\fresh.txt").c_str(), GetFileExInfoStandard, &file)) return false;
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    const auto ticks = [](const FILETIME& time) { return static_cast<long long>(static_cast<unsigned long long>(time.dwHighDateTime) << 32 | time.dwLowDateTime); };
    const long long age = ticks(now) - ticks(file.ftLastWriteTime);
    if (age > 600000000LL || age < -600000000LL) return false;   // older than a minute: nobody is there who would start it again
    if (!KeepChapter(map) || !SaveText(folder + "\\fresh-go.txt", string(map) + "\n")) return false;
    CryLogAlways("[SplitScreen] FRESH start for %s: Windows is short of memory", map);
    return true;
}
