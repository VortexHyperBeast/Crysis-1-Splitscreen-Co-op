#include "StdAfx.h"
#include "SplitMenu.h"
#include "Actor.h"
#include "CoopText.h"
#include "SplitTurret.h"
#include "SplitScreen.h"
#include "SplitLook.h"
#include "SplitOnline.h"
#include "SplitPlayers.h"
#include "SplitTest.h"
#include "Game.h"
#include "GameCVars.h"
#include "GameActions.h"
#include "Menus/FlashMenuObject.h"
#include "Menus/FlashMenuScreen.h"
#include "Menus/OptionsManager.h"

#include <IFont.h>
#include <IMovieSystem.h>
#include <IVehicleSystem.h>
#include <windows.h>
#include <shlobj.h>
#include <cstdio>
#include <vector>
#include <algorithm>

// See SplitMenu.h. Layout in the game's 800x600 menu coordinates.
namespace
{
const float kRowX = 30, kRowY = 80, kRowW = 300, kRowH = 32, kRowStep = 36;
const float kMonX = 360, kMonY = 84, kMonW = 410, kMonH = 250;
const float kTrayY = 356, kChipW = 92, kChipH = 30, kChipStep = 102;

// Which monitors stand upright, in the order Regions in Code/Launcher/Launcher.cs fills them.
struct MonitorShape { bool primary; bool upright; LONG x; };
// The rows of the pause menu stand closer in a tall narrow view.
float PauseLetters(float step) { return SplitArt::Lesser(22, step - 7); }
BOOL CALLBACK AddMonitor(HMONITOR monitor, HDC, LPRECT, LPARAM param)
{
    MONITORINFO info = {};
    info.cbSize = sizeof(info);
    if (GetMonitorInfoA(monitor, &info))
    {
        const RECT& r = info.rcMonitor;
        reinterpret_cast<std::vector<MonitorShape>*>(param)->push_back({(info.dwFlags & MONITORINFOF_PRIMARY) != 0, r.bottom - r.top > r.right - r.left, r.left});
    }
    return TRUE;
}

// Width / height of the monitor: the menu fills it.
float ScreenShape()
{
    const int width = gEnv->pRenderer ? gEnv->pRenderer->GetWidth() : 0, height = gEnv->pRenderer ? gEnv->pRenderer->GetHeight() : 0;
    return width > 0 && height > 0 ? float(width) / height : 16.0f / 9;
}

const float kAccent[3] = {0.62f, 0.86f, 0.48f};   // nanosuit HUD green
const float kPlayerColor[CSplitMenu::MaxPlayers][3] =
{
    {1.00f, 0.58f, 0.15f},   // P1 orange
    {0.30f, 0.62f, 1.00f},   // P2 blue
    {0.42f, 0.88f, 0.35f},   // P3 green
    {1.00f, 0.42f, 0.72f},   // P4 pink
};

const char* const kChapters[] = {"CONTACT", "RECOVERY", "RELIC", "ASSAULT", "ONSLAUGHT", "AWAKENING", "CORE", "PARADISE LOST", "EXODUS", "ASCENSION", "RECKONING"};
const char* const kChapterIds[] = {"Contact", "Recovery", "Relic", "Assault", "Onslaught", "Awakening", "Core", "Paradise", "Exodus", "Ascension", "Reckoning"};
const int kChapterCount = 11;
const char* const kDifficulties[] = {"", "EASY", "NORMAL", "HARD", "DELTA"};
const char* const kLayouts[] = {"TOP / BOTTOM", "SIDE BY SIDE", "ACROSS MONITORS"};
const char* const kLayoutIds[] = {"Horizontal", "Vertical", "Monitors"};
// ACROSS MONITORS is switched off until it can be tested on real monitors. To bring it back: true here
// and SeveralMonitors in Code/Launcher/Launcher.cs.
const bool kSeveralMonitors = false;

// XInput, read directly: the menu needs to know which pad pressed a button.
enum : unsigned short
{
    Pad_Up = 0x0001, Pad_Down = 0x0002, Pad_Left = 0x0004, Pad_Right = 0x0008,
    Pad_Start = 0x0010, Pad_Back = 0x0020, Pad_Grab = 0x0200 /* RB, or RT */, Pad_A = 0x1000, Pad_B = 0x2000, Pad_X = 0x4000, Pad_Y = 0x8000,
};
struct SXInputState
{
    DWORD packet;
    WORD buttons;
    BYTE leftTrigger, rightTrigger;
    SHORT lx, ly, rx, ry;
};
using XInputGetStateFn = DWORD(WINAPI*)(DWORD, SXInputState*);
XInputGetStateFn g_xinputGetState = nullptr;

XInputGetStateFn XInput()
{
    if (!g_xinputGetState)
    {
        const char* names[] = {"xinput1_3.dll", "xinput1_4.dll", "xinput9_1_0.dll"};
        for (const char* name : names)
        {
            HMODULE module = GetModuleHandleA(name);
            if (!module) module = LoadLibraryA(name);
            if (module && (g_xinputGetState = reinterpret_cast<XInputGetStateFn>(GetProcAddress(module, "XInputGetState")))) break;
        }
    }
    return g_xinputGetState;
}

string SettingsPath(bool online)
{
    const string folder = SplitScreen::DataFolder();
    if (folder.empty()) return folder;
    SHCreateDirectoryExA(nullptr, folder.c_str(), nullptr);
    return folder + (online ? "\\online.cfg" : "\\splitscreen.cfg");
}

float Now() { return gEnv->pTimer ? SplitScreen::Seconds() : 0.0f; }

// A number or bool in the game's own menu (Flash).
bool FlashTrue(IFlashPlayer* player, const char* name, bool missing)
{
    SFlashVarValue value(false);
    if (!player->GetVariable(name, &value)) return missing;
    switch (value.GetType())
    {
    case SFlashVarValue::eBool: return value.GetBool();
    case SFlashVarValue::eInt: return value.GetInt() != 0;
    case SFlashVarValue::eDouble: return value.GetDouble() != 0;
    default: return missing;
    }
}
}

// SplitArt draws through this.
struct SMenuCanvas : SplitArt::Canvas
{
    const CSplitMenu& menu;
    explicit SMenuCanvas(const CSplitMenu& owner) : menu(owner)
    {
        const int width = gEnv->pRenderer->GetWidth(), height = gEnv->pRenderer->GetHeight();
        if (width > 0 && height > 0) square = height * 800.0f / (width * 600.0f);
    }
    void Rect(float x, float y, float w, float h, const SplitArt::Color& c, float a) override { menu.DrawRect(x, y, w, h, c.r, c.g, c.b, a); }
    void Label(float x, float y, const char* text, float size, const SplitArt::Color& c, float a, bool center) override
    {
        menu.DrawLabelWide(x, y, text, size, square, c.r, c.g, c.b, a, center);
    }
    void Latin(float x, float y, const char* text, float size, const SplitArt::Color& c, float a) override { menu.DrawLatin(x, y, text, size, square, c.r, c.g, c.b, a); }
    // The controllers: Game/Textures/SplitScreen in the mod's folder. Not there: false, and a drawing of ours is taken.
    bool Picture(int which, float x, float y, float w, float h) override
    {
        static const char* const names[] = {"controller-xbox", "controller-playstation", "chat-preview"};
        static int s_textures[3] = {-1, -1, -1};
        if (which < 0 || which > 2) return false;
        int& texture = s_textures[which];
        if (texture < 0)
        {
            char name[64];
            sprintf_s(name, "Textures/SplitScreen/%s.dds", names[which]);
            ITexture* loaded = gEnv->pRenderer->EF_LoadTexture(name, FT_DONT_RESIZE | FT_DONT_STREAM | FT_DONT_RELEASE | FT_STATE_CLAMP, eTT_2D);
            texture = loaded && loaded->GetWidth() > 16 && loaded->GetTextureID() > 0 ? loaded->GetTextureID() : 0;
            CryLogAlways("[SplitScreen] Controller picture %s: %s (%dx%d)", name, texture ? "loaded" : "NOT loaded", loaded ? loaded->GetWidth() : 0, loaded ? loaded->GetHeight() : 0);
        }
        if (!texture) return false;
        gEnv->pRenderer->SetState(GS_BLSRC_SRCALPHA | GS_BLDST_ONEMINUSSRCALPHA | GS_NODEPTHTEST);
        gEnv->pRenderer->Draw2dImage(x, y, w, h, texture, 0, 1, 1, 0, 0, 1, 1, 1, 1);   // pictures stand upside down for it
        return true;
    }
};

void CSplitMenu::Init(IGameFramework* framework)
{
    // In a running game only the keyboard player's window needs it: the button over the game's pause menu, and the mouse.
    m_inGame = SplitScreen::Enabled();
    if (gEnv->pSystem->IsDedicated() || (m_inGame && !SplitScreen::KeyboardPlayer())) return;
    m_framework = framework;
    framework->RegisterListener(this, "splitmenu", FRAMEWORKLISTENERPRIORITY_MENU);
    if (gEnv->pInput)
    {
        gEnv->pInput->AddEventListener(this);
        m_listening = true;
    }
    if (m_inGame) return;
    Load();
    CryLogAlways("[SplitScreen] Menu ready (button, F2 or BACK+START on the main menu)");
}

void CSplitMenu::Shutdown()
{
    SplitChat::Close("the game ends");
    if (!m_framework) return;
    if (m_open) Close();
    SetMouse(false);
    if (m_listening && gEnv->pInput) gEnv->pInput->RemoveEventListener(this);
    m_framework->UnregisterListener(this);
    m_framework = nullptr;
}

bool CSplitMenu::OnMainMenu() const
{
    CFlashMenuObject* menu = g_pGame ? g_pGame->GetMenu() : nullptr;
    return m_framework && menu && menu->IsActive() && !SplitScreen::MenuVideo() && !m_framework->GetClientActor() &&
        !m_framework->GetClientChannel() && !m_framework->IsInLevelLoad();
}

namespace
{
// A short press can fall between two frames when the picture stops for a moment, as when a pad is plugged in.
// While the screen is open, a thread of its own notes every press for the next frame.
volatile LONG g_tapRun = 0;        // goes up when the screen opens and closes; a thread ends when it is not its own any more
volatile LONG g_taps[CSplitMenu::MaxPlayers] = {};
XInputGetStateFn g_tapState = nullptr;

DWORD WINAPI WatchTaps(void* run)
{
    bool first = true;
    WORD last[CSplitMenu::MaxPlayers] = {};
    int wait[CSplitMenu::MaxPlayers] = {};
    while (g_tapRun == LONG(reinterpret_cast<LONG_PTR>(run)))
    {
        for (int i = 0; i < CSplitMenu::MaxPlayers; ++i)
        {
            if (wait[i] > 0) { --wait[i]; continue; }
            SXInputState state = {};
            if (g_tapState(DWORD(i), &state) != ERROR_SUCCESS) { last[i] = 0; wait[i] = 20; continue; }   // asking for a missing pad is slow
            const WORD fresh = first ? 0 : WORD(state.buttons & ~last[i]);
            if (fresh) InterlockedOr(&g_taps[i], fresh);
            last[i] = state.buttons;
        }
        first = false;
        Sleep(10);
    }
    return 0;
}

void StartTaps()
{
    const LONG run = InterlockedIncrement(&g_tapRun);
    for (volatile LONG& taps : g_taps) InterlockedExchange(&taps, 0);
    g_tapState = XInput();
    if (!g_tapState) return;
    if (HANDLE thread = CreateThread(nullptr, 0, &WatchTaps, reinterpret_cast<void*>(LONG_PTR(run)), 0, nullptr)) CloseHandle(thread);
}
}

// ---- Online co-op

namespace
{
// The letter that a key types, whatever the keyboard's language: Windows knows which one lies where.
char KeyLetter(EKeyId key)
{
    static const struct { EKeyId key; unsigned char scan; } keys[] =
    {
        {eKI_1, 0x02}, {eKI_2, 0x03}, {eKI_3, 0x04}, {eKI_4, 0x05}, {eKI_5, 0x06}, {eKI_6, 0x07}, {eKI_7, 0x08}, {eKI_8, 0x09}, {eKI_9, 0x0A}, {eKI_0, 0x0B},
        {eKI_Q, 0x10}, {eKI_W, 0x11}, {eKI_E, 0x12}, {eKI_R, 0x13}, {eKI_T, 0x14}, {eKI_Y, 0x15}, {eKI_U, 0x16}, {eKI_I, 0x17}, {eKI_O, 0x18}, {eKI_P, 0x19},
        {eKI_A, 0x1E}, {eKI_S, 0x1F}, {eKI_D, 0x20}, {eKI_F, 0x21}, {eKI_G, 0x22}, {eKI_H, 0x23}, {eKI_J, 0x24}, {eKI_K, 0x25}, {eKI_L, 0x26},
        {eKI_Z, 0x2C}, {eKI_X, 0x2D}, {eKI_C, 0x2E}, {eKI_V, 0x2F}, {eKI_B, 0x30}, {eKI_N, 0x31}, {eKI_M, 0x32}, {eKI_Semicolon, 0x27},
    };
    static const EKeyId pad[] = {eKI_NP_0, eKI_NP_1, eKI_NP_2, eKI_NP_3, eKI_NP_4, eKI_NP_5, eKI_NP_6, eKI_NP_7, eKI_NP_8, eKI_NP_9};
    for (int i = 0; i < 10; ++i) if (pad[i] == key) return char('0' + i);
    for (const auto& entry : keys)
        if (entry.key == key)
        {
            const UINT typed = MapVirtualKeyA(entry.scan, 1);   // MAPVK_VSC_TO_VK: 'A'-'Z' and '0'-'9' are their own codes
            return (typed >= '0' && typed <= '9') || (typed >= 'A' && typed <= 'Z') ? char(typed) : 0;
        }
    return 0;
}
}

// The online screen has settings of its own (online.cfg) and leaves the split-screen ones as they are.
void CSplitMenu::SetOnline(bool online)
{
    if (online == m_online) return;
    if (online)
    {
        Save();
        m_splitChapter = m_chapter;
        m_online = true;
        m_chapter = 0;
        Load();
        // Saved is the setup of YES, whatever was chosen last.
        m_players = clamp_tpl(m_players, 2, MaxPlayers - 1);
        if (!m_onlineSplit) { m_onlineSplit = true; SetOnlineSplit(false); }
        for (int p = m_players; p < MaxPlayers; ++p) m_padOf[p] = -1;
        if (m_keyboardPlayer > m_players) m_keyboardPlayer = 1;
        return;
    }
    m_online = false;
    m_page = Page_Setup;
    Load();
    m_chapter = m_splitChapter;
}

void CSplitMenu::OpenOnline(int pad)
{
    SetOnline(true);
    Open();
    m_choice = SplitOnline::Choice_Host;
    CryLogAlways("[SplitScreen] Menu: online co-op (pad %d)", pad + 1);
}

void CSplitMenu::SetOnlineSplit(bool split)
{
    if (split != m_onlineSplit)
    {
        if (split)
        {
            m_players = m_splitPlayers;
            m_keyboardPlayer = m_splitKeyboard;
            for (int p = 0; p < MaxPlayers; ++p) m_padOf[p] = m_splitPads[p];
        }
        else
        {
            m_splitPlayers = m_players;
            m_splitKeyboard = m_keyboardPlayer;
            for (int p = 0; p < MaxPlayers; ++p) m_splitPads[p] = m_padOf[p];
        }
    }
    m_onlineSplit = split;
    m_players = split ? clamp_tpl(m_players, 2, MostPlayers()) : 1;
    for (int p = m_players; p < MaxPlayers; ++p) m_padOf[p] = -1;
    if (m_keyboardPlayer > m_players || !split) m_keyboardPlayer = 1;
}

void CSplitMenu::Choose(int choice, int pad)
{
    if (choice == SplitOnline::Choice_Split) { SetOnlineSplit(!m_onlineSplit); return; }
    if (choice == SplitOnline::Choice_Back) { Back(); return; }
    m_joinGame = choice == SplitOnline::Choice_Join;
    // One player: the pad that was used here, beside the keyboard and mouse.
    if (pad >= 0) { if (m_onlineSplit) JoinPad(pad); else m_padOf[0] = pad; }
    m_page = Page_Setup;
    m_row = Row_Start;
    CryLogAlways("[SplitScreen] Menu: online, %s, split-screen %d", m_joinGame ? "join" : "host", m_onlineSplit ? 1 : 0);
    // Nothing to set up for one player who joins: on to the code.
    if (m_joinGame && !m_onlineSplit) Start();
}

void CSplitMenu::Back()
{
    m_messageUntil = 0;
    if (m_page == Page_Lobby) { LobbyInput(0, 0, false, true); return; }
    if (m_online && m_page == Page_Code && m_atAddress)
    {
        if (!SplitOnline::AddressFits(m_address.c_str())) m_address = "";   // half an address is none
        m_atAddress = false;
        m_key = SplitOnline::CodeFits(m_code.c_str()) ? int(SplitOnline::Key_Join) : 0;
        return;
    }
    if (!m_online || m_page == Page_Choice) Close();
    else if (m_page == Page_Code && m_onlineSplit) { m_page = Page_Setup; m_row = Row_Start; }
    else m_page = Page_Choice;
}

// Stays until the next key, or long enough to be read.
void CSplitMenu::ShowTypingMessage(const char* text)
{
    m_message = text;
    m_messageUntil = Now() + 15;
}

void CSplitMenu::TypeLetter(int letter)
{
    const char typed = SplitOnline::Letter(letter, m_atAddress);
    string& text = Typed();
    const size_t most = m_atAddress ? SplitOnline::kAddressLength : SplitOnline::kCodeLength;
    if (!typed || text.size() >= most) return;
    const char one[2] = {typed, 0};
    text += one;
    m_messageUntil = 0;
    if (!m_atAddress && text.size() == most) m_key = SplitOnline::Key_Join;
}

void CSplitMenu::PasteCode()
{
    string text;
    const size_t most = m_atAddress ? SplitOnline::kAddressLength : SplitOnline::kCodeLength;
    if (OpenClipboard(nullptr))
    {
        if (HANDLE data = GetClipboardData(CF_TEXT))
            if (const char* from = static_cast<const char*>(GlobalLock(data)))
            {
                // One digit more than fits is no code but some other number.
                for (int i = 0; i < 64 && from[i] && text.size() <= most; ++i)
                    if (const char letter = SplitOnline::Letter(from[i], m_atAddress)) { const char one[2] = {letter, 0}; text += one; }
                GlobalUnlock(data);
            }
        CloseClipboard();
    }
    m_messageUntil = 0;
    if (m_atAddress ? SplitOnline::AddressFits(text.c_str()) : SplitOnline::CodeFits(text.c_str())) { Typed() = text; m_key = SplitOnline::Key_Join; return; }
    ShowTypingMessage(m_atAddress ? "THE CLIPBOARD HOLDS NO ADDRESS" : "THE CLIPBOARD HOLDS NO CODE OF 6 DIGITS");
}

void CSplitMenu::PressKey(int key)
{
    if (key < SplitOnline::Key_Delete) { TypeLetter(SplitOnline::KeyDigit(key)); return; }
    if (key == SplitOnline::Key_Delete) { string& text = Typed(); if (!text.empty()) text = text.substr(0, text.size() - 1); m_messageUntil = 0; return; }
    if (key == SplitOnline::Key_Paste) { if (m_atAddress) TypeLetter('.'); else PasteCode(); return; }
    if (key == SplitOnline::Key_Back) { Back(); return; }
    if (key == SplitOnline::Key_Address) { m_atAddress = true; m_key = 0; m_messageUntil = 0; return; }
    if (m_atAddress)
    {
        if (!m_address.empty() && !SplitOnline::AddressFits(m_address.c_str())) { ShowTypingMessage("AN ADDRESS HAS FOUR NUMBERS, LIKE 100.64.1.20"); return; }
        Back();
        return;
    }
    if (SplitOnline::CodeFits(m_code.c_str())) { Start(); return; }
    ShowTypingMessage("THE CODE HAS 6 DIGITS");
}

void CSplitMenu::OnlineInput(int up, int side, bool accept, bool back, int pad)
{
    if ((accept || back) && m_navLogs < 60)
    {
        ++m_navLogs;
        CryLogAlways("[SplitScreen] Menu: %s on online page %d, pad %d, %.2f s after opening", accept ? "OK" : "back", int(m_page), pad + 1, Now() - m_openedAt);
    }
    if (m_page == Page_Lobby) { LobbyInput(up, side, accept, back); return; }
    if (m_page == Page_Notice)
    {
        // Back to where it can be tried again; the code is still there.
        if (!accept && !back) return;
        m_page = m_joinGame ? Page_Code : Page_Choice;
        m_key = SplitOnline::Key_Join;
        return;
    }
    if (back) { Back(); return; }
    if (m_page == Page_Code)
    {
        if (up || side) m_key = SplitOnline::KeyMove(m_key, up, side, m_offerAddress && !m_atAddress);
        if (accept) PressKey(m_key);
        return;
    }
    if (up) m_choice = (m_choice + up + SplitOnline::Choice_Count) % SplitOnline::Choice_Count;
    if (side && m_choice == SplitOnline::Choice_Split) SetOnlineSplit(!m_onlineSplit);
    else if (accept) Choose(m_choice, pad);
}

// ---- The lobby

void CSplitMenu::OpenLobby(void* launcher)
{
    if (!m_screenReady) m_screenReady = CreateEventA(nullptr, TRUE, FALSE, "Local\\CrysisSplitScreenReady");
    if (m_screenReady) ResetEvent(m_screenReady);
    m_launcherFirst = !launcher;
    m_launcher = launcher;
    m_lobby = SplitOnline::Lobby();
    m_page = Page_Lobby;
    m_lobbyRow = SplitOnline::Lobby_Start;
    m_lobbySure = m_lobbyAsked = false;
    m_lobbyRead = 0;
    m_lobbyOpened = Now();
    m_messageUntil = 0;
    m_codesRead = -10;
    ReadSave();
    m_lobbyTyping = false;
    m_lobbyLog = SplitChat::Log();
    m_lobbyLast = 0;
    m_lobbySent = 0;
    m_lobbySaid.clear();
    SplitChat::LoadSettings(m_lobbyChat, m_keyboardPlayer);
}

void CSplitMenu::LeaveLobby()
{
    m_lobbyTyping = false;
    if (m_launcher) CloseHandle(m_launcher);
    m_launcher = nullptr;
}

void CSplitMenu::ReadSave()
{
    m_reached = -1;
    m_saveNote = "";
    const string folder = SplitScreen::DataFolder();
    if (folder.empty()) return;
    char tail[16] = ".cfg";
    if (m_save > 1) sprintf_s(tail, "-%d.cfg", m_save);
    const string path = folder + "\\online-progress" + tail;
    FILE* file = fopen(path.c_str(), "r");
    if (!file) return;
    int value = 0;
    if (fscanf(file, "chapter %d", &value) == 1) m_reached = clamp_tpl(value, 0, kChapterCount - 1);
    fclose(file);
    WIN32_FILE_ATTRIBUTE_DATA data = {};
    FILETIME local = {};
    SYSTEMTIME day = {};
    static const char* const months[] = {"JAN", "FEB", "MAR", "APR", "MAY", "JUN", "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"};
    if (GetFileAttributesExA(path.c_str(), GetFileExInfoStandard, &data) && FileTimeToLocalFileTime(&data.ftLastWriteTime, &local) && FileTimeToSystemTime(&local, &day))
        m_saveNote.Format("%d %s %d", int(day.wDay), months[(day.wMonth + 11) % 12], int(day.wYear));
    // Who played it last, as the launcher noted when it began.
    char players[80] = {};
    if (FILE* names = fopen((folder + "\\online-players" + tail).c_str(), "r"))
    {
        if (fgets(players, sizeof(players), names)) players[strcspn(players, "\r\n")] = 0;
        fclose(names);
    }
    if (players[0]) m_saveNote += string("   ") + players;
}

void CSplitMenu::AskLobby(bool begin, bool leave)
{
    const string folder = SplitScreen::DataFolder();
    FILE* file = folder.empty() ? nullptr : fopen((folder + "\\lobby-ask.txt").c_str(), "w");
    if (!file) return;
    fprintf(file, "chapter %d\ndifficulty %d\nsave %d\nbegin %d\nleave %d\nend\n", m_chapter, m_difficulty, m_save, begin ? 1 : 0, leave ? 1 : 0);
    fclose(file);
}

void CSplitMenu::LobbyInput(int up, int side, bool accept, bool back)
{
    using namespace SplitOnline;
    if (m_lobbyAsked) return;
    const bool host = m_lobby.host && m_lobby.state != Lobby::Opening;
    bool leave = back;
    if (m_lobbySure)
    {
        if (!accept && !back) return;
        m_lobbySure = false;
        if (back) return;
        leave = true;
    }
    else if (host)
    {
        if (up) m_lobbyRow = (m_lobbyRow + up + Lobby_Rows) % Lobby_Rows;
        if (accept && !side && m_lobbyRow < Lobby_Start) side = 1;
        if (side && m_lobbyRow < Lobby_Start)
        {
            if (m_lobbyRow == Lobby_Save)
            {
                m_save = (m_save - 1 + side + 4) % 4 + 1;
                ReadSave();
                m_chapter = m_reached < 0 ? 0 : m_reached;
            }
            else if (m_lobbyRow == Lobby_Chapter) m_chapter = (m_chapter + side + kChapterCount) % kChapterCount;
            else m_difficulty = (m_difficulty - 1 + side + 4) % 4 + 1;
            AskLobby(false, false);
            return;
        }
        if (accept && m_lobbyRow == Lobby_Start)
        {
            m_lobbyAsked = true;
            AskLobby(true, false);
            Save();
            CryLogAlways("[SplitScreen] Menu: the lobby begins, %d players, save %d, %s", m_lobby.Count(), m_save, kChapterIds[m_chapter]);
            return;
        }
        leave = back || (accept && m_lobbyRow == Lobby_Leave);
        // Others are in: once more.
        if (leave && (m_lobby.Count() > m_players)) { m_lobbySure = true; m_lobbyRow = Lobby_Leave; return; }
    }
    else leave = back || (accept && m_lobby.state != Lobby::Opening);
    if (!leave) return;
    CryLogAlways("[SplitScreen] Menu: the lobby is left");
    AskLobby(false, true);
    Save();
    // Still looking for the host: it does not read the answer yet.
    if (m_launcher && m_lobby.state == Lobby::Opening) TerminateProcess(m_launcher, 0);
    LeaveLobby();
    m_page = m_joinGame ? Page_Code : Page_Choice;
}

void CSplitMenu::UpdateLobby()
{
    using namespace SplitOnline;
    if (Now() - m_lobbyRead < 0.2f) return;
    m_lobbyRead = Now();
    UpdateLobbyChat();
    const Lobby::EState before = m_lobby.state;
    const string folder = SplitScreen::DataFolder();
    if (FILE* file = folder.empty() ? nullptr : fopen((folder + "\\lobby.cfg").c_str(), "r"))
    {
        char text[1024] = {};
        text[fread(text, 1, sizeof(text) - 1, file)] = 0;
        fclose(file);
        ReadLobby(text, m_lobby);
    }
    // After a game the launcher was there first: its number is in the file.
    if (!m_launcher && m_lobby.launcher) m_launcher = OpenProcess(SYNCHRONIZE | PROCESS_TERMINATE, FALSE, DWORD(m_lobby.launcher));
    if (before == Lobby::Opening && m_lobby.state != Lobby::Opening)
    {
        m_joinGame = !m_lobby.host;
        m_codesRead = -10;
        if (m_lobby.host)
        {
            m_save = m_lobby.save;
            m_difficulty = m_lobby.difficulty;
            ReadSave();
            // Back from a game: on with the chapter it has reached.
            m_chapter = m_launcherFirst && m_reached >= 0 ? m_reached : m_lobby.chapter;
            AskLobby(false, false);
        }
    }
    if (m_lobby.state == Lobby::Begun)
    {
        // The launcher's dark screen comes, then this window goes (Update).
        LeaveLobby();
        m_startedAt = Now();
        return;
    }
    const bool gone = m_launcher ? WaitForSingleObject(m_launcher, 0) == WAIT_OBJECT_0 : Now() - m_lobbyOpened > 20;
    if (!gone) return;
    CryLogAlways("[SplitScreen] Menu: the launcher of the lobby has ended");
    LeaveLobby();
    m_page = m_joinGame ? Page_Code : Page_Choice;
    if (!ReadNotice()) { m_notice = "The lobby was closed."; m_page = Page_Notice; }
}

void CSplitMenu::DrawLobby()
{
    using namespace SplitOnline;
    LobbyView view;
    view.lobby = m_lobby;
    view.selected = m_lobbyRow;
    view.sure = m_lobbySure;
    view.time = Now();
    const int codes = m_lobby.host ? ReadCodes() : 0;
    view.code = m_hostCode.c_str();
    for (int i = 0; i < codes; ++i) view.networks[i] = m_networks[i].c_str();
    string save, message;
    save.Format("%d:  %s", m_save, m_reached < 0 ? "NEW GAME" : kChapters[m_reached]);
    view.save = save.c_str();
    view.saveNote = m_reached < 0 ? "EMPTY" : m_saveNote.c_str();
    const int chapter = m_lobby.host ? m_chapter : m_lobby.chapter;
    view.chapter = kChapters[chapter];
    if (m_lobby.host && m_reached >= 0) view.chapterNote = chapter == m_reached ? "CONTINUE WHERE YOU LEFT OFF" : "THE SAVE THEN GOES ON FROM HERE";
    view.difficulty = kDifficulties[m_lobby.host ? m_difficulty : m_lobby.difficulty];
    if (m_lobby.state == Lobby::Opening)
    {
        char code[16];
        Spaced(m_code.c_str(), code);
        if (m_launcherFirst) message = "BACK TO THE LOBBY";
        else if (m_joinGame) message.Format("LOOKING FOR THE GAME %s", code);
        else message = "OPENING THE LOBBY";
    }
    else if (m_lobbyAsked) message = "STARTING...";
    else if (Now() < m_messageUntil) message = m_message;
    view.message = message.c_str();
    SMenuCanvas canvas(*this);
    LobbyPage(canvas, view);
    if (m_lobby.state != Lobby::Opening) DrawLobbyChat();
}

// Once after the start of the menu: "join <text>" or "host <text>".
bool CSplitMenu::ReadNotice()
{
    m_noticeRead = true;
    const string folder = SplitScreen::DataFolder();
    if (folder.empty()) return false;
    const string path = folder + "\\online-notice.txt";
    FILE* file = fopen(path.c_str(), "r");
    if (!file) return false;
    char text[600] = {};
    const bool read = fgets(text, sizeof(text), file) != nullptr && strlen(text) > 5;
    fclose(file);
    DeleteFileA(path.c_str());
    if (!read) return false;
    OpenOnline(-1);
    m_joinGame = !strncmp(text, "join", 4);
    m_notice = text + 5;
    // "No game with the code ... was found": the address typed by hand is the way out.
    m_offerAddress = m_offerAddress || !strncmp(text, "join No game", 12);
    m_page = Page_Notice;
    CryLogAlways("[SplitScreen] Menu: %s", m_notice.c_str());
    return true;
}

int CSplitMenu::ButtonAt(float x, float y) const
{
    return SplitArt::MainButtonArea().Has(x, y) ? 0 : !m_inGame && SplitOnline::ButtonArea().Has(x, y) ? 1 : -1;
}

// The code of the game that this PC hosts and its addresses, as the launcher noted them: "code address network". How many.
int CSplitMenu::ReadCodes()
{
    if (Now() - m_codesRead > 3)
    {
        m_codesRead = Now();
        m_hostCode = "";
        for (int i = 0; i < 3; ++i) m_networks[i] = "";
        const string folder = SplitScreen::DataFolder();
        if (FILE* file = folder.empty() ? nullptr : fopen((folder + "\\online.txt").c_str(), "r"))
        {
            char line[256], code[32], address[32], network[96];
            for (int i = 0; i < 3 && fgets(line, sizeof(line), file); ++i)
            {
                network[0] = 0;
                if (sscanf(line, "%31s %31s %95[^\r\n]", code, address, network) < 2) break;
                m_hostCode = code;
                m_networks[i].Format("%s   (%s)", address, network);
            }
            fclose(file);
        }
    }
    int count = 0;
    while (count < 3 && !m_networks[count].empty()) ++count;
    return count;
}

// Online co-op, before the game begins: who is here, the code, and START on the host's PC.
void CSplitMenu::DrawGathering()
{
    const SplitScreen::Team& team = SplitScreen::CurrentTeam();
    SplitOnline::Gathering view;
    view.host = team.online == 1;
    view.begun = team.begin;
    view.keyboard = !SplitScreen::PadPlayer();
    view.self = SplitScreen::Player();
    view.away = team.remote;
    view.time = Now();
    for (int p = 0; p < MaxPlayers; ++p) if (team.players[p].in) view.here |= 1u << p;
    const int codes = view.host ? ReadCodes() : 0;
    view.code = m_hostCode.c_str();
    for (int p = 0; p < MaxPlayers; ++p)
    {
        view.names[p] = SplitScreen::PlayerName(p + 1);
        view.pings[p] = SplitScreen::Players().players[p].ping;
    }
    for (int i = 0; i < codes; ++i) view.networks[i] = m_networks[i].c_str();
    unsigned short buttons = 0;
    float x = 0, y = 0;
    if (!SplitScreen::ReadPad(buttons, x, y)) buttons = 0;
    // Pressed and let go again between two frames.
    if (!m_gathering) { m_gathering = true; m_gatherAsked = 0; StartTaps(); }
    unsigned short missed = 0;
    if (const int own = SplitScreen::Pad(); own >= 0 && own < MaxPlayers) missed = static_cast<unsigned short>(InterlockedExchange(&g_taps[own], 0) & ~buttons & ~m_gatherButtons);
    // Held since before the picture was there is no press.
    if (view.host && !view.begun && (((buttons & Pad_Start) && !(m_gatherButtons & Pad_Start)) || (missed & Pad_Start))) SplitScreen::RequestBegin();
    m_gatherButtons = buttons;
    // The pause menu is not there yet: B held for a moment leaves.
    if (!(buttons & Pad_B)) m_gatherLeave = -1;
    else if (m_gatherLeave < 0) m_gatherLeave = Now();
    else if (Now() - m_gatherLeave > 1.0f && m_gatherLeave > 0)     {
        m_gatherLeave = 0;
        // The host ends it for everybody: with others in, a second hold says so.
        if (view.host && ((view.here | view.away) & ~(1u << (view.self - 1))) && Now() >= m_gatherAsked) m_gatherAsked = Now() + 8;
        else SplitScreen::LeaveGame();
        CryLogAlways("[SplitScreen] Waiting screen: B held, %s", m_gatherAsked > Now() ? "asked once" : "leaving");
    }
    view.sure = m_gatherAsked > Now();
    SMenuCanvas canvas(*this);
    SplitOnline::GatherPage(canvas, view);
    if (!view.sure || SplitChat::Typing()) SplitChat::DrawWaiting(canvas);
}

void CSplitMenu::Open()
{
    if (m_open) return;
    m_open = true;
    StartTaps();
    m_dragPad = -1;
    for (SPointer& pointer : m_pointers) pointer = SPointer();
    m_pointersAt = Now();
    m_row = Row_Start;
    m_page = m_online ? Page_Choice : Page_Setup;
    m_openedAt = Now();
    m_navLogs = 0;
    m_mouseFrom = Now() + 0.3f;
    m_message.clear();
    // Nothing else hears the keyboard and mouse while the screen is open.
    m_previousExclusive = gEnv->pInput ? gEnv->pInput->GetExclusiveListener() : nullptr;
    if (gEnv->pInput) gEnv->pInput->SetExclusiveListener(this);
    SplitScreen::SetMenuOpen(true);
    ShowFlashMenu(false);
    // Pads already joined stay; free pads still have to press A.
    for (int i = 0; i < MaxPlayers; ++i) { m_pads[i].previous = m_pads[i].buttons; m_pads[i].waitRest = true; m_pads[i].lastLogged = -1; m_pads[i].restFrom = Now(); }
    ReadButtons();
    m_name.on = false;
    for (int p = 0; p < MaxPlayers; ++p) m_names[p] = SplitScreen::ReadName(p + 1);
    CryLogAlways("[SplitScreen] Menu opened");
    LogScreen("opened");
}

// What the renderer, its window and the text drawing take for the size of the screen: one line whenever something in
// it changes. On test142 all texts were sometimes drawn twice as high (see SetScreen in Launcher.cs).
void CSplitMenu::LogScreen(const char* when)
{
    IRenderer* renderer = gEnv->pRenderer;
    if (!renderer) return;
    int x = 0, y = 0, w = 0, h = 0;
    renderer->GetViewport(&x, &y, &w, &h);
    RECT client = {};
    HWND window = static_cast<HWND>(renderer->GetHWND());
    if (window) GetClientRect(window, &client);
    IFFont* font = gEnv->pCryFont ? gEnv->pCryFont->GetFont("default") : nullptr;
    float text = 0;
    if (font)
    {
        font->Reset();
        font->UseRealPixels(false);
        font->SetSize(vector2f(20, 20));
        font->SetSameSize(false);
        text = font->GetTextSize("PLAYERS").x;
    }
    using AwareFn = BOOL(WINAPI*)();
    static const AwareFn aware = reinterpret_cast<AwareFn>(GetProcAddress(GetModuleHandleA("user32.dll"), "IsProcessDPIAware"));
    string state;
    state.Format("renderer %dx%d, viewport %d,%d %dx%d, 800x600 scales to %.0fx%.0f, window %ldx%ld, screen %dx%d, dpi aware %d, sample text %.0f",
        renderer->GetWidth(), renderer->GetHeight(), x, y, w, h, renderer->ScaleCoordX(800), renderer->ScaleCoordY(600),
        client.right, client.bottom, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN), aware && aware() ? 1 : 0, text);
    static string s_state;
    if (state == s_state) return;
    s_state = state;
    CryLogAlways("[SplitScreen] Screen (%s): %s", when, state.c_str());
}

void CSplitMenu::ShowFlashMenu(bool show)
{
    CFlashMenuObject* menu = g_pGame ? g_pGame->GetMenu() : nullptr;
    CFlashMenuScreen* screen = menu ? menu->GetMenuScreen(CFlashMenuObject::MENUSCREEN_FRONTENDSTART) : nullptr;
    if (screen && screen->IsLoaded() && screen->GetFlashPlayer()) screen->GetFlashPlayer()->SetVisible(show);
}

void CSplitMenu::Close()
{
    if (!m_open) return;
    if (m_controls.IsOpen()) { m_controls.Close(); EndControls(); }
    m_open = false;
    m_name.on = false;
    if (m_page == Page_Lobby && m_startedAt < 0 && !m_leaving) { AskLobby(false, true); LeaveLobby(); }
    m_closedAt = Now();
    InterlockedIncrement(&g_tapRun);
    if (gEnv->pInput && gEnv->pInput->GetExclusiveListener() == this) gEnv->pInput->SetExclusiveListener(m_previousExclusive);
    m_previousExclusive = nullptr;
    SplitScreen::SetMenuOpen(false);
    ShowFlashMenu(true);
    Save();
    if (m_online) SetOnline(false);
    CryLogAlways("[SplitScreen] Menu closed");
}

void CSplitMenu::PollPads()
{
    XInputGetStateFn getState = XInput();
    for (int i = 0; i < MaxPlayers; ++i)
    {
        SPad& pad = m_pads[i];
        pad.previous = pad.buttons;
        SXInputState state = {};
        pad.connected = getState && getState(DWORD(i), &state) == ERROR_SUCCESS;
        pad.buttons = pad.connected ? state.buttons : 0;
        if (pad.connected && state.rightTrigger > (pad.previous & Pad_Grab ? 60 : 110)) pad.buttons |= Pad_Grab;
        const LONG taps = InterlockedExchange(&g_taps[i], 0);
        pad.raw = SplitPads::Raw();
        if (pad.connected)
        {
            pad.raw.buttons = state.buttons; pad.raw.lt = state.leftTrigger; pad.raw.rt = state.rightTrigger;
            pad.raw.lx = state.lx; pad.raw.ly = state.ly; pad.raw.rx = state.rx; pad.raw.ry = state.ry;
        }
        pad.taps = static_cast<unsigned short>(taps & ~state.buttons & ~pad.previous);
        if (m_open && pad.connected) pad.buttons = static_cast<unsigned short>(pad.buttons | (taps & (Pad_Start | Pad_A | Pad_B | Pad_X | Pad_Y)));   // pressed and let go since the last frame
        pad.lx = pad.connected ? state.lx / 32767.0f : 0;
        pad.ly = pad.connected ? state.ly / 32767.0f : 0;
        pad.rx = pad.connected ? state.rx / 32767.0f : 0;
        pad.ry = pad.connected ? state.ry / 32767.0f : 0;
        // Tells a press that never arrived from one that did nothing.
        const unsigned short pressed = static_cast<unsigned short>(pad.buttons & ~pad.previous & (Pad_A | Pad_B | Pad_Start));
        if (m_open && pressed && SplitTest::Enabled())
            CryLogAlways("[SplitTest] PRESS pad %d buttons %04x, noted by the watcher %04x, %.2f s after opening", i + 1, int(pressed), int(taps), Now() - m_openedAt);
        const bool waited = pad.waitRest;
        ReadDirections(pad);
        // What a pad does while the screen opens, for a stick that is still held.
        if (m_open && Now() - m_openedAt < 3 && m_navLogs < 20 && (pad.lastLogged != pad.nowLogged() || waited != pad.waitRest))
        {
            ++m_navLogs;
            pad.lastLogged = pad.nowLogged();
            CryLogAlways("[SplitScreen] Menu: pad %d %s %.2f s after opening, stick %.2f,%.2f buttons %04x waits %d", i + 1, pad.connected ? "on" : "off",
                Now() - m_openedAt, pad.lx, pad.ly, int(pad.buttons), pad.waitRest ? 1 : 0);
        }
    }
}

// D-pad or left stick moves, with key repeat while held. After the screen opened nothing counts until the
// stick was at rest for a moment: it moves the main menu's pointer, and may still be held.
void CSplitMenu::ReadDirections(SPad& pad)
{
    const float now = Now();
    unsigned short direction = pad.buttons & (Pad_Up | Pad_Down | Pad_Left | Pad_Right);
    if (pad.ly > 0.6f) direction |= Pad_Up;
    if (pad.ly < -0.6f) direction |= Pad_Down;
    if (pad.lx < -0.6f) direction |= Pad_Left;
    if (pad.lx > 0.6f) direction |= Pad_Right;
    pad.nav = 0;
    if (pad.waitRest)
    {
        if (direction) pad.restFrom = now;
        if (now - pad.restFrom < 0.3f) return;
        pad.waitRest = false;
    }
    if (!direction) pad.heldDirection = 0;
    else if (direction != pad.heldDirection) { pad.heldDirection = direction; pad.repeatAt = now + 0.4f; pad.nav = direction; }
    else if (now >= pad.repeatAt) { pad.repeatAt = now + 0.12f; pad.nav = direction; }
}

void CSplitMenu::Update()
{
    if (!m_framework) return;
    if (SplitTest::Enabled()) UpdateTestMouse();
    if (!m_inGame) SplitChat::KeepConsoleShut(m_open && m_page == Page_Lobby && m_lobbyTyping);
    if (m_inGame) { UpdateInGame(); return; }
    if (SplitTest::Enabled()) SplitChat::TestMenu();
    if (!m_open) m_windowsClickAt = -1;
    else if (m_windowsClickAt >= 0 && fabsf(m_inputClickAt - m_windowsClickAt) < 0.25f) m_windowsClickAt = -1;
    else if (m_windowsClickAt >= 0 && Now() - m_windowsClickAt > 0.25f)
    {
        m_windowsClickAt = -1;
        CryLogAlways("[SplitScreen] Menu: a click came from Windows only");
        SInputEvent click;
        click.deviceId = eDI_Mouse;
        click.keyId = eKI_Mouse1;
        click.keyName = "mouse1";
        click.state = eIS_Pressed;
        OnInputEvent(click);
        m_dragPad = -1;   // the button may be up again by now
    }
    PollPads();
    const bool mainMenu = OnMainMenu();
    if (SplitTest::Enabled()) LogState(mainMenu);
    if (!m_open)
    {
        if (!mainMenu) { m_teamAsked = false; return; }
        if (!m_noticeRead && ReadNotice()) return;
        if (!m_lobbyShown)
        {
            // After an online game: the launcher holds the lobby open.
            m_lobbyShown = true;
            const ICmdLineArg* back = gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "split_lobby");
            if (back) { OpenOnline(-1); OpenLobby(nullptr); CryLogAlways("[SplitScreen] Menu: back in the lobby"); return; }
        }
        if (m_teamAsked)
        {
            // The button. A pad presses it with A, which moves the mouse: that pad joins right away.
            m_teamAsked = false;
            for (int i = 0; i < MaxPlayers && m_buttonPad < 0; ++i)
                if (m_pads[i].Pressed(Pad_A)) m_buttonPad = i;
            if (m_askOnline) OpenOnline(m_buttonPad);
            else
            {
                Open();
                if (m_buttonPad >= 0) JoinPad(m_buttonPad);
            }
            m_buttonPad = -1;
            return;
        }
        if (!m_buttonPressed) m_buttonPad = -1;
        for (int i = 0; m_buttonPressed && i < MaxPlayers; ++i)
            if (m_pads[i].buttons & Pad_A) m_buttonPad = i;
        for (int i = 0; i < MaxPlayers; ++i)
            if (m_pads[i].connected && (m_pads[i].buttons & Pad_Back) && (m_pads[i].buttons & Pad_Start) &&
                (m_pads[i].Pressed(Pad_Back) || m_pads[i].Pressed(Pad_Start)))
            {
                Open();
                JoinPad(i);
                return;
            }
        return;
    }
    if (m_startedAt >= 0)
    {
        const bool ready = m_screenReady && WaitForSingleObject(m_screenReady, 0) == WAIT_OBJECT_0;
        if (!ready && Now() - m_startedAt < 10) return;
        CryLogAlways("[SplitScreen] Menu closes %.1f s after START (launcher screen %s)", Now() - m_startedAt, ready ? "up" : "not seen");
        m_startedAt = -1;
        m_leaving = true;
        Close();
        gEnv->pSystem->Quit();
        return;
    }
    if (!mainMenu) { Close(); return; }
    if (m_page == Page_Lobby) { UpdateLobby(); if (m_startedAt >= 0) return; }
    const float time = clamp_tpl(Now() - m_pointersAt, 0.0f, 0.1f);
    m_pointersAt = Now();
    if (m_controls.IsOpen())
    {
        // The page belongs to the pad that opened it; with the keyboard, the pad of the player who is shown is seen too.
        int from = m_controlsPad;
        if (from < 0 || !m_pads[from].connected) from = m_padOf[m_controls.Player() - 1];
        const bool on = from >= 0 && m_pads[from].connected;
        m_controlsHost.pad = on ? from : -1;
        UpdateControls(on ? m_pads[from].raw : SplitPads::Raw(), on, on ? m_pads[from].taps : static_cast<unsigned short>(0));
        return;
    }
    for (int i = 0; i < MaxPlayers && m_open && m_startedAt < 0; ++i)
    {
        m_activePad = i;
        const SPad& pad = m_pads[i];
        if (!pad.connected)
        {
            m_pointers[i] = SPointer();
            if (m_name.on && m_namePad == i) m_name.on = false;
            continue;
        }
        if (m_name.on)
        {
            if (i != m_namePad) continue;
            NamePad(pad);
            if (!m_name.on) break;   // this press is none on the page below
            continue;
        }
        int player = -1;
        for (int p = 0; p < MaxPlayers; ++p) if (m_padOf[p] == i) player = p;
        if (m_page != Page_Setup)
        {
            const EPage page = m_page;
            if (page == Page_Lobby && pad.Pressed(Pad_Y) && player >= 0 && player < m_players) { OpenName(player + 1, m_names[player], i); break; }
            if (page == Page_Code && pad.Pressed(Pad_X)) PressKey(SplitOnline::Key_Delete);
            else if (page == Page_Code && pad.Pressed(Pad_Start)) PressKey(SplitOnline::Key_Join);
            else OnlineInput((pad.nav & Pad_Up) ? -1 : (pad.nav & Pad_Down) ? 1 : 0, (pad.nav & Pad_Left) ? -1 : (pad.nav & Pad_Right) ? 1 : 0,
                pad.Pressed(Pad_A), pad.Pressed(Pad_B), i);
            if (m_page != page) break;   // this press is no press on the next page, whoever's pad comes next
            continue;
        }
        if (UpdatePointer(i, player, time)) continue;
        if (player < 0 && (pad.Pressed(Pad_Start) || (pad.Pressed(Pad_A) && m_row != Row_Cancel))) { JoinPad(i); continue; }
        if (pad.Pressed(Pad_X)) { LeavePad(i); continue; }
        if (pad.Pressed(Pad_Y) && player >= 0 && player < m_players) { OpenName(player + 1, m_names[player], i); break; }
        const int up = (pad.nav & Pad_Up) ? -1 : (pad.nav & Pad_Down) ? 1 : 0;
        const int side = (pad.nav & Pad_Left) ? -1 : (pad.nav & Pad_Right) ? 1 : 0;
        // START only ever joins, so that a player whose pad is remembered as joined doesn't start the
        // game for everyone: the game starts with A on START GAME.
        if (pad.Pressed(Pad_Start))
        {
            m_row = Row_Start;
            m_message.Format(SplitButtons::Hint("PAD %d IS IN AS PLAYER %d: PRESS {A} TO START THE GAME"), i + 1, player + 1);
            m_messageUntil = Now() + 4;
            continue;
        }
        if ((up || side || pad.Pressed(Pad_A)) && m_navLogs++ < 40)
            CryLogAlways("[SplitScreen] Menu: pad %d moves %d,%d A=%d %.2f s after opening (stick %.2f,%.2f buttons %04x)", i + 1, side, up, pad.Pressed(Pad_A) ? 1 : 0,
                Now() - m_openedAt, pad.lx, pad.ly, int(pad.buttons));
        Navigate(up, side, pad.Pressed(Pad_A), pad.Pressed(Pad_B));
        if (m_controls.IsOpen()) break;   // this press is none on the page
    }
    m_activePad = -1;
}

// The pointer of one pad. True: its buttons belong to the pointer this time.
bool CSplitMenu::UpdatePointer(int index, int player, float time)
{
    const SPad& pad = m_pads[index];
    SPointer& pointer = m_pointers[index];
    const float now = Now(), push = sqrtf(pad.rx * pad.rx + pad.ry * pad.ry), rest = 0.27f;
    const bool moved = push > rest, pressed = pad.Pressed(Pad_Grab);
    if ((moved || pressed) && !pointer.shown)
    {
        // It starts on the pad's own picture: on the player's view, or in the row of pads.
        pointer.shown = true;
        pointer.x = kMonX + (kMonW - (3 * kChipStep + kChipW)) * 0.5f + index * kChipStep + kChipW * 0.5f;
        pointer.y = kTrayY + kChipH * 0.5f;
        if (player >= 0 && player < m_players)
        {
            float x, y, w, h;
            PlayerRect(player, x, y, w, h);
            pointer.x = x + w * 0.5f;
            pointer.y = y + h * 0.5f;
        }
    }
    if (!pointer.shown) return false;
    if (moved)
    {
        // Slow near the middle, for small steps; the same speed in every direction on every screen shape.
        const float amount = min(1.0f, (push - rest) / (1 - rest)), speed = (60 + 560 * amount * amount) * time / push;
        pointer.x = clamp_tpl(pointer.x + pad.rx * speed * SMenuCanvas(*this).square, 0.0f, 796.0f);
        pointer.y = clamp_tpl(pointer.y - pad.ry * speed, 0.0f, 592.0f);
    }
    if (moved || (pad.buttons & Pad_Grab)) pointer.usedAt = now;
    if (pointer.drag >= 0)
    {
        if (pad.Pressed(Pad_B)) pointer.drag = -1;   // put back
        else if (!(pad.buttons & Pad_Grab)) { DropSetupPad(pointer.drag, pointer.x, pointer.y); pointer.drag = -1; }
        return true;
    }
    if (pressed)
    {
        const int row = RowAt(pointer.x, pointer.y);
        const int name = row < 0 && player >= 0 ? NameAt(pointer.x, pointer.y) : -1;
        if (name >= 0) OpenName(name + 1, m_names[name], index);
        else if (row < 0) pointer.drag = SetupPadAt(pointer.x, pointer.y);
        else if (player >= 0) ClickRow(pointer.x, pointer.y, false);
        CryLogAlways("[SplitScreen] Menu: pad %d's pointer pressed at %.0f,%.0f (row %d, pad %d)", index + 1, pointer.x, pointer.y, row, pointer.drag + 1);
        return true;
    }
    // The left stick and the D-pad go on with the rows.
    if (pad.nav || now - pointer.usedAt > 5) { pointer.shown = false; return false; }
    // A would press the selected row, START GAME at first, although the pointer is on a pad.
    if (player >= 0 && pad.Pressed(Pad_A) && SetupPadAt(pointer.x, pointer.y) >= 0)
    {
        m_message = SplitButtons::Hint("HOLD {RT} TO GRAB A PAD, LET GO TO DROP IT").text;
        m_messageUntil = now + 3;
        return true;
    }
    return false;
}

bool CSplitMenu::Dragged(int pad) const
{
    if (pad < 0) return false;
    if (m_dragPad == pad) return true;
    for (const SPointer& pointer : m_pointers) if (pointer.drag == pad) return true;
    return false;
}

// Dropped on a player: they get this pad, and whoever had it gets theirs.
void CSplitMenu::DropSetupPad(int pad, float x, float y)
{
    for (int p = 0; p < m_players; ++p)
    {
        float px, py, pw, ph;
        PlayerRect(p, px, py, pw, ph);
        if (x < px || x > px + pw || y < py || y > py + ph) continue;
        for (int other = 0; other < MaxPlayers; ++other)
            if (other != p && m_padOf[other] == pad) m_padOf[other] = m_padOf[p];
        m_padOf[p] = pad;
        CryLogAlways("[SplitScreen] Menu: pad %d dragged to player %d", pad + 1, p + 1);
        break;
    }
}

// A setting's value as it stands in its row, with arrows where there is something to choose.
string CSplitMenu::RowText(int row) const
{
    string value;
    if (m_online && m_joinGame && (row == Row_Chapter || row == Row_Difficulty)) return "THE HOST CHOOSES";
    if (m_online && !m_onlineSplit && row == Row_Players) return "1";
    switch (row)
    {
    case Row_Players: value.Format("%d", m_players); break;
    case Row_Layout: value = ScreenShape() < 1 && !kSeveralMonitors ? "TOP TO BOTTOM" : m_players < 3 || m_layout == 2 ? kLayouts[m_layout] : kSeveralMonitors ? "ONE MONITOR" : m_players == 3 ? "3 VIEWS" : "4 QUARTERS"; break;
    case Row_Keyboard: if (m_keyboardPlayer) value.Format("PLAYER %d", m_keyboardPlayer); else value = "NOBODY (PADS ONLY)"; break;
    case Row_Chapter: value.Format("%d  %s", m_chapter + 1, kChapters[m_chapter]); break;
    case Row_Difficulty: value = kDifficulties[m_difficulty]; break;
    case Row_Subtitles: value = m_subtitles == 0 ? "OFF" : m_subtitles == 1 ? "ON" : "CUTSCENES ONLY"; break;
    case Row_Sound: value = m_soundPlayer1Only ? "PLAYER 1 ONLY" : "ALL PLAYERS"; break;
    case Row_Buttons: value = m_buttons == 2 ? "EACH PLAYER'S OWN" : SplitButtons::StyleName(m_buttons); break;
    case Row_Tags: value = m_tags ? "ON" : "OFF"; break;
    }
    // No arrows where there is nothing to choose.
    const bool fixed = row == Row_Layout && (m_players >= 3 || ScreenShape() < 1) && !kSeveralMonitors;
    return fixed ? value : string("<  ") + value + "  >";
}

void CSplitMenu::ClickRow(float x, float y, bool back)
{
    const int row = RowAt(x, y);
    if (row < 0) return;
    m_row = row;
    if (row >= Row_Start) { Activate(row); return; }
    // Left of the value's middle is "<" (back), the rest ">" (forward); right click goes back.
    float rx, ry, rw, rh;
    RowRect(row, rx, ry, rw, rh);
    const float middle = SplitArt::ArrowMiddle(RowText(row).c_str(), rx + 12, 19, min(SMenuCanvas(*this).square, 1.0f));
    Change(row, back || x < middle ? -1 : 1);
}

void CSplitMenu::LogState(bool mainMenu)
{
    static const char* const rows[] = {"PLAYERS", "SCREEN", "KEYBOARD", "CHAPTER", "DIFFICULTY", "SUBTITLES", "SOUND", "BUTTONS", "TAGS", "START", "CONTROLS", "CANCEL"};
    string state;
    if (!m_open) state.Format("open=0 mainmenu=%d", mainMenu ? 1 : 0);
    else
    {
        string pads, connected;
        for (int p = 0; p < MaxPlayers; ++p)
        {
            char value[16];
            sprintf_s(value, "%s%d", p ? "," : "", m_padOf[p]);
            pads += value;
            connected += m_pads[p].connected ? "1" : "0";
        }
        state.Format("open=1 row=%s players=%d screen=%s keyboard=%d chapter=%s difficulty=%s subtitles=%d sound1=%d tags=%d pads=%s connected=%s message=\"%s\"",
            m_row >= 0 && m_row < int(sizeof(rows) / sizeof(rows[0])) ? rows[m_row] : "?", m_players, kLayoutIds[m_layout], m_keyboardPlayer,
            kChapterIds[m_chapter], kDifficulties[m_difficulty], m_subtitles, m_soundPlayer1Only ? 1 : 0, m_tags ? 1 : 0, pads.c_str(), connected.c_str(),
            Now() < m_messageUntil ? m_message.c_str() : "");
    }
    if (m_open && m_online)
    {
        string online;
        online.Format(" online=%s page=%s split=%d choice=%d key=%d code=%s address=%s%s", m_joinGame ? "join" : "host", m_page == Page_Choice ? "choice" : m_page == Page_Code ? "code" : m_page == Page_Notice ? "notice" : m_page == Page_Lobby ? "lobby" : "setup",
            m_onlineSplit ? 1 : 0, m_choice, m_key, m_code.c_str(), m_address.empty() ? "-" : m_address.c_str(), m_atAddress ? " typing=address" : "");
        state += online;
        if (m_page == Page_Lobby)
        {
            online.Format(" lobby=%s host=%d in=%d here=%u row=%d save=%d reached=%d sure=%d names=%s,%s,%s,%s", m_lobby.state == SplitOnline::Lobby::Opening ? "opening" : m_lobby.state == SplitOnline::Lobby::Open ? "open" : "begun",
                m_lobby.host ? 1 : 0, m_lobby.Count(), m_lobby.here, m_lobbyRow, m_save, m_reached, m_lobbySure ? 1 : 0, m_lobby.players[0].name, m_lobby.players[1].name, m_lobby.players[2].name, m_lobby.players[3].name);
            state += online;
        }
    }
    if (state == m_loggedState) return;
    m_loggedState = state;
    CryLogAlways("[SplitTest] MENU %s", state.c_str());
}

void CSplitMenu::Navigate(int up, int side, bool accept, bool back)
{
    if (up) m_row = (m_row + up + Row_Count) % Row_Count;
    if (side && m_row < Row_Start) Change(m_row, side);
    if (side && m_row >= Row_Start) m_row = Row_Start + (m_row - Row_Start + side + 3) % 3;
    if (accept) Activate(m_row);
    else if (back) Back();
}

void CSplitMenu::Change(int row, int direction)
{
    switch (row)
    {
    case Row_Players:
        m_players = (m_players - 1 + direction + MostPlayers()) % MostPlayers() + 1;
        for (int p = m_players; p < MaxPlayers; ++p) m_padOf[p] = -1;
        if (m_keyboardPlayer > m_players) m_keyboardPlayer = 1;
        break;
    case Row_Layout:
        // With three or four players the first two are the same.
        if (!kSeveralMonitors) { if (m_players < 3 && ScreenShape() >= 1) m_layout = m_layout ? 0 : 1; }
        else if (m_players >= 3) m_layout = m_layout == 2 ? 0 : 2;
        else m_layout = (m_layout + direction + 3) % 3;
        break;
    case Row_Keyboard: m_keyboardPlayer = (m_keyboardPlayer + direction + m_players + 1) % (m_players + 1); break;
    case Row_Chapter: if (m_online && m_joinGame) break; m_chapter = (m_chapter + direction + kChapterCount) % kChapterCount; break;
    case Row_Difficulty: if (m_online && m_joinGame) break; m_difficulty = (m_difficulty - 1 + direction + 4) % 4 + 1; break;
    case Row_Subtitles: m_subtitles = (m_subtitles + direction + 3) % 3; break;
    case Row_Sound: m_soundPlayer1Only = !m_soundPlayer1Only; break;
    case Row_Buttons: ChangeButtons(direction); break;
    case Row_Tags: m_tags = !m_tags; break;
    }
}

void CSplitMenu::Activate(int row)
{
    if (row == Row_Start) Start();
    else if (row == Row_Controls)
    {
        // Whoever presses it sees their own.
        int player = m_keyboardPlayer > 0 ? m_keyboardPlayer : 1;
        for (int p = 0; p < m_players && m_activePad >= 0; ++p) if (m_padOf[p] == m_activePad) player = p + 1;
        OpenControls(player, m_activePad);
    }
    else if (row == Row_Cancel) Back();
    else Change(row, 1);
}

void CSplitMenu::JoinPad(int pad)
{
    for (int p = 0; p < MaxPlayers; ++p) if (m_padOf[p] == pad) return;
    // A player with nothing to play with first, then one whose saved pad is not there (pads change
    // numbers when they are plugged in again), then the keyboard player, then one more player.
    int slot = -1;
    for (int p = 0; p < m_players && slot < 0; ++p)
        if (m_padOf[p] < 0 && m_keyboardPlayer != p + 1) slot = p;
    for (int p = 0; p < m_players && slot < 0; ++p)
        if (m_padOf[p] >= 0 && !m_pads[m_padOf[p]].connected) slot = p;
    for (int p = 0; p < m_players && slot < 0; ++p)
        if (m_padOf[p] < 0) slot = p;
    if (slot < 0 && m_players < MostPlayers()) slot = m_players++;
    if (slot < 0) { m_message = !m_online ? "ALL FOUR PLAYERS ARE TAKEN" : m_onlineSplit ? "AT MOST 3 PLAYERS HERE: ONE PLACE IS FOR ANOTHER PC" : "ONE PLAYER ON THIS PC. FOR MORE, GO BACK AND CHOOSE SPLITSCREEN YES"; m_messageUntil = Now() + 3; return; }
    m_padOf[slot] = pad;
    CryLogAlways("[SplitScreen] Menu: pad %d joined as player %d", pad + 1, slot + 1);
}

void CSplitMenu::LeavePad(int pad)
{
    for (int p = 0; p < MaxPlayers; ++p)
        if (m_padOf[p] == pad)
        {
            m_padOf[p] = -1;
            CryLogAlways("[SplitScreen] Menu: pad %d left player %d", pad + 1, p + 1);
        }
}

bool CSplitMenu::HasInput(int player) const
{
    return m_keyboardPlayer == player + 1 || (m_padOf[player] >= 0 && m_pads[m_padOf[player]].connected);
}

// BUTTON NAMES on the setup screen: for everybody on this PC, or as each player has chosen for themselves.
void CSplitMenu::ReadButtons()
{
    for (int p = 0; p < MaxPlayers; ++p) m_ownButtons[p] = SplitScreen::ReadButtons(p + 1);
    m_buttons = m_ownButtons[0];
    for (int style : m_ownButtons) if (style != m_buttons) { m_buttons = 2; break; }
    m_buttonsMixed = m_buttons == 2;
    SplitButtons::Current() = m_buttons == 1 ? 1 : 0;
}
void CSplitMenu::ChangeButtons(int direction)
{
    const int count = m_buttonsMixed ? 3 : 2;
    m_buttons = (m_buttons + direction + count) % count;
    for (int p = 0; p < MaxPlayers; ++p) SplitScreen::WriteButtons(p + 1, m_buttons == 2 ? m_ownButtons[p] : m_buttons);
    SplitButtons::Current() = m_buttons == 1 ? 1 : 0;
    CryLogAlways("[SplitScreen] Menu: button names %s", RowText(Row_Buttons).c_str());
}

int CSplitMenu::Joined() const
{
    int joined = 0;
    for (int p = 0; p < m_players; ++p) if (HasInput(p)) ++joined;
    return joined;
}

void CSplitMenu::Start()
{
    const int joined = Joined();
    if (!joined)
    {
        m_message = SplitButtons::Hint("NOBODY HAS JOINED YET: PRESS {START} ON A CONTROLLER").text;
        CryLogAlways("[SplitScreen] Menu: START GAME, but nobody has joined");
        m_messageUntil = Now() + 4;
        return;
    }
    if (m_online && m_joinGame && m_page == Page_Setup) { m_page = Page_Code; m_key = SplitOnline::CodeFits(m_code.c_str()) ? int(SplitOnline::Key_Join) : 0; return; }
    // Free places, and players whose saved pad is off, are left out: the game starts with those who joined, the others can join later.
    if (joined < m_players)
    {
        int next = 0, keyboard = 0;
        for (int p = 0; p < m_players; ++p)
        {
            if (!HasInput(p)) continue;
            if (m_keyboardPlayer == p + 1) keyboard = next + 1;
            m_padOf[next++] = m_padOf[p];
        }
        for (int p = next; p < MaxPlayers; ++p) m_padOf[p] = -1;
        CryLogAlways("[SplitScreen] Menu: %d of %d players joined, starting with them", joined, m_players);
        m_players = joined;
        m_keyboardPlayer = keyboard;
    }
    if (m_layout == 2 && m_players > 1 && GetSystemMetrics(SM_CMONITORS) < 2)
    {
        m_message = "THIS SCREEN SETTING NEEDS AT LEAST TWO MONITORS";
        m_messageUntil = Now() + 4;
        return;
    }
    if (!m_screenReady) m_screenReady = CreateEventA(nullptr, TRUE, FALSE, "Local\\CrysisSplitScreenReady");
    if (m_screenReady) ResetEvent(m_screenReady);
    Save();
    char exe[MAX_PATH] = {};
    GetModuleFileNameA(nullptr, exe, MAX_PATH);
    string root = exe;
    for (int up = 0; up < 2; ++up) { const size_t slash = root.rfind('\\'); if (slash != string::npos) root = root.substr(0, slash); }
    string pads;
    for (int p = 0; p < m_players; ++p) 
    {
        // "x" for no pad.
        if (p) pads += ",";
        if (m_padOf[p] < 0) { pads += "x"; continue; }
        char value[8];
        sprintf(value, "%d", m_padOf[p]);
        pads += value;
    }
    string command;
    command.Format("\"%s\\Mods\\CrysisCoop\\Bin64\\CrysisCoopLauncher.exe\" "
        "-Players %d -Layout %s -Chapter %s -Difficulty %d -KeyboardPlayer %d -Pads %s -Subtitles %d -WaitForPid %lu%s%s",
        root.c_str(), m_players, kLayoutIds[m_layout], kChapterIds[m_chapter], m_difficulty, m_keyboardPlayer, pads.c_str(), m_subtitles,
        GetCurrentProcessId(), m_soundPlayer1Only ? " -SoundPlayer1Only" : "", m_tags ? " -TeammateTags" : "");
    if (m_online)
    {
        string more;
        more.Format("%s%s -Lobby -Save %d", m_joinGame ? " -Join " : " -Host", m_joinGame ? m_code.c_str() : "", m_save);
        command += more;
        // Of the last time.
        const string folder = SplitScreen::DataFolder();
        for (const char* old : {"\\lobby.cfg", "\\lobby-ask.txt", "\\lobby-chat.cfg", "\\lobby-chat-ask.txt", "\\online-notice.txt"}) DeleteFileA((folder + old).c_str());
    }
    if (m_online && m_joinGame && SplitOnline::AddressFits(m_address.c_str())) command += string(" -Address ") + m_address;
    if (SplitTest::Enabled()) command += " -TestHelpers";
    CryLogAlways("[SplitScreen] Menu START: %s", command.c_str());
    STARTUPINFOA startup = {sizeof(startup)};
    PROCESS_INFORMATION process = {};
    std::vector<char> line(command.begin(), command.end());
    line.push_back(0);
    if (!CreateProcessA(nullptr, line.data(), nullptr, nullptr, FALSE, 0, nullptr, root.c_str(), &startup, &process))
    {
        m_message.Format("COULD NOT START THE LAUNCHER (ERROR %lu)", GetLastError());
        m_messageUntil = Now() + 5;
        return;
    }
    CloseHandle(process.hThread);
    if (m_online) { OpenLobby(process.hProcess); return; }
    CloseHandle(process.hProcess);
    // The launcher waits for this window to close, then opens one per player. The window goes once
    // the launcher's dark screen is there (Update), so the desktop never shows in between.
    m_startedAt = Now();
}

void CSplitMenu::Load()
{
    for (int p = 0; p < MaxPlayers; ++p) m_padOf[p] = p < 2 ? p : -1;
    LoadProgress();
    // Never chosen yet: two views have the better shape side by side on a very wide monitor.
    m_layout = ScreenShape() >= 2.1f ? 1 : 0;
    FILE* file = fopen(SettingsPath(m_online).c_str(), "r");
    if (!file) return;
    char key[64] = {};
    int value = 0;
    while (fscanf(file, "%63s", key) == 1)
    {
        if (!strcmp(key, "address"))
        {
            char address[32] = {};
            if (fscanf(file, "%31s", address) != 1) break;
            m_address = SplitOnline::AddressFits(address) ? address : "";
            m_offerAddress = m_offerAddress || !m_address.empty();
            continue;
        }
        if (!strcmp(key, "code"))
        {
            char code[32] = {};
            if (fscanf(file, "%31s", code) == 1 && SplitOnline::CodeFits(code)) m_code = code;
            break;
        }
        if (fscanf(file, "%d", &value) != 1) break;
        if (!strcmp(key, "players")) m_players = clamp_tpl(value, 1, int(MaxPlayers));
        else if (!strcmp(key, "layout")) m_layout = value == 2 && !kSeveralMonitors ? 0 : clamp_tpl(value, 0, 2);
        else if (!strcmp(key, "keyboard")) m_keyboardPlayer = clamp_tpl(value, 0, int(MaxPlayers));
        else if (!strcmp(key, "chapter")) m_chapter = clamp_tpl(value, 0, kChapterCount - 1);
        else if (!strcmp(key, "difficulty")) m_difficulty = clamp_tpl(value, 1, 4);
        else if (!strcmp(key, "sound1")) m_soundPlayer1Only = value != 0;
        else if (!strcmp(key, "tags")) m_tags = value != 0;
        else if (!strcmp(key, "save")) m_save = clamp_tpl(value, 1, 4);
        else if (!strcmp(key, "onlinesplit")) m_onlineSplit = value != 0;
        else if (!strcmp(key, "subtitles")) m_subtitles = clamp_tpl(value, 0, 2);
        else if (!strncmp(key, "pad", 3) && key[3] >= '1' && key[3] <= '4') m_padOf[key[3] - '1'] = clamp_tpl(value, -1, 3);
    }
    fclose(file);
    if (m_keyboardPlayer > m_players) m_keyboardPlayer = 1;
    if (m_online) ReadSave();
    // The team continues where the last session got to.
    if (m_reached >= 0) m_chapter = m_reached;
}

void CSplitMenu::LoadProgress()
{
    m_reached = -1;
    string path = SettingsPath(m_online);
    path = path.substr(0, path.rfind('\\') + 1) + (m_online ? "online-progress.cfg" : "progress.cfg");
    FILE* file = fopen(path.c_str(), "r");
    if (!file) return;
    int value = 0;
    if (fscanf(file, "chapter %d", &value) == 1) m_reached = clamp_tpl(value, 0, kChapterCount - 1);
    fclose(file);
}

void CSplitMenu::Save() const
{
    // Online with NO: the setup of YES is kept for the next time.
    const bool kept = m_online && !m_onlineSplit;
    string text, line;
    text.Format("players %d\nlayout %d\nkeyboard %d\nchapter %d\ndifficulty %d\nsound1 %d\nsubtitles %d\ntags %d\n",
        kept ? m_splitPlayers : m_players, m_layout, kept ? m_splitKeyboard : m_keyboardPlayer, m_chapter, m_difficulty, m_soundPlayer1Only ? 1 : 0, m_subtitles, m_tags ? 1 : 0);
    for (int p = 0; p < MaxPlayers; ++p) { line.Format("pad%d %d\n", p + 1, kept ? m_splitPads[p] : m_padOf[p]); text += line; }
    if (m_online) { line.Format("onlinesplit %d\nsave %d\naddress %s\ncode %s\n", m_onlineSplit ? 1 : 0, m_save, SplitOnline::AddressFits(m_address.c_str()) ? m_address.c_str() : "-", m_code.c_str()); text += line; }
    const string path = SettingsPath(m_online);
    if (!path.empty()) SplitScreen::SaveText(path, text);
}

// The click on our menu button reaches us twice: from Windows' messages, which open the screen, and a
// moment later from the input system, where it would press whatever lies under the pointer by then.
bool CSplitMenu::StrayClick(const SInputEvent& event) const
{
    return Now() < m_mouseFrom && (event.keyId == eKI_Mouse1 || event.keyId == eKI_Mouse2);
}

// The same click by Windows' messages while the screen is open. The input system can miss one, such as the click that
// brings the window to the front; test169 lost the first click on the setup screen.
void CSplitMenu::WindowsClick(EHARDWAREMOUSEEVENT event)
{
    // The game makes such events from pads too: only with the real button down.
    if (m_open && event == HARDWAREMOUSEEVENT_LBUTTONDOWN && GetKeyState(VK_LBUTTON) < 0 && Now() >= m_mouseFrom) m_windowsClickAt = Now();
}

bool CSplitMenu::OnInputEvent(const SInputEvent& event)
{
    if (!m_framework) return false;
    if (event.keyId == eKI_Mouse1 && event.state == eIS_Pressed) m_inputClickAt = Now();
    if ((m_open || m_mouseShown) && StrayClick(event))
    {
        if (SplitTest::Enabled()) CryLogAlways("[SplitTest] MENU click of the opening button ignored");
        return true;
    }
    if (m_inGame)
    {
        if (SplitChat::Typing()) return SplitChat::OnKey(event);
        if (SplitScreen::LobbyWaiting() && SplitScreen::CurrentTeam().online == 1 && event.state == eIS_Pressed && (event.keyId == eKI_Enter || event.keyId == eKI_NP_Enter))
        {
            if (!SplitScreen::CurrentTeam().begin) SplitScreen::RequestBegin();
            return true;
        }
        if (!m_mouseShown && SplitChat::OnKey(event)) return true;
        if (m_mouseShown) { if (m_team) TeamKey(event); else PauseKey(event); return true; }
        if (event.keyId == eKI_F2 && event.state == eIS_Pressed && !m_paused && m_framework->GetClientActor() && !SplitScreen::CinemaOn() && !SplitScreen::LobbyWaiting())
        {
            m_teamAsked = true;
            return true;
        }
        return false;
    }
    if (!m_open)
    {
        if (event.keyId == eKI_F2 && event.state == eIS_Pressed && OnMainMenu()) { Open(); return true; }
        return false;
    }
    if (m_startedAt >= 0) return true;
    if (event.deviceId == eDI_XI) return true; // pads are read directly
    if (event.keyId == eKI_Mouse1 && event.state == eIS_Released && m_dragPad >= 0)
    {
        float x = 0, y = 0;
        if (MousePosition(x, y)) DropSetupPad(m_dragPad, x, y);
        m_dragPad = -1;
        return true;
    }
    if (m_page == Page_Lobby && !m_name.on && LobbyChatKey(event)) return true;
    if (event.state != eIS_Pressed) return true;
    if (m_controls.IsOpen()) { ControlsKey(event); return true; }
    if (m_name.on) { NameKey(event); return true; }
    if (m_navLogs++ < 40) CryLogAlways("[SplitScreen] Menu: key %d (%s) %.2f s after opening", int(event.keyId), event.keyName.c_str(), Now() - m_openedAt);
    if (m_page != Page_Setup)
    {
        const bool typing = m_page == Page_Code;
        if (m_page == Page_Lobby && event.keyId == eKI_N && m_keyboardPlayer > 0 && m_keyboardPlayer <= m_players) { OpenName(m_keyboardPlayer, m_names[m_keyboardPlayer - 1], m_padOf[m_keyboardPlayer - 1]); return true; }
        if (typing && event.keyId == eKI_V && (event.modifiers & eMM_Ctrl)) { PasteCode(); return true; }
        if (typing && m_atAddress && (event.keyId == eKI_Period || event.keyId == eKI_NP_Period || event.keyId == eKI_Comma)) { TypeLetter('.'); return true; }
        if (const char typed = typing ? KeyLetter(event.keyId) : 0) { TypeLetter(typed); return true; }
        switch (event.keyId)
        {
        case eKI_Up: OnlineInput(-1, 0, false, false, -1); break;
        case eKI_Down: OnlineInput(1, 0, false, false, -1); break;
        case eKI_Left: OnlineInput(0, -1, false, false, -1); break;
        case eKI_Right: OnlineInput(0, 1, false, false, -1); break;
        // With the keyboard the letters are typed: ENTER joins, unless another button was chosen.
        case eKI_Enter: case eKI_NP_Enter: if (typing && m_key < SplitOnline::Key_Delete) PressKey(SplitOnline::Key_Join); else OnlineInput(0, 0, true, false, -1); break;
        case eKI_Space: OnlineInput(0, 0, true, false, -1); break;
        case eKI_Backspace: if (typing) PressKey(SplitOnline::Key_Delete); else Back(); break;
        case eKI_Escape: OnlineInput(0, 0, false, true, -1); break;
        case eKI_Mouse1:
        {
            float x = 0, y = 0;
            if (m_page == Page_Notice) { OnlineInput(0, 0, true, false, -1); break; }
            if (m_page == Page_Lobby)
            {
                if (m_lobbySure || m_lobbyAsked || !MousePosition(x, y)) break;
                const bool host = m_lobby.host && m_lobby.state != SplitOnline::Lobby::Opening;
                const int row = m_lobby.state == SplitOnline::Lobby::Opening ? -1 : SplitOnline::LobbyAt(x, y, host);
                if (row < 0) break;
                m_lobbyRow = row;
                if (row < SplitOnline::Lobby_Start) LobbyInput(0, x < SplitOnline::LobbyArea(row).CenterX() ? -1 : 1, false, false); else LobbyInput(0, 0, true, false);
                break;
            }
            if (!MousePosition(x, y)) break;
            if (typing) { const int at = SplitOnline::KeyAt(x, y, m_offerAddress && !m_atAddress); if (at >= 0) { m_key = at; PressKey(at); } }
            else { const int at = SplitOnline::ChoiceAt(x, y); if (at >= 0) { m_choice = at; Choose(at, -1); } }
            break;
        }
        default: break;
        }
        return true;
    }
    switch (event.keyId)
    {
    case eKI_Up: Navigate(-1, 0, false, false); break;
    case eKI_Down: Navigate(1, 0, false, false); break;
    case eKI_Left: Navigate(0, -1, false, false); break;
    case eKI_Right: Navigate(0, 1, false, false); break;
    case eKI_Enter: case eKI_NP_Enter: case eKI_Space: Navigate(0, 0, true, false); break;
    case eKI_Escape: case eKI_Backspace: case eKI_F2: Back(); break;
    case eKI_N: if (m_keyboardPlayer > 0 && m_keyboardPlayer <= m_players) OpenName(m_keyboardPlayer, m_names[m_keyboardPlayer - 1], m_padOf[m_keyboardPlayer - 1]); break;
    case eKI_MouseWheelUp: Navigate(-1, 0, false, false); break;
    case eKI_MouseWheelDown: Navigate(1, 0, false, false); break;
    case eKI_Mouse1: case eKI_Mouse2:
    {
        float x = 0, y = 0;
        if (!MousePosition(x, y)) break;
        if (RowAt(x, y) >= 0) ClickRow(x, y, event.keyId == eKI_Mouse2);
        else if (event.keyId == eKI_Mouse1)
        {
            const int name = NameAt(x, y);
            if (name >= 0) OpenName(name + 1, m_names[name], m_padOf[name]);
            else m_dragPad = SetupPadAt(x, y);
        }
        break;
    }
    default: break;
    }
    return true;
}

bool CSplitMenu::MousePosition(float& x, float& y) const
{
    if (m_testMouse.fed && m_testMouse.step >= 0) { x = m_testMouse.atX; y = m_testMouse.atY; return true; }
    HWND window = gEnv->pRenderer ? static_cast<HWND>(gEnv->pRenderer->GetHWND()) : nullptr;
    POINT point = {};
    RECT client = {};
    if (!window || !GetCursorPos(&point) || !ScreenToClient(window, &point) || !GetClientRect(window, &client) || client.right <= 0 || client.bottom <= 0) return false;
    x = point.x * 800.0f / client.right;
    y = point.y * 600.0f / client.bottom;
    return true;
}

void CSplitMenu::RowRect(int row, float& x, float& y, float& w, float& h) const
{
    if (row >= Row_Start)
    {
        // START, CONTROLS and CANCEL side by side at the bottom.
        y = 500; h = 40; w = 180;
        x = 120 + (row - Row_Start) * 190.0f;
        return;
    }
    x = kRowX; y = kRowY + row * kRowStep; w = kRowW; h = kRowH;
}

int CSplitMenu::RowAt(float x, float y) const
{
    for (int row = 0; row < Row_Count; ++row)
    {
        float rx, ry, rw, rh;
        RowRect(row, rx, ry, rw, rh);
        if (x >= rx && x <= rx + rw && y >= ry && y <= ry + rh) return row;
    }
    return -1;
}

void CSplitMenu::PlayerRect(int player, float& x, float& y, float& w, float& h) const
{
    const float sx = kMonX + 8, sy = kMonY + 8, sw = kMonW - 16, sh = kMonH - 16;
    if (m_layout == 2 || m_players == 1)
    {
        // Across monitors: small monitors in a row. With more players than monitors the first
        // ones are shared, top and bottom, upright ones before the others (as RegionsAcross in
        // Launcher.cs).
        if (m_players == 1) { x = sx; w = sw; h = sh; y = sy; return; }
        std::vector<MonitorShape> shapes;
        EnumDisplayMonitors(nullptr, nullptr, &AddMonitor, reinterpret_cast<LPARAM>(&shapes));
        while (shapes.size() < 2) shapes.push_back({false, false, 0});
        std::stable_sort(shapes.begin(), shapes.end(), [](const MonitorShape& a, const MonitorShape& b)
        {
            if (a.primary != b.primary) return a.primary;
            if (a.upright != b.upright) return b.upright;
            return a.x < b.x;
        });
        const int monitors = min(m_players, int(shapes.size()));
        std::vector<int> counts(monitors, m_players / monitors);
        int extra = m_players % monitors;
        for (int pass = 0; pass < 2; ++pass)
            for (int i = 0; i < monitors && extra > 0; ++i)
                if (shapes[i].upright == (pass == 0)) { ++counts[i]; --extra; }
        int monitor = 0, first = 0;
        while (monitor < monitors - 1 && player >= first + counts[monitor]) first += counts[monitor++];
        const float each = (sw - (monitors - 1) * 8) / monitors;
        const bool upright = shapes[monitor].upright;
        const float mh = min(sh, upright ? each * 4 / 3 : each * 9 / 16);
        w = upright ? min(each, mh * 9 / 16) : each;
        h = mh / counts[monitor];
        x = sx + monitor * (each + 8) + (each - w) * 0.5f;
        y = sy + (sh - mh) * 0.5f + (player - first) * h;
        if (upright && counts[monitor] == 1) { h = w * 8 / 9; y = sy + (sh - h) * 0.5f; }   // the view does not fill it
        return;
    }
    // As Regions in Code/Launcher/Launcher.cs: rows only on an upright monitor, three in a row on a very wide one.
    if (ScreenShape() < 1) { w = sw; h = sh / m_players; x = sx; y = sy + player * h; return; }
    if (m_players == 3 && ScreenShape() >= 3) { w = sw / 3; h = sh; x = sx + player * w; y = sy; return; }
    if (m_players == 2)
    {
        if (m_layout == 1) { w = sw * 0.5f; h = sh; x = sx + player * w; y = sy; }
        else { w = sw; h = sh * 0.5f; x = sx; y = sy + player * h; }
        return;
    }
    w = sw * 0.5f; h = sh * 0.5f;
    if (m_players == 3 && player == 0) { x = sx; y = sy; w = sw; return; }
    const int quarter = m_players == 3 ? player + 1 : player;
    x = sx + (quarter % 2) * w; y = sy + (quarter / 2) * h;
}

void CSplitMenu::DrawRect(float x, float y, float w, float h, float r, float g, float b, float a) const
{
    // Without this the last state of the scene stays on, and walls or the weapon close to the camera cut pieces out.
    gEnv->pRenderer->SetState(GS_BLSRC_SRCALPHA | GS_BLDST_ONEMINUSSRCALPHA | GS_NODEPTHTEST);
    gEnv->pRenderer->Draw2dImage(x, y, w, h, 0, 0, 0, 0, 0, 0, r, g, b, a);
}

void CSplitMenu::DrawLabel(float x, float y, const char* text, float size, float r, float g, float b, float a, bool center) const
{
    // Split windows have any shape: keep the letters square (the layout is 800x600).
    float sx = 1;
    if (gEnv->pRenderer->GetWidth() > 0)
        sx = (gEnv->pRenderer->GetHeight() * 800.0f) / (gEnv->pRenderer->GetWidth() * 600.0f);
    // The setup screen's places are fixed: no wider letters there on an upright monitor.
    if (!SplitScreen::Enabled()) sx = min(sx, 1.0f);
    DrawLabelWide(x, y, text, size, sx, r, g, b, a, center);
}

void CSplitMenu::DrawLabelWide(float x, float y, const char* text, float size, float sx, float r, float g, float b, float a, bool center) const
{
    IFFont* font = gEnv->pCryFont ? gEnv->pCryFont->GetFont("default") : nullptr;
    if (!font) return;
    font->Reset();
    font->UseRealPixels(false);
    font->SetSize(vector2f(size * sx, size));
    font->SetSameSize(false);
    font->SetColor(ColorF(r, g, b, a));
    // The symbols of a PlayStation controller's buttons are drawn over spaces: every letter is equally wide.
    const char* shown = text;
    char plain[256];
    bool symbols = false;
    size_t length = 0;
    for (; text[length] && length < sizeof(plain) - 1; ++length)
    {
        const bool symbol = SplitButtons::IsSymbol(text[length]);
        symbols = symbols || symbol;
        plain[length] = symbol ? ' ' : text[length];
    }
    plain[length] = 0;
    if (symbols) shown = plain;
    if (center)
    {
        // GetTextSize answers in screen pixels; the layout is in 800x600.
        float width = font->GetTextSize(shown).x;
        if (gEnv->pRenderer->GetWidth() > 0) width *= 800.0f / gEnv->pRenderer->GetWidth();
        x -= width * 0.5f;
    }
    font->DrawString(x, y, shown);
    if (!symbols) return;
    const float cell = font->GetTextSize("MMMMMMMM").x / 8 * (gEnv->pRenderer->GetWidth() > 0 ? 800.0f / gEnv->pRenderer->GetWidth() : 1);
    SMenuCanvas canvas(*this);
    canvas.square = sx;
    const SplitArt::Color color = {r, g, b};
    for (size_t i = 0; i < length; ++i)
        if (SplitButtons::IsSymbol(text[i])) SplitArt::Symbol(canvas, text[i], x + (i + 0.5f) * cell - size * 0.25f * sx, y, size, color, a);
}

void CSplitMenu::DrawLatin(float x, float y, const char* text, float size, float sx, float r, float g, float b, float a) const
{
    IFFont* font = gEnv->pCryFont ? gEnv->pCryFont->GetFont("default") : nullptr;
    if (!font) return;
    wchar_t wide[160];
    size_t length = 0;
    for (; text[length] && length < 159; ++length) wide[length] = static_cast<unsigned char>(text[length]);
    wide[length] = 0;
    font->Reset();
    font->UseRealPixels(false);
    font->SetSize(vector2f(size * sx, size));
    font->SetSameSize(false);
    font->SetColor(ColorF(r, g, b, a));
    font->DrawStringW(x, y, wide);
}

void CSplitMenu::OnPostUpdate(float)
{
    if (!m_framework || !gEnv->pRenderer) return;
    if (m_open)
    {
        LogScreen("co-op menu");
        Draw();
        return;
    }
    static float s_nextLog = 0;
    if (!m_inGame && Now() >= s_nextLog) { s_nextLog = Now() + 1; LogScreen("main menu"); }
    if (!m_inGame && SplitScreen::MenuVideo() && !SplitScreen::NoVideos()) DrawLabel(400, 572, "PRESS ANY BUTTON TO SKIP", 14, 0.7f, 0.75f, 0.72f, 0.8f, true);
    const bool shown = ButtonShown();
    if (shown != m_buttonShown && SplitTest::Enabled())
        CryLogAlways("[SplitTest] BUTTON shown=%d ingame=%d", shown ? 1 : 0, m_inGame ? 1 : 0);
    m_buttonShown = shown;
    if (!shown) { m_buttonHover = m_onlineHover = 0; m_buttonPressed = m_buttonFocused = false; return; }
    float x = 0, y = 0;
    const int over = m_buttonFocused ? m_button : MousePosition(x, y) ? ButtonAt(x, y) : -1;
    const float step = min(1.0f, gEnv->pTimer->GetRealFrameTime() * 8);
    m_buttonHover += ((over == 0 ? 1.0f : 0.0f) - m_buttonHover) * step;
    m_onlineHover += ((over == 1 ? 1.0f : 0.0f) - m_onlineHover) * step;
    SMenuCanvas canvas(*this);
    SplitArt::MainButton(canvas, m_buttonHover, Now(), m_inGame);
    if (!m_inGame) SplitOnline::MenuButton(canvas, m_onlineHover);
}

// Only on the first page of the game's menu: the pages behind its buttons take the same place.
bool CSplitMenu::ButtonShown() const
{
    CFlashMenuObject* menu = g_pGame ? g_pGame->GetMenu() : nullptr;
    if (!menu || m_teamAsked || gEnv->pConsole->GetStatus()) return false;
    if (m_inGame ? !menu->IsActive() || SplitScreen::CinemaOn() || SplitScreen::LobbyWaiting() : !OnMainMenu() || SplitScreen::MenuVideo()) return false;
    const CFlashMenuObject::EMENUSCREEN name = m_inGame ? CFlashMenuObject::MENUSCREEN_FRONTENDINGAME : CFlashMenuObject::MENUSCREEN_FRONTENDSTART;
    if (!menu->IsOnScreen(name)) return false;
    CFlashMenuScreen* screen = menu->GetMenuScreen(name);
    IFlashPlayer* player = screen && screen->IsLoaded() ? screen->GetFlashPlayer() : nullptr;
    return player && !FlashTrue(player, "_root.StartMenu_Minimized", false) && !FlashTrue(player, "_root.QuitOpened", false) &&
        FlashTrue(player, "_root.Root._visible", true);
}

// From the game's hardware mouse (also moved and pressed by pads in the menus).
bool CSplitMenu::ButtonMouse(int x, int y, EHARDWAREMOUSEEVENT event)
{
    if (!m_framework || !m_buttonShown || gEnv->pRenderer->GetWidth() <= 0 || gEnv->pRenderer->GetHeight() <= 0) return false;
    const int at = ButtonAt(x * 800.0f / gEnv->pRenderer->GetWidth(), y * 600.0f / gEnv->pRenderer->GetHeight());
    const bool over = at >= 0;
    if (event == HARDWAREMOUSEEVENT_LBUTTONUP)
    {
        const bool pressed = m_buttonPressed;
        m_buttonPressed = false;
        // Opened from the next update, not from inside the game's own handling of the mouse.
        if (pressed && over && at == m_button) { m_teamAsked = true; m_askOnline = at == 1; }
        return pressed;
    }
    if (over && event == HARDWAREMOUSEEVENT_LBUTTONDOWN) { m_buttonPressed = true; m_button = at; }
    // The mouse went elsewhere (not the last move from before the D-pad brought the cursor here).
    if (!over && Now() - m_buttonFocusedAt > 0.3f) m_buttonFocused = false;
    // Moves go on to the menu, so that the button left behind there stops glowing.
    return over && event != HARDWAREMOUSEEVENT_MOVE;
}

// BACK + START opens the co-op screen. The main menu must not hear it: there BACK asks whether to quit the game, and
// a START that comes a frame before our screen says yes. B goes back as before. After our screen was closed the
// main menu hears no pad for a moment, or the B that closed it would ask the same question.
bool CSplitMenu::PadOpensScreen(const SInputEvent& event) const
{
    if (m_inGame || event.deviceId != eDI_XI || event.state != eIS_Pressed || !OnMainMenu()) return false;
    if (event.keyId == eKI_XI_Back || Now() < m_closedAt + 0.4f) return true;
    // START alone too: BACK may follow a moment later. A does the same there.
    return event.keyId == eKI_XI_Start && !m_buttonFocused;
}

// The menu's own buttons are found with the D-pad or the arrow keys; this one lies to the right of them.
bool CSplitMenu::ButtonKey(const SInputEvent& event)
{
    if (PadOpensScreen(event)) return true;
    if (!m_framework || !m_buttonShown || event.state != eIS_Pressed) return false;
    const bool down = event.keyId == eKI_Down || event.keyId == eKI_XI_DPadDown || event.keyId == eKI_XI_ThumbLDown;
    const bool up = event.keyId == eKI_Up || event.keyId == eKI_XI_DPadUp || event.keyId == eKI_XI_ThumbLUp;
    // Up and down between SPLITSCREEN CO-OP and ONLINE CO-OP.
    const bool other = m_buttonFocused && !m_inGame && ((down && m_button == 0) || (up && m_button == 1));
    switch (other ? eKI_Right : event.keyId)
    {
    case eKI_Right: case eKI_XI_DPadRight: case eKI_XI_ThumbLRight:
        if (!m_buttonFocused || other)
        {
            m_button = other ? 1 - m_button : 0;
            m_buttonFocused = true;
            m_buttonFocusedAt = Now();
            const SplitArt::Area button = m_button ? SplitOnline::ButtonArea() : SplitArt::MainButtonArea();
            if (gEnv->pHardwareMouse)
                gEnv->pHardwareMouse->SetHardwareMouseClientPosition(button.CenterX() * gEnv->pRenderer->GetWidth() / 800.0f,
                    button.CenterY() * gEnv->pRenderer->GetHeight() / 600.0f);
            if (SplitTest::Enabled()) CryLogAlways(m_button ? "[SplitTest] BUTTON focused online" : "[SplitTest] BUTTON focused");
        }
        return true;
    case eKI_Enter: case eKI_NP_Enter: case eKI_XI_A: case eKI_XI_Start:
        if (!m_buttonFocused) return false;
        m_teamAsked = true;
        m_askOnline = m_button == 1;
        return true;
    case eKI_Left: case eKI_Up: case eKI_Down:
    case eKI_XI_DPadLeft: case eKI_XI_DPadUp: case eKI_XI_DPadDown:
    case eKI_XI_ThumbLLeft: case eKI_XI_ThumbLUp: case eKI_XI_ThumbLDown:
    case eKI_Escape: case eKI_XI_B: case eKI_XI_Back:
        // The menu goes on from the button it was on before.
        m_buttonFocused = false;
        return false;
    default: return false;
    }
}

// "button", "start", "cancel", "player2", "pad3" on whatever is open now, or "x,y" (800x600).
bool CSplitMenu::TestPoint(const char* name, float& x, float& y) const
{
    const int number = !strnicmp(name, "player", 6) ? atoi(name + 6) : !strnicmp(name, "pad", 3) ? atoi(name + 3) : 0;
    const bool pad = !strnicmp(name, "pad", 3);
    if (sscanf(name, "%f,%f", &x, &y) == 2) return true;
    // "less4" / "more4": the arrows of row 4, on the setup screen or in the pause menu.
    const bool less = !strnicmp(name, "less", 4), more = !strnicmp(name, "more", 4);
    if (less || more)
    {
        const int row = atoi(name + 4);
        const float square = (gEnv->pRenderer->GetHeight() * 800.0f) / (gEnv->pRenderer->GetWidth() * 600.0f);
        string text;
        float left = 0, size = 19, wide = min(square, 1.0f);
        if (m_open && m_page == Page_Setup && row >= 0 && row < Row_Start)
        {
            float w, h;
            RowRect(row, left, y, w, h);
            text = RowText(row);
            left += 12;
            y += h * 0.5f;
        }
        else if (!m_open && m_paused && !m_team && row >= 0 && row < PauseRows())
        {
            const SplitPlayers::Places place = SplitPlayers::Place(square, PauseRows());
            text = PauseText(PauseRowAt(row));
            size = SplitArt::Fit(text.c_str(), PauseLetters(place.step), place.w - 36 * square, square);
            wide = square;
            left = place.x + place.w * 0.5f - SplitArt::TextWidth(text.c_str(), size, square) * 0.5f;
            y = place.y + place.top + row * place.step + (place.step - 8) * 0.5f;
        }
        const char* arrow = less ? strchr(text.c_str(), '<') : strrchr(text.c_str(), '>');
        if (!arrow) return false;
        x = left + (arrow - text.c_str() + 0.5f) * size * 0.5f * wide;
        return true;
    }
    if (m_chat.IsOpen() && !strnicmp(name, "chat", 4) && name[4] >= '0' && name[4] < '0' + SplitChat::Row_Count)
    {
        // "chat2": the right half of the row OPACITY, "chat2-": the left one.
        const SplitArt::Area area = m_chat.RowArea(name[4] - '0');
        x = area.CenterX() + (name[5] == '-' ? -area.w : area.w) * 0.25f;
        y = area.CenterY();
        return m_chat.Has(name[4] - '0');
    }
    if (!stricmp(name, "button"))
    {
        const SplitArt::Area area = SplitArt::MainButtonArea();
        x = area.CenterX();
        y = area.CenterY();
        return m_buttonShown;
    }
    if (!stricmp(name, "online"))
    {
        x = SplitOnline::ButtonArea().CenterX();
        y = SplitOnline::ButtonArea().CenterY();
        return m_buttonShown && !m_inGame;
    }
    if (m_open && m_page != Page_Setup)
    {
        static const char* const choices[] = {"split", "host", "join", "back"};
        static const char* const keys[] = {"delete", "paste", "join", "back", "address"};
        for (int i = 0; i < (m_page == Page_Choice ? 4 : 5); ++i)
            if (!stricmp(name, m_page == Page_Choice ? choices[i] : keys[i]))
            {
                const SplitArt::Area area = m_page == Page_Choice ? SplitOnline::ChoiceArea(i) : SplitOnline::KeyArea(SplitOnline::Key_Delete + i);
                x = area.CenterX();
                y = area.CenterY();
                return true;
            }
        return false;
    }
    if (m_open && (!stricmp(name, "start") || !stricmp(name, "controls") || !stricmp(name, "cancel")))
    {
        float w, h;
        RowRect(!stricmp(name, "start") ? Row_Start : !stricmp(name, "controls") ? Row_Controls : Row_Cancel, x, y, w, h);
        x += w * 0.5f;
        y += h * 0.5f;
        return true;
    }
    if (number < 1 || number > MaxPlayers) return false;
    if (m_open)
    {
        if (pad)
        {
            x = kMonX + (kMonW - (3 * kChipStep + kChipW)) * 0.5f + (number - 1) * kChipStep + kChipW * 0.5f;
            y = kTrayY + kChipH * 0.5f;
            return true;
        }
        if (number > m_players) return false;
        float w, h;
        PlayerRect(number - 1, x, y, w, h);
        x += w * 0.5f;
        y += h * 0.5f;
        return true;
    }
    if (!m_team || gEnv->pRenderer->GetWidth() <= 0) return false;
    const float square = (gEnv->pRenderer->GetHeight() * 800.0f) / (gEnv->pRenderer->GetWidth() * 600.0f);
    int item = pad ? -1 : number - 1;
    for (int i = 0; i < 8 && pad && item < 0; ++i)
        if (SplitArt::PadOn(m_view, i) == number - 1) item = i;
    if (item < 0) return false;
    const SplitArt::Area area = SplitArt::ItemArea(m_view, square, item);
    x = area.CenterX();
    y = area.CenterY();
    return area.w > 0;
}

namespace
{
// A test's key or click goes straight into the game's input: for a PC where another program keeps the front.
bool FeedInput(EDeviceId device, int key, bool down)
{
    SInputSymbol* symbol = gEnv->pInput ? gEnv->pInput->LookupSymbol(device, EKeyId(key)) : nullptr;
    if (!symbol) return false;
    SInputEvent event;
    symbol->PressEvent(down);
    symbol->AssignTo(event);
    gEnv->pInput->EnableEventPosting(true);   // off in a window that is not in front
    gEnv->pInput->PostInputEvent(event);
    return true;
}

// The engine numbers the keys in the order of their places on the keyboard up to F10.
int KeyOfPlace(int scan, bool extended)
{
    if (extended) return scan == 0x48 ? eKI_Up : scan == 0x50 ? eKI_Down : scan == 0x4B ? eKI_Left : scan == 0x4D ? eKI_Right : -1;
    return scan >= 1 && scan <= 0x44 ? eKI_Escape + scan - 1 : -1;
}
}

void CSplitMenu::UpdateTestMouse()
{
    STestMouse& test = m_testMouse;
    const float now = Now();
    if (now < test.next) return;
    if (test.step < 0)
    {
        test.next = now + 0.5f;
        string path = SplitScreen::DataFolder();
        if (path.empty()) return;
        path += "\\";
        if (m_inGame) { string folder; folder.Format("Player%d\\", SplitScreen::Profile()); path += folder; }
        path += "mouse.txt";
        FILE* file = fopen(path.c_str(), "r");
        if (!file) return;
        char verb[16] = "", from[32] = "", to[32] = "";
        int read = fscanf(file, "%15s", verb);
        // "feed click more0", "feed key f2", "feed hold 17 5000" (the key's place, x before it for the arrow keys; milliseconds)
        test.fed = !stricmp(verb, "feed");
        if (test.fed) read = fscanf(file, "%15s", verb);
        // Not inside max(): that is a macro here and reads twice, the second time past the end (test171: every click "not understood").
        const int more = read == 1 ? fscanf(file, "%31s %31s", from, to) : 0;
        if (more > 0) read += more;
        fclose(file);
        DeleteFileA(path.c_str());
        test.drag = !stricmp(verb, "drag");
        test.text.Format("%s%s %s %s", test.fed ? "feed " : "", verb, from, to);
        if (test.fed && !stricmp(verb, "hold") && read == 3)
        {
            test.fedKey = KeyOfPlace(atoi(from[0] == 'x' ? from + 1 : from), from[0] == 'x');
            if (test.fedKey < 0 || !FeedInput(eDI_Keyboard, test.fedKey, true)) { CryLogAlways("[SplitTest] MOUSE %s: no such key", test.text.c_str()); return; }
            test.step = 20;
            test.next = now + atoi(to) / 1000.0f;
            return;
        }
        // "menu return": what the YES after BACK TO MENU in the game's own Esc menu sends; the mouse cannot aim at it in a small view.
        if (!stricmp(verb, "menu") && read >= 2 && !stricmp(from, "return"))
        {
            CFlashMenuObject* menu = g_pGame ? g_pGame->GetMenu() : nullptr;
            CryLogAlways("[SplitTest] MOUSE menu return: %s, Esc menu %s", menu ? "sent" : "no menu", menu && menu->IsOnScreen(CFlashMenuObject::MENUSCREEN_FRONTENDINGAME) ? "open" : "NOT open");
            if (menu) menu->HandleFSCommand("Return", "");
            return;
        }
        if (!stricmp(verb, "key") && read >= 2)
        {
            static const struct { const char* name; int scan; bool extended; } keys[] = { { "esc", 0x01, false }, { "enter", 0x1C, false }, { "f2", 0x3C, false },
                { "l", 0x26, false }, { "up", 0x48, true }, { "down", 0x50, true }, { "left", 0x4B, true }, { "right", 0x4D, true } };
            for (const auto& key : keys)
                if (!stricmp(key.name, from))
                {
                    if (test.fed)
                    {
                        test.fedKey = KeyOfPlace(key.scan, key.extended);
                        if (!FeedInput(eDI_Keyboard, test.fedKey, true)) { CryLogAlways("[SplitTest] MOUSE %s: no such key", test.text.c_str()); return; }
                        test.step = 20;
                        test.next = now + 0.1f;
                        return;
                    }
                    // Keys go to the window in front, which must be this one.
                    if (GetForegroundWindow() != static_cast<HWND>(gEnv->pRenderer->GetHWND()))
                    {
                        CryLogAlways("[SplitTest] MOUSE %s: NOT SENT, another window is in front", test.text.c_str());
                        return;
                    }
                    test.scan = key.scan;
                    test.flags = 0x0008 /* KEYEVENTF_SCANCODE */ | (key.extended ? KEYEVENTF_EXTENDEDKEY : 0);
                    keybd_event(0, BYTE(test.scan), test.flags, 0);
                    test.step = 20;
                    test.next = now + 0.1f;
                    return;
                }
        }
        if ((!test.drag && stricmp(verb, "click")) || read < (test.drag ? 3 : 2) || !TestPoint(from, test.x, test.y) || (test.drag && !TestPoint(to, test.toX, test.toY)))
        {
            CryLogAlways("[SplitTest] MOUSE %s: not understood, or not on the screen now", test.text.c_str());
            return;
        }
        test.step = 0;
    }
    // 0 = to the place, 1 = press, 2-11 = drag, 12 = let go; 20 = let the key go.
    if (test.step == 20)
    {
        if (test.fed)
        {
            // Whether the engine let go of the key by itself on the way (it may, in a window that is not in front).
            const SInputSymbol* symbol = gEnv->pInput->LookupSymbol(eDI_Keyboard, EKeyId(test.fedKey));
            if (symbol && symbol->state == eIS_Released) CryLogAlways("[SplitTest] MOUSE %s: LET GO EARLY by the engine", test.text.c_str());
            FeedInput(eDI_Keyboard, test.fedKey, false);
        }
        else keybd_event(0, BYTE(test.scan), test.flags | KEYEVENTF_KEYUP, 0);
        CryLogAlways("[SplitTest] MOUSE %s: sent", test.text.c_str());
        test.step = -1;
        return;
    }
    test.next = now + (test.step == 0 ? 0.4f : test.step == 1 ? 0.2f : 0.05f);
    HWND window = static_cast<HWND>(gEnv->pRenderer->GetHWND());
    RECT client = {};
    if (!window || !GetClientRect(window, &client)) { test.step = -1; return; }
    const float part = test.drag && test.step >= 2 ? min(1.0f, (test.step - 1) / 10.0f) : 0;
    if (test.fed)
    {
        // The main menu's own buttons listen to the hardware mouse, everything of ours to the input.
        test.atX = test.x + (test.toX - test.x) * part;
        test.atY = test.y + (test.toY - test.y) * part;
        const bool flash = !m_open && !m_inGame;
        const int px = int(test.atX * gEnv->pRenderer->GetWidth() / 800.0f), py = int(test.atY * gEnv->pRenderer->GetHeight() / 600.0f);
        if (test.step == 1)
        {
            if (flash) ButtonMouse(px, py, HARDWAREMOUSEEVENT_LBUTTONDOWN);
            else FeedInput(eDI_Mouse, eKI_Mouse1, true);
            if (!test.drag) test.step = 11;
        }
        if (test.step < 12) { ++test.step; return; }
        if (flash) ButtonMouse(px, py, HARDWAREMOUSEEVENT_LBUTTONUP);
        else FeedInput(eDI_Mouse, eKI_Mouse1, false);
        CryLogAlways("[SplitTest] MOUSE %s: sent at %.0f,%.0f", test.text.c_str(), test.atX, test.atY);
        test.step = -1;
        return;
    }
    POINT point = { LONG((test.x + (test.toX - test.x) * part) * client.right / 800.0f), LONG((test.y + (test.toY - test.y) * part) * client.bottom / 600.0f) };
    ClientToScreen(window, &point);
    SetCursorPos(point.x, point.y);
    if (test.step == 1)
    {
        // Never into another program's window.
        if (WindowFromPoint(point) != window)
        {
            CryLogAlways("[SplitTest] MOUSE %s: NOT SENT, another window is in front", test.text.c_str());
            test.step = -1;
            return;
        }
        test.front = GetForegroundWindow() == window;   // before the press, which brings the window to the front
        mouse_event(MOUSEEVENTF_LEFTDOWN, 0, 0, 0, 0);
        if (!test.drag) test.step = 11;
    }
    if (test.step < 12) { ++test.step; return; }
    mouse_event(MOUSEEVENTF_LEFTUP, 0, 0, 0, 0);
    CryLogAlways("[SplitTest] MOUSE %s: sent at %ld,%ld, in front before=%d, game in front=%d", test.text.c_str(), point.x, point.y, test.front ? 1 : 0, GetForegroundWindow() == window ? 1 : 0);
    test.step = -1;
}

// A readable tag over each teammate: the player's colour, name, distance and a health bar.
void CSplitMenu::DrawTeammates(IActor* local) const
{
    static bool s_hidden = false;
    if (!SplitScreen::TeammateTags()) return;   // a setting in the split-screen menu, off by default
    const bool hide = !local || local->GetHealth() <= 0 || SplitScreen::CinemaOn() || SplitScreen::MenuOpen();
    if (hide != s_hidden)
    {
        s_hidden = hide;
        CryLogAlways("[SplitScreen] TAGS %s (%s)", hide ? "hidden" : "shown", !local || local->GetHealth() <= 0 ? "dead" : SplitScreen::MenuOpen() ? "menu" : "cutscene");
    }
    if (hide) return;
    IActorSystem* actors = g_pGame->GetIGameFramework()->GetIActorSystem();
    if (!actors || gEnv->pRenderer->GetWidth() <= 0) return;
    const CCamera& camera = gEnv->pSystem->GetViewCamera();
    const Matrix34 inverse = camera.GetMatrix().GetInvertedFast();
    const float tanHalf = tanf(camera.GetFov() * 0.5f);
    const float aspect = float(gEnv->pRenderer->GetWidth()) / float(gEnv->pRenderer->GetHeight());
    int drawn = 0, others = 0, skipped = 0;
    // The tags are small on purpose, but a view of 540 lines (four players at 1080p) needs letters of about 13.
    const float square = SMenuCanvas(*this).square;
    const float grow = min(1.4f, max(1.0f, 720.0f / max(1, gEnv->pRenderer->GetHeight())));
    char hp[200] = "";
    char why[160] = "";
    // A teammate out of view: a coloured marker on the screen edge, on the side they are on.
    constexpr bool kEdgeMarkers = true;
    const bool inVehicle = static_cast<CActor*>(local)->GetLinkedVehicle() != nullptr;
    auto edge = [&](const Vec3& view, int number, bool downedMate, int seconds)
    {
        if (!kEdgeMarkers) return;
        float dx = view.x, dy = -view.z;
        if (view.y < 0) dy = 0.6f;   // behind: the lower edge
        float length = sqrtf(dx * dx + dy * dy);
        if (length < 0.001f) { dx = 0; dy = 1; length = 1; }
        dx /= length; dy /= length;
        float scale = 1e9f;
        if (fabsf(dx) > 0.001f) scale = 360.0f / fabsf(dx);
        if (fabsf(dy) > 0.001f && 262.0f / fabsf(dy) < scale) scale = 262.0f / fabsf(dy);
        const float ex = 400 + dx * scale;
        float ey = 300 + dy * scale;
        // In a vehicle the damage bar and gauges fill the bottom: keep the plates higher.
        if (inVehicle && ey > 395) ey = 395;
        const float* col = kPlayerColor[number - 1];
        // Who has given themselves a name goes by it, the others by their number.
        char label[48], who[16];
        sprintf_s(who, "P%d", number);
        if (SplitScreen::Players().players[number - 1].name.text[0]) strcpy_s(who, SplitScreen::PlayerName(number));
        if (downedMate) sprintf_s(label, "%s DOWN %d  %dm", who, seconds, int(sqrtf(view.x * view.x + view.y * view.y + view.z * view.z)));
        else strcpy_s(label, who);
        const float letters = 10 * grow;
        const float half = SplitArt::TextWidth(label, letters, square) * 0.5f + 5 * square;
        float px = ex;
        if (px < half + 4) px = half + 4;
        if (px > 796 - half) px = 796 - half;
        // The bottom corners hold the HUD (ammo, vehicle damage, energy): keep the plates off them.
        if (ey > 440)
        {
            if (px < 250 + half) px = 250 + half;
            if (px > 550 - half) px = 550 - half;
        }
        DrawRect(px - half, ey - 8, half * 2, 5 + letters, downedMate ? 0.3f : 0, 0, 0, 0.3f);
        DrawRect(px - half, ey - 8, half * 2, 1.5f, downedMate ? 0.9f : col[0], downedMate ? 0.25f : col[1], downedMate ? 0.2f : col[2], 0.55f);
        DrawLabel(px, ey - 7, label, letters, col[0], col[1], col[2], 0.7f, true);
        if (downedMate)
        {
            static float s_edgeLogged = 0;
            const float now = SplitScreen::Seconds();
            if (now - s_edgeLogged > 5) { s_edgeLogged = now; CryLogAlways("[SplitScreen] TAGS edge plate for downed P%d at %.0f,%.0f", number, px, ey); }
        }
    };
    auto* syncStorage = g_pGame->GetSynchedStorage();
    IActorIteratorPtr it = actors->CreateActorIterator();
    while (IActor* actor = it->Next())
    {
        if (actor == local || !actor->IsPlayer()) continue;
        // Down but not out (revive): the tag stays and shows the bleed-out time.
        int downedSeconds = 0;
        if (syncStorage) syncStorage->GetEntityValue(actor->GetEntityId(), 32060, downedSeconds);
        const bool downedMate = downedSeconds > 0;
        if (actor->GetHealth() <= 0 && !downedMate) continue;
        ++others;
        IEntity* entity = actor->GetEntity();
        int number = 0;
        if (sscanf(entity->GetName(), "Player%d", &number) != 1 || number < 1 || number > MaxPlayers) { ++skipped; sprintf_s(why, " P? name=%s", entity->GetName()); continue; }
        const Vec3 world = entity->GetWorldPos() + Vec3(0, 0, 2.25f);
        const Vec3 view = inverse * world;   // x right, y forward, z up
        if (view.y < 0.5f || tanHalf <= 0) { ++skipped; edge(view, number, downedMate, downedSeconds); sprintf_s(why, " P%d behind view=%.1f,%.1f,%.1f", number, view.x, view.y, view.z); continue; }
        const float nx = view.x / (view.y * tanHalf * aspect);
        float ny = view.z / (view.y * tanHalf);
        if (nx < -0.92f || nx > 0.92f) { ++skipped; edge(view, number, downedMate, downedSeconds); sprintf_s(why, " P%d side nx=%.2f view=%.1f,%.1f,%.1f", number, nx, view.x, view.y, view.z); continue; }
        // Close up the head is above the view: keep the tag at the top edge.
        if (ny > 0.88f && view.y < 6) ny = 0.88f;
        if (ny < -0.9f || ny > 0.88f) { ++skipped; edge(view, number, downedMate, downedSeconds); sprintf_s(why, " P%d vertical ny=%.2f view=%.1f,%.1f,%.1f", number, ny, view.x, view.y, view.z); continue; }
        const float x = (0.5f + nx * 0.5f) * 800, y = (0.5f - ny * 0.5f) * 600;
        const float* c = kPlayerColor[number - 1];
        char text[64], who[16];
        sprintf_s(who, "P%d", number);
        if (SplitScreen::Players().players[number - 1].name.text[0]) strcpy_s(who, SplitScreen::PlayerName(number));
        if (downedMate) sprintf_s(text, "%s  DOWN %d  %dm", who, downedSeconds, int(view.y / 5 + 0.5f) * 5);
        else sprintf_s(text, "%s  %dm", who, int(view.y / 5 + 0.5f) * 5);
        const float letters = 11 * grow, top = y - 17 - letters;
        const float plate = SplitArt::TextWidth(text, letters, square) * 0.5f + 5 * square;
        DrawRect(x - plate, top, plate * 2, 5 + letters, downedMate ? 0.3f : 0, 0, 0, 0.25f);
        DrawRect(x - plate, top, plate * 2, 1.5f, downedMate ? 0.9f : c[0], downedMate ? 0.25f : c[1], downedMate ? 0.2f : c[2], 0.5f);
        DrawLabel(x, top + 2, text, letters, c[0], c[1], c[2], 0.75f, true);
        const float max = float(actor->GetMaxHealth() > 0 ? actor->GetMaxHealth() : 100);
        int health = actor->GetHealth();
        bool synced = false;
        if (auto* storage = g_pGame->GetSynchedStorage()) synced = storage->GetEntityValue(entity->GetId(), 32090, health);   // the client copy: the server one is null here
        float fraction = health / max;
        if (fraction > 1) fraction = 1;
        DrawRect(x - 23 * square, y - 9, 46 * square, 4, 0, 0, 0, 0.3f);
        DrawRect(x - 22.5f * square, y - 8.5f, 45 * square * fraction, 3, fraction > 0.35f ? c[0] : 0.95f, fraction > 0.35f ? c[1] : 0.25f, fraction > 0.35f ? c[2] : 0.2f, 0.6f);
        
        if (strlen(hp) < 150) sprintf_s(hp + strlen(hp), sizeof(hp) - strlen(hp), " P%d=%d/%d(%s local=%d)", number, health, actor->GetMaxHealth(), synced ? "synced" : "none", actor->GetHealth());
        ++drawn;
    }
    static float s_logged = 0;
    const float now = SplitScreen::Seconds();
    if (others > 0 && now - s_logged > 10)
    {
        s_logged = now;
        CryLogAlways("[SplitScreen] TAGS teammates=%d drawn=%d skipped=%d health:%s skip:%s", others, drawn, skipped, hp, why);
    }
}

void CSplitMenu::DrawMiddle(float y, const char* text, float size) const
{
    if (!gEnv->pRenderer) return;
    const float square = SMenuCanvas(*this).square;
    size = SplitArt::Fit(text, size, 760, square);
    const SplitArt::Color shadow = {0, 0, 0}, white = {1, 1, 1};
    SMenuCanvas canvas(*this);
    canvas.Label(400 + square, y + 1, text, size, shadow, 0.8f, true);
    canvas.Label(400, y, text, size, white, 1, true);
}

void CSplitMenu::DrawLeft(float y, const char* text, float size) const
{
    if (!gEnv->pRenderer) return;
    SMenuCanvas canvas(*this);
    size = SplitArt::Fit(text, size, 440, canvas.square);
    const float x = 24 * canvas.square;
    const SplitArt::Color shadow = {0, 0, 0}, white = {1, 1, 1};
    canvas.Label(x + canvas.square, y + 1, text, size, shadow, 0.8f, false);
    canvas.Label(x, y, text, size, white, 1, false);
}

bool CSplitMenu::DrawCredits(float since) const
{
    struct Line { float size; const char* text; };
    static const Line Lines[] = {
        { 30, "CRYSIS" }, { 16, "SPLIT-SCREEN CO-OP" }, { 0, "" },
        { 12, "The campaign is complete." }, { 12, "Thank you for playing together." }, { 0, "" }, { 0, "" },
        { 14, "CRYSIS" }, { 11, "created by Crytek" }, { 0, "" },
        { 14, "NETWORKED CAMPAIGN CO-OP" }, { 11, "CrysisCoop by Kroniver (Mucahit Yurtlu)" }, { 0, "" },
        { 14, "GAME LAUNCHER FIXES" }, { 11, "c1-launcher by ccomrade" }, { 0, "" },
        { 14, "MOD SDK" }, { 11, "CryENGINE 2 Mod SDK by Crytek" }, { 11, "c1-mod-sdk by ccomrade" }, { 0, "" },
        { 14, "SPLIT-SCREEN CO-OP" }, { 11, "VortexHyperBeast" }, { 11, "Built with Claude by Anthropic" }, { 0, "" }, { 0, "" },
        { 12, "A free, non-commercial fan project." }, { 12, "Crysis is a trademark of Crytek." }, { 0, "" }, { 0, "" },
        { 16, "THE END" },
    };
    const float speed = 38, spacing = 24;
    float total = 0;
    for (const Line& line : Lines) total += line.size > 0 ? spacing + (line.size > 13 ? 6 : 0) : spacing * 0.6f;
    DrawRect(0, 0, 800, 600, 0, 0, 0, 1);
    float y = 620 - since * speed;
    for (const Line& line : Lines)
    {
        const float step = line.size > 0 ? spacing + (line.size > 13 ? 6 : 0) : spacing * 0.6f;
        if (line.size > 0 && y > -30 && y < 610)
        {
            float fade = y / 80.0f;
            if ((600 - y) / 80.0f < fade) fade = (600 - y) / 80.0f;
            if (fade > 1) fade = 1;
            if (fade < 0) fade = 0;
            const bool head = line.size > 13;
            DrawLabel(400, y, line.text, line.size, head ? 0.95f : 0.8f, head ? 0.85f : 0.8f, head ? 0.5f : 0.8f, fade, true);
        }
        y += step;
    }
    return 620 - since * speed + total < 280 - 4 * speed;
}

void CSplitMenu::OpenPause()
{
    // During a scene BACK is the skip vote, and other windows may lie behind the one that shows it.
    if (m_paused) return;
    if (SplitScreen::CinemaOn() || SplitScreen::LobbyWaiting())
    {
        CryLogAlways("[SplitScreen] Pause menu not opened: %s", SplitScreen::CinemaOn() ? "scene view" : "waiting for players");
        return;
    }
    SplitChat::Close("pause menu");
    m_paused = true;
    m_name.on = false;
    StartTaps();
    m_team = false;
    m_leaveAsked = false;
    m_pauseKeys = 0;
    m_mouseFrom = Now() + 0.3f;
    m_pauseRow = Pause_Resume;
    m_pausePad = SPad();
    m_pausePadIndex = SplitScreen::Pad();
    // What is held now (BACK) is not a press in the menu.
    m_pausePad.connected = SplitScreen::ReadPad(m_pausePad.buttons, m_pausePad.lx, m_pausePad.ly);
    m_pausePad.heldDirection = m_pausePad.buttons & (Pad_Up | Pad_Down | Pad_Left | Pad_Right);
    m_pausePad.repeatAt = Now() + 0.4f;
    m_pauseStickHeld = true;
    m_pauseStick = 0;
    m_pauseStickRest = -1;
    SplitScreen::SetPadPaused(true);
    if (KeyboardWindow()) SetMouse(true);
    CryLogAlways("[SplitScreen] Pause menu opened");
}

void CSplitMenu::ClosePause()
{
    if (!m_paused) return;
    if (m_controls.IsOpen()) { m_controls.Close(); EndControls(); }
    m_paused = false;
    m_name.on = false;
    m_chat.Close();
    InterlockedIncrement(&g_tapRun);   // nobody notes presses any more
    m_team = false;
    SetMouse(false);
    HoldVehicle(false);
    SplitScreen::SetPadPaused(false);
    if (m_pauseChanged && g_pGame->GetOptions())
        for (const char* name : { "cl_controllersensitivity", "cl_invertController" })
            if (ICVar* setting = gEnv->pConsole->GetCVar(name))
            {
                // The player's profile brings its options back at every start; it knows them under one of two names.
                string key = string("Option.") + name;
                int value = 0;
                if (!g_pGame->GetOptions()->GetProfileValue(key.c_str(), value)) key = string("OptionCfg.") + name;
                g_pGame->GetOptions()->SaveCVarToProfile(key.c_str(), setting->GetString());
            }
    m_pauseChanged = false;
    CryLogAlways("[SplitScreen] Pause menu closed");
}

void CSplitMenu::HoldVehicle(bool hold)
{
    IVehicleSystem* vehicles = g_pGame->GetIGameFramework()->GetIVehicleSystem();
    auto* local = static_cast<CActor*>(g_pGame->GetIGameFramework()->GetClientActor());
    IVehicle* vehicle = local ? local->GetLinkedVehicle() : nullptr;
    IVehicleSeat* seat = vehicle ? vehicle->GetSeatForPassenger(local->GetEntityId()) : nullptr;
    // A driver who left the seat needs no release: the engine stops with them, and starting it for
    // the next driver clears the throttle, steering and brake.
    if (!seat || !seat->IsDriver()) { m_heldVehicle = 0; return; }
    const EntityId id = local->GetEntityId();
    const bool air = vehicle->GetMovement() && vehicle->GetMovement()->GetMovementType() == IVehicleMovement::eVMT_Air;
    if (!hold)
    {
        if (m_heldVehicle == vehicle->GetEntityId() && !air)
        {
            vehicle->OnAction(eVAI_Brake, eAAM_OnRelease, 0, id);
            // To be sure of it: no input at all is left, and physics that fell asleep under the brake run again.
            if (vehicle->GetMovement()) vehicle->GetMovement()->ResetInput();
            pe_action_awake wake;
            if (vehicle->GetEntity()->GetPhysics()) vehicle->GetEntity()->GetPhysics()->Action(&wake);
            CryLogAlways("[SplitScreen] Pause menu: %s released", vehicle->GetEntity()->GetName());
        }
        m_heldVehicle = 0;
        return;
    }
    // A vehicle keeps the last throttle and steering it was given. The pad at rest should take them
    // back, but did not on the Ally: the vehicle client's own state first, then the vehicle.
    if (IVehicleClient* client = m_heldVehicle != vehicle->GetEntityId() ? vehicles->GetVehicleClient() : nullptr)
    {
        for (const char* name : { "v_moveforward", "v_moveback" }) client->OnAction(vehicle, id, ActionId(name), eAAM_OnRelease, 0);
        for (const char* name : { "xi_v_movex", "xi_v_movey", "xi_v_rotateyaw", "xi_v_rotatepitch" }) client->OnAction(vehicle, id, ActionId(name), eAAM_Always, 0);
        CryLogAlways("[SplitScreen] Pause menu: %s held still", vehicle->GetEntity()->GetName());
    }
    m_heldVehicle = vehicle->GetEntityId();
    for (EVehicleActionIds action : { eVAI_MoveForward, eVAI_MoveBack, eVAI_TurnLeft, eVAI_TurnRight, eVAI_StrafeLeft, eVAI_StrafeRight, eVAI_Boost })
        vehicle->OnAction(action, eAAM_OnRelease, 0, id);
    if (!air) vehicle->OnAction(eVAI_Brake, eAAM_OnPress, 1, id);
}

void CSplitMenu::ChangePause(int direction, bool wrap)
{
    m_pauseChanged = true;
    if (m_pauseRow == Pause_LookSpeed)
    {
        if (ICVar* speed = gEnv->pConsole->GetCVar("cl_controllersensitivity"))
        {
            int next = int(speed->GetFVal() / 5.0f + 0.5f) * 5 + direction * 5;
            if (next > 100) next = wrap ? 10 : 100;   // A only goes up: it starts again at the lowest
            string value;
            value.Format("%d", max(10, next));
            const float before = speed->GetFVal();
            speed->Set(value.c_str());
            // The console did not take a new value on the Ally; the game reads this one.
            const bool taken = fabsf(speed->GetFVal() - float(max(10, next))) < 0.5f;
            if (!taken) g_pGameCVars->cl_controllersensitivity = float(max(10, next));
            CryLogAlways("[SplitScreen] Look speed %.0f -> %s: %.0f (console took it: %d)", before, value.c_str(), speed->GetFVal(), taken ? 1 : 0);
        }
    }
    else if (m_pauseRow == Pause_Invert)
    {
        if (ICVar* invert = gEnv->pConsole->GetCVar("cl_invertController")) invert->Set(invert->GetIVal() ? 0 : 1);
    }
    else if (m_pauseRow == Pause_Suit) { SplitLook::SetOwn((SplitLook::Own() + (direction < 0 ? SplitLook::kOffered - 1 : 1)) % SplitLook::kOffered); return; }
    else if (m_pauseRow == Pause_Buttons) { SplitScreen::SetButtons(SplitButtons::Current() ? 0 : 1); return; }
    else if (m_pauseRow == Pause_Tags) SplitScreen::SetTeammateTags(!SplitScreen::TeammateTags());
    else return;
    SplitScreen::KeepSettings();
}

void CSplitMenu::UpdatePause()
{
    IGameFramework* framework = g_pGame->GetIGameFramework();
    if (framework->IsInLevelLoad() || SplitScreen::CinemaOn() || SplitScreen::LobbyWaiting()) { ClosePause(); return; }
    HoldVehicle(true);
    SPad& pad = m_pausePad;
    pad.previous = pad.buttons;
    pad.connected = SplitScreen::ReadPad(pad.buttons, pad.lx, pad.ly);
    unsigned short taps = 0;
    // Pressed and let go again between two frames: with four windows on one PC a frame can take longer than a short press.
    if (const int own = SplitScreen::Pad(); own >= 0 && own < MaxPlayers)
    {
        const unsigned short missed = static_cast<unsigned short>(InterlockedExchange(&g_taps[own], 0) & ~pad.buttons & ~pad.previous);
        if (missed && SplitTest::Enabled()) CryLogAlways("[SplitTest] PAUSE short press %d taken", int(missed));
        pad.buttons |= missed;
        taps = missed;
    }
    const unsigned short keys = m_pauseKeys;
    m_pauseKeys = 0;
    pad.buttons |= keys;
    if (keys) pad.previous = static_cast<unsigned short>(pad.previous & ~keys);
    if (SplitScreen::Pad() != m_pausePadIndex)
    {
        // Another pad now: the A that swapped it on somebody's page is not an A on this menu.
        m_pausePadIndex = SplitScreen::Pad();
        pad.previous = pad.buttons;
        pad.heldDirection = pad.buttons & (Pad_Up | Pad_Down | Pad_Left | Pad_Right);
        m_pauseStickHeld = true;
        m_pauseStick = 0;
        m_pauseStickRest = -1;
        m_leaveAsked = false;
        if (m_controls.IsOpen()) { m_controls.Show(&SplitControls::Own(), SplitScreen::Player()); m_controls.SetName(SplitScreen::PlayerName(SplitScreen::Player())); }
        taps = 0;
    }
    if (m_controls.IsOpen())
    {
        SplitPads::Raw raw;
        m_controlsHost.pad = SplitScreen::Pad();
        UpdateControls(SplitScreen::ReadPad(raw) ? raw : SplitPads::Raw(), pad.connected, taps);
        // Back on the pause menu: what is still held is no press there.
        m_pauseStickHeld = true;
        m_pauseStick = 0;
        m_pauseStickRest = -1;
        pad.heldDirection = pad.buttons & (Pad_Up | Pad_Down | Pad_Left | Pad_Right);
        return;
    }
    // One push of the stick is one direction until it has been back in the middle for a moment.
    // A stick held since before the menu opened counts only after that.
    const float now = Now();
    const float x = pad.lx, y = pad.ly;
    if (pad.connected && fabsf(x) < 0.3f && fabsf(y) < 0.3f)
    {
        if (m_pauseStickRest < 0) m_pauseStickRest = now;
        if (now - m_pauseStickRest > (m_pauseStickHeld ? 0.5f : 0.05f)) { m_pauseStickHeld = false; m_pauseStick = 0; }
    }
    else m_pauseStickRest = -1;
    if (!m_pauseStickHeld && !m_pauseStick && (fabsf(x) > 0.6f || fabsf(y) > 0.6f))
        m_pauseStick = fabsf(x) > fabsf(y) ? (x < 0 ? Pad_Left : Pad_Right) : (y > 0 ? Pad_Up : Pad_Down);
    pad.lx = m_pauseStick == Pad_Left ? -1.0f : m_pauseStick == Pad_Right ? 1.0f : 0.0f;
    pad.ly = m_pauseStick == Pad_Down ? -1.0f : m_pauseStick == Pad_Up ? 1.0f : 0.0f;
    const unsigned short held = pad.heldDirection;
    ReadDirections(pad);
    // The few rows move one per press; only the look speed runs on while it is held.
    if (!m_name.on && pad.nav && pad.nav == held && ((held & (Pad_Up | Pad_Down)) || (m_pauseRow != Pause_LookSpeed && !(m_chat.IsOpen() && m_chat.Selected() == SplitChat::Row_Opacity)))) pad.nav = 0;
    const int up = (pad.nav & Pad_Up) ? -1 : (pad.nav & Pad_Down) ? 1 : 0;
    const int side = (pad.nav & Pad_Left) ? -1 : (pad.nav & Pad_Right) ? 1 : 0;
    const bool accept = pad.Pressed(Pad_A);
    const bool back = pad.Pressed(Pad_B) || pad.Pressed(Pad_Back) || pad.Pressed(Pad_Start);
    if (m_team) { UpdateTeam(); return; }
    if (m_name.on) { NamePad(pad); return; }
    if (m_chat.IsOpen()) { UpdateChat(pad); return; }
    if (m_leaveAsked)
    {
        if (accept)
        {
            CryLogAlways("[SplitScreen] Pause menu: leaving the game");
            ClosePause();
            SplitScreen::LeaveGame();
        }
        else if (back) m_leaveAsked = false;
    }
    else if (back) ClosePause();
    else if (up) m_pauseRow = PauseRowAt((PauseSeen(m_pauseRow) + up + PauseRows()) % PauseRows());
    else if (accept && m_pauseRow == Pause_Resume) ClosePause();
    else if (accept && m_pauseRow == Pause_Team) OpenTeam((keys & Pad_A) != 0);
    else if (accept && m_pauseRow == Pause_Name) OpenName(SplitScreen::Player(), SplitScreen::OwnName(), -1);
    else if (accept && m_pauseRow == Pause_Controls) OpenControls(SplitScreen::Player(), SplitScreen::Pad());
    else if (accept && m_pauseRow == Pause_Chat) OpenChat();
    else if (accept && m_pauseRow == Pause_Leave) m_leaveAsked = true;
    else if (side || accept) ChangePause(side ? side : 1, !side);
    if (!SplitTest::Enabled()) return;
    if (pad.nav) CryLogAlways("[SplitTest] PAUSE move=%d buttons=%d stick=%.2f,%.2f", int(pad.nav), int(pad.buttons), x, y);
    static string s_logged;
    string state;
    state.Format("open=%d row=%d leaveAsked=%d item=%s buttons=%s", m_paused ? 1 : 0, m_pauseRow, m_leaveAsked ? 1 : 0, PauseText(m_pauseRow).c_str(), SplitButtons::StyleName(SplitButtons::Current()));
    if (state != s_logged) CryLogAlways("[SplitTest] PAUSE %s", state.c_str());
    s_logged = state;
}

// ---- Controls

void CSplitMenu::OpenControls(int player, int pad)
{
    m_controlsHost = SplitControls::Host();
    m_controlsHost.game = m_paused;
    // The engine's numbers in the corner, only with -devmode: not on the test's pictures.
    ICVar* numbers = SplitTest::Enabled() ? gEnv->pConsole->GetCVar("r_DisplayInfo") : nullptr;
    if (numbers && numbers->GetIVal()) { CryLogAlways("[SplitTest] CONTROLS r_DisplayInfo was %d", numbers->GetIVal()); numbers->Set(0); }
    m_controlsHost.pad = pad;
    m_controlsPad = pad;
    m_controlsInput = SplitControlsPage::Input();
    m_dragPad = -1;
    for (SPointer& pointer : m_pointers) pointer = SPointer();
    if (m_paused) m_controlsHost.controls = &SplitControls::Own();
    else
    {
        m_controlsHost.controls = &m_controlsEdit;
        m_controlsHost.profile = player;
        SplitControls::Load(m_controlsEdit, player);
        SplitButtons::Current() = SplitScreen::ReadButtons(player);
    }
    m_controls.Open(m_controlsHost.controls, &m_controlsHost, player, m_paused ? KeyboardWindow() : pad < 0, Now());
    m_controls.SetName(m_paused ? SplitScreen::PlayerName(player) : SetupName(player - 1).c_str());
    m_controls.SetCanSwitch(!m_paused && m_players > 1);
    CryLogAlways("[SplitScreen] Controls page opened for player %d", player);
}

void CSplitMenu::ShowControls(int player)
{
    m_controlsHost.profile = player;
    SplitControls::Load(m_controlsEdit, player);
    SplitButtons::Current() = SplitScreen::ReadButtons(player);
    m_controls.Show(&m_controlsEdit, player);
    m_controls.SetName(SetupName(player - 1).c_str());
}

void CSplitMenu::UpdateControls(const SplitPads::Raw& raw, bool connected, unsigned short taps)
{
    SplitControlsPage::Input input = m_controlsInput;
    m_controlsInput = SplitControlsPage::Input();
    input.key = m_controlsKey.empty() ? nullptr : m_controlsKey.c_str();
    input.connected = connected;
    input.raw = raw;
    for (int b = 0; b < SplitButtons::Button_Count && connected; ++b) if (taps & SplitPads::Mask(b)) input.taps |= 1u << b;
    m_controls.Update(input, Now());
    m_controlsKey.clear();
    if (const int by = m_controls.TakeSwitch()) ShowControls((m_controls.Player() - 1 + by + m_players) % m_players + 1);
    if (SplitTest::Enabled())
    {
        static string s_logged;
        char state[256];
        m_controls.Describe(state, sizeof(state));
        if (s_logged != state) CryLogAlways("[SplitTest] CONTROLS %s", state);
        s_logged = state;
    }
    if (!m_controls.IsOpen()) EndControls();
}

// Closed: by the player, or with the menu it belongs to.
void CSplitMenu::EndControls()
{
    if (m_controlsHost.touched && m_paused) m_pauseChanged = true;
    m_controlsKey.clear();
    if (m_open)
    {
        ReadButtons();
        // B closed it, and is still down.
        for (SPad& pad : m_pads) { pad.previous = pad.buttons; pad.waitRest = true; pad.restFrom = Now(); }
    }
    CryLogAlways("[SplitScreen] Controls page closed");
}

void CSplitMenu::ControlsKey(const SInputEvent& event)
{
    if (event.state != eIS_Pressed) return;
    SplitControlsPage::Input& input = m_controlsInput;
    if (m_controls.WantsKey())
    {
        if (event.keyId == eKI_Escape) input.back = true;
        // These have their own work here: the co-op menu, the skip vote, the console.
        else if (event.keyId == eKI_F2 || event.keyId == eKI_F5 || event.keyId == eKI_Tilde || event.keyId == eKI_Print) return;
        else if (event.deviceId == eDI_Keyboard || event.deviceId == eDI_Mouse) m_controlsKey = event.keyName.c_str();
        return;
    }
    switch (event.keyId)
    {
    case eKI_Up: input.up = -1; break;
    case eKI_Down: input.up = 1; break;
    case eKI_Left: input.side = -1; break;
    case eKI_Right: input.side = 1; break;
    case eKI_Enter: case eKI_NP_Enter: case eKI_Space: input.accept = true; break;
    case eKI_Escape: case eKI_Backspace: case eKI_F2: input.back = true; break;
    case eKI_Delete: input.clear = true; break;
    case eKI_Tab: input.tab = 1; break;
    case eKI_N: if (m_open && m_players > 1) ShowControls(m_controls.Player() % m_players + 1); break;
    case eKI_MouseWheelUp: input.wheel = -1; break;
    case eKI_MouseWheelDown: input.wheel = 1; break;
    case eKI_Mouse1: input.click = MousePosition(input.x, input.y); break;
    default: break;
    }
}

void CSplitMenu::DrawControls()
{
    SMenuCanvas canvas(*this);
    const int index = m_controls.Player() - 1;
    m_controls.Draw(canvas, SplitArt::kPlayers[index >= 0 && index < MaxPlayers ? index : 0]);
}

// ---- Chat

int CSplitMenu::PauseRows() { return SplitScreen::CurrentTeam().online ? Pause_Count : Pause_Count - 1; }
int CSplitMenu::PauseRowAt(int seen) { return seen >= Pause_Chat && !SplitScreen::CurrentTeam().online ? seen + 1 : seen; }
int CSplitMenu::PauseSeen(int row) { return row > Pause_Chat && !SplitScreen::CurrentTeam().online ? row - 1 : row; }

void CSplitMenu::OpenChat()
{
    m_chatInput = SplitChat::Input();
    m_chatKey.clear();
    m_chat.Open(&SplitChat::Own(), &SplitChat::PageHost(), SplitScreen::Player(), SplitScreen::PlayerName(SplitScreen::Player()), Now());
    CryLogAlways("[SplitScreen] Chat page opened");
}

void CSplitMenu::UpdateChat(const SPad& pad)
{
    SplitChat::Input input = m_chatInput;
    m_chatInput = SplitChat::Input();
    // The keyboard's presses came as the page's own: what is left in pad is the pad's.
    if (!input.up) input.up = (pad.nav & Pad_Up) ? -1 : (pad.nav & Pad_Down) ? 1 : 0;
    if (!input.side) input.side = (pad.nav & Pad_Left) ? -1 : (pad.nav & Pad_Right) ? 1 : 0;
    input.accept = input.accept || pad.Pressed(Pad_A);
    input.back = input.back || pad.Pressed(Pad_B) || pad.Pressed(Pad_Back) || pad.Pressed(Pad_Start);
    input.key = m_chatKey.empty() ? nullptr : m_chatKey.c_str();
    m_chat.Update(input, Now());
    m_chatKey.clear();
    if (!SplitTest::Enabled()) return;
    static string s_logged;
    char state[256];
    m_chat.Describe(state, sizeof(state));
    if (s_logged != state) CryLogAlways("[SplitTest] CHATPAGE %s", state);
    s_logged = state;
}

void CSplitMenu::ChatKey(const SInputEvent& event)
{
    SplitChat::Input& input = m_chatInput;
    if (m_chat.WantsKey())
    {
        if (event.keyId == eKI_Escape) input.back = true;
        else if (event.deviceId == eDI_Keyboard || event.deviceId == eDI_Mouse) m_chatKey = event.keyName.c_str();
        return;
    }
    switch (event.keyId)
    {
    case eKI_Up: case eKI_MouseWheelUp: input.up = -1; break;
    case eKI_Down: case eKI_MouseWheelDown: input.up = 1; break;
    case eKI_Left: input.side = -1; break;
    case eKI_Right: input.side = 1; break;
    case eKI_Enter: case eKI_NP_Enter: case eKI_Space: input.accept = true; break;
    case eKI_Escape: case eKI_Backspace: case eKI_F2: input.back = true; break;
    case eKI_Mouse1: input.click = MousePosition(input.x, input.y); break;
    default: break;
    }
}

// In the lobby the launcher carries the messages: what is said here goes into lobby-chat-ask.txt, what was said comes in
// lobby-chat.cfg (SplitChat::ReadLines).
bool CSplitMenu::LobbyChatKey(const SInputEvent& event)
{
    using namespace SplitChat;
    if (event.deviceId != eDI_Keyboard) return m_lobbyTyping;
    if (!m_lobbyTyping)
    {
        if (event.state != eIS_Pressed || m_lobbySure || m_lobbyAsked || m_lobby.state == SplitOnline::Lobby::Opening) return false;
        if (m_keyboardPlayer < 1 || m_keyboardPlayer > m_players || !IsKey(m_lobbyChat, event.keyName.c_str())) return false;
        m_lobbyTyping = true;
        m_lobbyTypingKey = event.keyId;
        m_lobbyNote = 0;
        m_lobbyTypist.Begin();
        return true;
    }
    if (event.keyId == m_lobbyTypingKey) { if (event.state == eIS_Released) m_lobbyTypingKey = -1; return true; }
    const Typist::Result result = m_lobbyTypist.OnKey(event);
    if (result == Typist::Nothing) return true;
    const Text text = Clean(m_lobbyTypist.line.text.text);
    if (result == Typist::Send && text.text[0])
    {
        if (!m_lobbyLimit.Take(Now())) { m_lobbyNote = Now() + 2; return true; }
        char coded[kCoded];
        Encode(text, coded);
        string line;
        line.Format("%d %s", ++m_lobbySent, coded);
        // The last few stay in the file: the launcher looks at it five times a second.
        m_lobbySaid.push_back(line);
        if (m_lobbySaid.size() > size_t(kMany)) m_lobbySaid.erase(m_lobbySaid.begin());
        if (FILE* file = fopen((SplitScreen::DataFolder() + "\\lobby-chat-ask.txt").c_str(), "w"))
        {
            for (const string& said : m_lobbySaid) fprintf(file, "%s\n", said.c_str());
            fputs("end\n", file);
            fclose(file);
        }
    }
    m_lobbyTyping = false;
    return true;
}

void CSplitMenu::UpdateLobbyChat()
{
    using namespace SplitChat;
    FILE* file = fopen((SplitScreen::DataFolder() + "\\lobby-chat.cfg").c_str(), "r");
    if (!file) return;
    char text[4096] = {};
    text[fread(text, 1, sizeof(text) - 1, file)] = 0;
    fclose(file);
    LobbyLine lines[8];
    const int count = ReadLines(text, lines);
    for (int i = 0; i < count; ++i)
    {
        if (lines[i].id <= m_lobbyLast) continue;
        m_lobbyLast = lines[i].id;
        string name = m_lobby.players[lines[i].place - 1].name;
        if (name.empty()) name.Format("PLAYER %d", lines[i].place);
        m_lobbyLog.Add(lines[i].place, name.c_str(), lines[i].text, Now());
        if (!SplitTest::Enabled()) continue;
        char coded[kCoded];
        Encode(lines[i].text, coded);
        CryLogAlways("[SplitTest] LOBBYCHAT GOT number=%d name=%s text=%s", lines[i].place, name.c_str(), coded);
    }
}

void CSplitMenu::DrawLobbyChat()
{
    SMenuCanvas canvas(*this);
    if (m_lobbyTyping) m_lobbyTypist.Repeat();
    if (!m_lobbyTyping && !m_lobbyLog.count)
    {
        if (m_keyboardPlayer < 1 || m_keyboardPlayer > m_players) return;
        char hint[64];
        sprintf_s(hint, "%s   CHAT", SplitChat::KeyText(m_lobbyChat));
        canvas.Label(210, 464, hint, 15, {0.62f, 0.67f, 0.64f}, 1, true);
        return;
    }
    SplitChat::View view;
    view.log = &m_lobbyLog;
    view.time = Now();
    for (int p = 0, own = 0; p < MaxPlayers; ++p) if ((m_lobby.here >> p & 1) && ++own == m_keyboardPlayer) view.number = p + 1;
    if (m_lobbyTyping) view.line = &m_lobbyTypist.line;
    if (view.time < m_lobbyNote) view.note = "WAIT A MOMENT, THEN PRESS ENTER AGAIN";
    SplitChat::Settings settings = m_lobbyChat;
    settings.opacity = 100;
    // Over the help about the firewall, which the lobby needs only until somebody is in; never over a question.
    const bool message = m_lobbySure || m_lobbyAsked || Now() < m_messageUntil;
    const SplitArt::Area area = message ? SplitArt::Area{40, 504, 720, 44} : SplitArt::Area{40, 464, 720, 84};
    SplitChat::Draw(canvas, view, settings, &area);
}

// ---- Names

SplitArt::Area CSplitMenu::NameBox() const
{
    const float square = SMenuCanvas(*this).square;
    if (!m_open)
    {
        const SplitPlayers::Places place = SplitPlayers::Place(square, PauseRows());
        return {place.x, place.y, place.w, place.h};
    }
    const float w = min(760.0f, 460 * square);
    return {400 - w * 0.5f, 88, w, 424};
}

void CSplitMenu::OpenName(int number, const string& name, int pad)
{
    m_name.Begin(number, name.c_str());
    m_namePad = pad;
    m_dragPad = -1;
    for (SPointer& pointer : m_pointers) pointer = SPointer();
    if (SplitTest::Enabled()) CryLogAlways("[SplitTest] NAME open=1 player=%d text=%s key=%d", number, m_name.text, m_name.key);
}

void CSplitMenu::CloseName(bool keep)
{
    m_name.on = false;
    const string name = SplitPlayers::Clean(m_name.text).text;
    if (keep && !m_open) SplitScreen::SetOwnName(name);
    else if (keep)
    {
        m_names[m_name.number - 1] = name;
        SplitScreen::WriteName(m_name.number, name);
        CryLogAlways("[SplitScreen] Menu: player %d is called %s", m_name.number, name.empty() ? "(no name)" : name.c_str());
    }
    if (SplitTest::Enabled()) CryLogAlways("[SplitTest] NAME open=0 kept=%d", keep ? 1 : 0);
}

void CSplitMenu::PressName(int key)
{
    if (key == SplitPlayers::Key_Ok) { CloseName(true); return; }
    if (key == SplitPlayers::Key_Cancel) { CloseName(false); return; }
    if (key == SplitPlayers::Key_Delete) m_name.Delete();
    else m_name.Add(SplitPlayers::KeyLetter(key));
}

void CSplitMenu::NamePad(const SPad& pad)
{
    const int up = (pad.nav & Pad_Up) ? -1 : (pad.nav & Pad_Down) ? 1 : 0, side = (pad.nav & Pad_Left) ? -1 : (pad.nav & Pad_Right) ? 1 : 0;
    if (up || side) m_name.key = SplitPlayers::KeyMove(m_name.key, up, side);
    if (pad.Pressed(Pad_X)) m_name.Delete();
    if (pad.Pressed(Pad_Y)) m_name.Add(' ');
    if (pad.Pressed(Pad_Start)) { CloseName(true); return; }
    if (pad.Pressed(Pad_B) || pad.Pressed(Pad_Back)) { CloseName(false); return; }
    if (pad.Pressed(Pad_A)) PressName(m_name.key);
    if (m_name.on && SplitTest::Enabled() && (pad.nav || pad.Pressed(Pad_A | Pad_X | Pad_Y))) CryLogAlways("[SplitTest] NAME open=1 player=%d text=%s key=%d", m_name.number, m_name.text, m_name.key);
}

void CSplitMenu::NameKey(const SInputEvent& event)
{
    if (event.state != eIS_Pressed) return;
    if (const char letter = KeyLetter(event.keyId)) m_name.Add(letter);
    else switch (event.keyId)
    {
    case eKI_Space: m_name.Add(' '); break;
    case eKI_Minus: case eKI_NP_Substract: m_name.Add('-'); break;
    case eKI_Period: case eKI_NP_Period: m_name.Add('.'); break;
    case eKI_Backspace: case eKI_Delete: m_name.Delete(); break;
    case eKI_Up: m_name.key = SplitPlayers::KeyMove(m_name.key, -1, 0); break;
    case eKI_Down: m_name.key = SplitPlayers::KeyMove(m_name.key, 1, 0); break;
    case eKI_Left: m_name.key = SplitPlayers::KeyMove(m_name.key, 0, -1); break;
    case eKI_Right: m_name.key = SplitPlayers::KeyMove(m_name.key, 0, 1); break;
    case eKI_Enter: case eKI_NP_Enter: CloseName(m_name.key != SplitPlayers::Key_Cancel); return;
    case eKI_Escape: case eKI_F2: CloseName(false); return;
    case eKI_Mouse1:
    {
        float x = 0, y = 0;
        const int key = MousePosition(x, y) ? SplitPlayers::KeyAt(NameBox(), SMenuCanvas(*this).square, x, y) : -1;
        if (key < 0) break;
        m_name.key = key;
        PressName(key);
        break;
    }
    default: break;
    }
    if (m_name.on && SplitTest::Enabled()) CryLogAlways("[SplitTest] NAME open=1 player=%d text=%s key=%d", m_name.number, m_name.text, m_name.key);
}

void CSplitMenu::DrawName()
{
    SMenuCanvas canvas(*this);
    const bool pad = m_open ? m_namePad >= 0 : !KeyboardWindow();
    const SplitButtons::Hint hint(pad ? "{A} TYPE   {X} DELETE   {Y} SPACE   {START} OK   {B} BACK" : "TYPE IT      ENTER  OK      ESC  BACK");
    SplitPlayers::TypingBox(canvas, NameBox(), m_name, hint, Now());
}

// Everybody in the game: from the server's list, and who is on the way from the launcher's.
void CSplitMenu::DrawPlayers(float x, float y, float w, int columns)
{
    const SplitScreen::Team& team = SplitScreen::CurrentTeam();
    const SplitPlayers::List& list = SplitScreen::Players();
    IActorSystem* actors = g_pGame->GetIGameFramework()->GetIActorSystem();
    auto* storage = g_pGame->GetSynchedStorage();
    SplitPlayers::Panel panel;
    char states[MaxPlayers][32] = {}, code[16] = {};
    for (int p = 0; p < MaxPlayers; ++p)
    {
        const SplitPlayers::Entry& entry = list.players[p];
        const bool here = team.players[p].in, away = (team.remote >> p & 1) != 0, self = p + 1 == SplitScreen::Player();
        if (!entry.in && !here && !away) continue;
        SplitPlayers::Row& row = panel.rows[p];
        row.number = p + 1;
        row.name = SplitScreen::PlayerName(p + 1);
        row.where = self ? "YOU" : !team.online ? "PLAYING" : here ? "THIS PC" : !p ? "HOST" : "ANOTHER PC";
        row.state = states[p];
        row.ping = entry.in ? entry.ping : -1;
        char inside[16];
        sprintf_s(inside, "Player%d", p + 1);
        IEntity* entity = gEnv->pEntitySystem->FindEntityByName(inside);
        IActor* actor = entity && actors ? actors->GetActor(entity->GetId()) : nullptr;
        int downed = 0, health = actor ? actor->GetHealth() : 100;
        if (actor && storage)
        {
            storage->GetEntityValue(entity->GetId(), 32060, downed);
            storage->GetEntityValue(entity->GetId(), 32090, health);
        }
        if (self && team.online == 2 && SplitScreen::PlayersAge() > 4) strcpy_s(states[p], "NO ANSWER FROM THE HOST");
        else if (entry.quiet) strcpy_s(states[p], "CONNECTION LOST, WAITING");
        else if (downed > 0) sprintf_s(states[p], "DOWN  %d", downed);
        else if (entry.in && actor && health <= 0) strcpy_s(states[p], "OUT, COMES BACK SOON");
        row.alert = states[p][0] != 0;
        if (!entry.in && !row.alert) strcpy_s(states[p], "JOINING");
    }
    // Online co-op: the code, for somebody who joins later.
    if (team.online == 1 && ReadCodes()) SplitOnline::Spaced(m_hostCode.c_str(), code);
    panel.code = code;
    SMenuCanvas canvas(*this);
    SplitPlayers::DrawList(canvas, panel, x, y, w, columns);
}

// The setup screen: each player's name in their view, a button to change it.
string CSplitMenu::SetupName(int player) const
{
    if (!m_names[player].empty()) return m_names[player];
    string name;
    name.Format("PLAYER %d", player + 1);
    return name;
}
void CSplitMenu::NameRect(int player, float& x, float& y, float& w, float& h) const
{
    float px, py, pw, ph;
    PlayerRect(player, px, py, pw, ph);
    const float icon = m_padOf[player] >= 0 ? min(46.0f, ph * 0.34f) : 0;
    w = min(pw - 10, SplitArt::TextWidth(SetupName(player).c_str(), 20, 1) + 20);
    x = px + (pw - w) * 0.5f;
    y = py + ph * 0.5f - (icon > 0 ? icon * 0.5f + 23 : 24);
    h = 22;
}
int CSplitMenu::NameAt(float x, float y) const
{
    for (int p = 0; p < m_players; ++p)
    {
        float nx, ny, nw, nh;
        NameRect(p, nx, ny, nw, nh);
        if (x >= nx && x <= nx + nw && y >= ny && y <= ny + nh) return p;
    }
    return -1;
}

// Keyboard and mouse on the pause menu; the game hears none of it.
void CSplitMenu::PauseKey(const SInputEvent& event)
{
    if (event.state != eIS_Pressed) return;
    if (m_controls.IsOpen()) { ControlsKey(event); return; }
    if (m_name.on) { NameKey(event); return; }
    if (m_chat.IsOpen()) { ChatKey(event); return; }
    switch (event.keyId)
    {
    case eKI_Up: m_pauseKeys |= Pad_Up; break;
    case eKI_Down: m_pauseKeys |= Pad_Down; break;
    case eKI_Left: m_pauseKeys |= Pad_Left; break;
    case eKI_Right: m_pauseKeys |= Pad_Right; break;
    case eKI_Enter: case eKI_NP_Enter: case eKI_Space: m_pauseKeys |= Pad_A; break;
    case eKI_Escape: case eKI_Backspace: case eKI_F2: m_pauseKeys |= Pad_B; break;
    case eKI_Mouse1:
    {
        float x = 0, y = 0;
        if (!MousePosition(x, y)) break;
        const float square = SMenuCanvas(*this).square;
        const SplitPlayers::Places place = SplitPlayers::Place(square, PauseRows());
        const float center = place.x + place.w * 0.5f;
        if (fabsf(x - center) > place.w * 0.5f) break;
        if (m_leaveAsked)
        {
            if (y > place.y + place.h - 46 && y < place.y + place.h) m_pauseKeys |= x < center ? Pad_A : Pad_B;
            break;
        }
        const float at = (y - place.y - place.top) / place.step;
        if (at < 0 || int(at) >= PauseRows()) break;
        const int row = PauseRowAt(int(at));
        m_pauseRow = row;
        // Left of the value's middle is "<".
        const string text = PauseText(row);
        const float size = SplitArt::Fit(text.c_str(), PauseLetters(place.step), place.w - 36 * square, square);
        const float middle = SplitArt::ArrowMiddle(text.c_str(), center - SplitArt::TextWidth(text.c_str(), size, square) * 0.5f, size, square);
        const bool value = row == Pause_LookSpeed || row == Pause_Suit || row == Pause_Invert || row == Pause_Buttons || row == Pause_Tags;
        m_pauseKeys |= !value ? Pad_A : x < middle ? Pad_Left : Pad_Right;
        break;
    }
    default: break;
    }
}

string CSplitMenu::PauseText(int row) const
{
    ICVar* invert = gEnv->pConsole->GetCVar("cl_invertController");
    string text;
    switch (row)
    {
    case Pause_Resume: text = "RESUME"; break;
    case Pause_Team: text = "SPLITSCREEN CO-OP"; break;
    case Pause_Name: text.Format("NAME   %s", SplitScreen::OwnName().empty() ? "(NONE)" : SplitScreen::OwnName().c_str()); break;
    case Pause_Suit: text.Format("SUIT   <  %s  >", SplitLook::Name(SplitLook::Own())); break;
    case Pause_Controls: text = "CONTROLS"; break;
    case Pause_LookSpeed: text.Format("LOOK SPEED   <  %d  >", int(g_pGameCVars->cl_controllersensitivity + 0.5f)); break;
    case Pause_Invert: text.Format("INVERT LOOK   <  %s  >", invert && invert->GetIVal() ? "ON" : "OFF"); break;
    case Pause_Buttons: text.Format("BUTTON NAMES   <  %s  >", SplitButtons::StyleName(SplitButtons::Current())); break;
    case Pause_Tags: text.Format("TEAMMATE TAGS   <  %s  >", SplitScreen::TeammateTags() ? "ON" : "OFF"); break;
    case Pause_Chat: text = "CHAT"; break;
    case Pause_Leave: text = "LEAVE GAME"; break;
    }
    return text;
}

void CSplitMenu::DrawPause()
{
    const bool keys = KeyboardWindow();
    // The layout is 800x600 whatever the window's shape: keep the panel as wide as its text needs.
    const float width = gEnv->pRenderer->GetWidth() > 0 ? float(gEnv->pRenderer->GetWidth()) : 800.0f;
    const float square = gEnv->pRenderer->GetHeight() * 800.0f / (width * 600.0f);
    const SplitPlayers::Places place = SplitPlayers::Place(square, PauseRows());
    const float w = place.w, x = place.x, top = place.y, step = place.step, center = x + w * 0.5f, hint = top + place.h - 32;
    const int index = SplitScreen::Player() - 1;
    const float* c = index >= 0 && index < MaxPlayers ? kPlayerColor[index] : kAccent;
    DrawRect(0, 0, 800, 600, 0, 0, 0, 0.45f);
    DrawPlayers(place.listX, place.listY, place.listW, place.columns);
    if (m_name.on) { DrawName(); return; }
    DrawRect(x, top, w, place.h, 0.02f, 0.03f, 0.03f, 0.92f);
    DrawRect(x, top, w, 3, c[0], c[1], c[2], 1);
    const char* title = SplitScreen::PlayerName(SplitScreen::Player());
    DrawLabel(center, top + 14, title, SplitArt::Fit(title, 30, w - 24 * square, square), c[0], c[1], c[2], 1, true);
    if (m_leaveAsked)
    {
        DrawLabel(center, top + 110, "LEAVE THE GAME?", 28, 1, 1, 1, 1, true);
        int others = 0;
        for (int p = 0; p < MaxPlayers; ++p) if (p != index && (SplitScreen::CurrentTeam().players[p].in || (SplitScreen::CurrentTeam().remote >> p & 1))) ++others;
        const bool host = index == 0;   // player 1 is the host: the launcher ends the game for everyone
        DrawLabel(center, top + 154, others ? host ? "PLAYER 1 IS THE HOST." : "THE OTHERS PLAY ON." : "NOBODY ELSE IS PLAYING.", 20, 0.8f, 0.83f, 0.8f, 1, true);
        DrawLabel(center, top + 178, SplitButtons::Hint(others ? host ? "THIS ENDS THE GAME FOR ALL PLAYERS." : keys ? "PRESS F2 TO COME BACK." : "PRESS {START} TO COME BACK." : "THIS ENDS THE GAME."), 20, 0.8f, 0.83f, 0.8f, 1, true);
        DrawLabel(center, hint, SplitButtons::Hint(keys ? "ENTER  LEAVE      ESC  STAY" : "{A}  LEAVE      {B}  STAY"), 19, 0.7f, 0.75f, 0.72f, 1, true);
        return;
    }
    for (int seen = 0; seen < PauseRows(); ++seen)
    {
        const int row = PauseRowAt(seen);
        const float y = top + place.top + seen * step;
        const bool selected = row == m_pauseRow;
        DrawRect(x + 14 * square, y, w - 28 * square, step - 8, selected ? kAccent[0] * 0.35f : 0.08f, selected ? kAccent[1] * 0.35f : 0.1f, selected ? kAccent[2] * 0.35f : 0.1f, 0.9f);
        if (selected) DrawRect(x + 14 * square, y, 4 * square, step - 8, kAccent[0], kAccent[1], kAccent[2], 1);
        const string text = PauseText(row);
        const float letters = PauseLetters(step);
        DrawLabel(center, y + (step - 8) * 0.5f - letters * 0.5f, text.c_str(), SplitArt::Fit(text.c_str(), letters, w - 36 * square, square), 1, 1, 1, 1, true);
    }
    const bool value = m_pauseRow == Pause_LookSpeed || m_pauseRow == Pause_Suit || m_pauseRow == Pause_Invert || m_pauseRow == Pause_Buttons || m_pauseRow == Pause_Tags;
    DrawLabel(center, hint, SplitButtons::Hint(keys ? value ? "LEFT / RIGHT  CHANGE      ESC  BACK" : "ARROWS + ENTER, OR CLICK      ESC  BACK" : value ? "LEFT / RIGHT  CHANGE      {B}  BACK" : "{A}  SELECT      {B}  BACK"), 19, 0.6f, 0.65f, 0.62f, 1, true);
}

void CSplitMenu::DrawInGame()
{
    DrawOverlays();
    if (!m_paused && gEnv->pRenderer && !SplitScreen::LobbyWaiting())
    {
        SMenuCanvas canvas(*this);
        SplitChat::DrawInGame(canvas);
    }
    if (m_paused) UpdatePause();
    if (m_paused && gEnv->pRenderer)
    {
        if (m_team)
        {
            SMenuCanvas canvas(*this);
            SplitArt::TeamPage(canvas, m_view);
        }
        else if (m_controls.IsOpen()) DrawControls();
        else if (m_chat.IsOpen())
        {
            SMenuCanvas canvas(*this);
            m_chat.Draw(canvas);
        }
        else DrawPause();
    }
    // Who joined, left or changed pads: shown to everyone, over the pause menu too.
    string text;
    const float alpha = gEnv->pRenderer && !SplitScreen::CinemaOn() && !SplitScreen::LobbyWaiting() ? SplitScreen::Notice(text) : 0;
    if (alpha > 0)
    {
        SMenuCanvas canvas(*this);
        // Above the pause panel, and between the lines of its page.
        const bool page = m_paused && (m_team || m_controls.IsOpen() || m_chat.IsOpen());
        const float size = SplitArt::Fit(text.c_str(), page ? 18.0f : 21.0f, 740, canvas.square);
        const float w = SplitArt::TextWidth(text.c_str(), size, canvas.square) + 36 * canvas.square;
        const float y = page ? 533.0f : m_paused ? SplitPlayers::Place(canvas.square, PauseRows()).y - 36 : 118.0f;
        canvas.Rect(400 - w * 0.5f, y, w, page ? 26.0f : 30.0f, {0.02f, 0.03f, 0.03f}, 0.75f * alpha);
        canvas.Rect(400 - w * 0.5f, y, w, 2, SplitArt::kAccent, alpha);
        canvas.Label(400, y + 4, text.c_str(), size, SplitArt::kAccent, alpha, true);
    }
}

// The keyboard player's window, every frame: opens the pause menu after the button or F2.
void CSplitMenu::UpdateInGame()
{
    SplitChat::Update();
    if (!m_teamAsked) return;
    CFlashMenuObject* menu = g_pGame->GetMenu();
    if (menu && menu->IsActive()) { menu->HideInGameMenuNextFrame(true); return; }
    m_teamAsked = false;
    if (m_paused || !m_framework->GetClientActor()) return;
    OpenPause();
}

// The window of the player with keyboard and mouse.
bool CSplitMenu::KeyboardWindow() const { return m_inGame && m_framework && !SplitScreen::PadPlayer(); }

void CSplitMenu::SetMouse(bool on)
{
    if (on == m_mouseShown) return;
    m_mouseShown = on;
    if (on)
    {
        // Keys held now are let go for the game; from here on nothing else hears them.
        if (gEnv->pInput)
        {
            gEnv->pInput->ClearKeyState();
            m_previousExclusive = gEnv->pInput->GetExclusiveListener();
            gEnv->pInput->SetExclusiveListener(this);
        }
        if (gEnv->pHardwareMouse) gEnv->pHardwareMouse->IncrementCounter();
        return;
    }
    if (gEnv->pInput && gEnv->pInput->GetExclusiveListener() == this) gEnv->pInput->SetExclusiveListener(m_previousExclusive);
    m_previousExclusive = nullptr;
    if (gEnv->pInput) gEnv->pInput->ClearKeyState();
    if (gEnv->pHardwareMouse) gEnv->pHardwareMouse->DecrementCounter();
}

void CSplitMenu::OpenTeam(bool mouse)
{
    if (!SplitScreen::CurrentTeam().seq)
    {
        CryLogAlways("[SplitScreen] Splitscreen page: no session file");
        return;
    }
    m_team = true;
    m_teamAskedAt = -1;
    m_teamPad = SplitScreen::Pad();
    m_teamText.clear();
    m_view = SplitArt::TeamView();
    m_view.mouse = mouse;
    m_view.focus = mouse ? -1 : SplitScreen::Player() - 1;
    FillTeamView();
    // The keyboard player can use both, however the page was opened; the last one touched counts.
    if (m_inGame && m_framework) SetMouse(true);
    CryLogAlways("[SplitScreen] Splitscreen page opened (%s)", mouse ? "mouse" : "pad");
}

void CSplitMenu::CloseTeam()
{
    m_team = false;
    SetMouse(KeyboardWindow());   // back on the pause menu
    CryLogAlways("[SplitScreen] Splitscreen page closed");
}

void CSplitMenu::TeamMessage(const char* text, bool problem, float seconds)
{
    m_teamText = text;
    m_teamProblem = problem;
    m_teamTextUntil = Now() + seconds;
}

void CSplitMenu::FillTeamView()
{
    const SplitScreen::Team& team = SplitScreen::CurrentTeam();
    for (int p = 0; p < MaxPlayers; ++p)
    {
        const SplitScreen::TeamPlayer& from = team.players[p];
        SplitArt::TeamView::Player& to = m_view.players[p];
        to.in = from.in;
        to.pad = from.pad;
        to.name = SplitScreen::PlayerName(p + 1);
        to.x = float(from.x); to.y = float(from.y); to.w = float(from.w); to.h = float(from.h);
    }
    m_view.keyboard = team.keyboard;
    m_view.self = SplitScreen::Player();
    m_view.connected = team.connected;
    m_view.layout = m_view.Count() == 2 && team.layout != 2 ? (team.layout == 1 ? "SWITCH TO TOP / BOTTOM      " : "SWITCH TO SIDE BY SIDE      ") : nullptr;
    m_view.message = Now() < m_teamTextUntil ? m_teamText.c_str() : nullptr;
    m_view.problem = m_teamProblem;
    m_view.time = Now();
}

void CSplitMenu::DropPad(int slot)
{
    const int pad = m_view.held;
    m_view.held = -1;
    if (pad < 0 || slot < 0 || slot >= MaxPlayers || !m_view.players[slot].in) return;
    const int from = m_view.Holder(pad);
    if (from == slot)
    {
        if (SplitTest::Enabled()) CryLogAlways("[SplitTest] TEAM pad %d is with player %d already", pad + 1, slot + 1);
        return;
    }
    if (from < 0 && !m_view.Free(pad)) return;   // switched off meanwhile
    const int other = m_view.players[slot].pad;
    if (from >= 0 && other < 0 && m_view.keyboard != from + 1)
    {
        char text[64];
        sprintf_s(text, "PLAYER %d WOULD HAVE NO CONTROLLER", from + 1);
        TeamMessage(text, true);
        return;
    }
    int pads[MaxPlayers];
    for (int p = 0; p < MaxPlayers; ++p) pads[p] = m_view.players[p].in ? m_view.players[p].pad : -1;
    if (from >= 0) pads[from] = other;
    pads[slot] = pad;
    m_teamSeq = SplitScreen::CurrentTeam().seq;
    if (SplitScreen::RequestPads(pads))
    {
        m_teamAskedAt = Now();
        TeamMessage("CHANGING...", false);
    }
    else TeamMessage("THIS CANNOT BE CHANGED NOW", true);
}

void CSplitMenu::SwitchLayout()
{
    if (!m_view.layout || m_teamAskedAt >= 0) return;
    m_teamSeq = SplitScreen::CurrentTeam().seq;
    if (!SplitScreen::RequestLayout(SplitScreen::CurrentTeam().layout == 1 ? 0 : 1)) return;
    m_teamAskedAt = Now();
    TeamMessage("CHANGING...", false);
}

void CSplitMenu::UpdateTeam()
{
    // The pad that opened the page plays another view now: this one goes on with its new pad.
    if (!m_view.mouse && SplitScreen::Pad() != m_teamPad) { ClosePause(); return; }
    if (m_teamAskedAt >= 0)
    {
        if (SplitScreen::CurrentTeam().seq != m_teamSeq) { m_teamAskedAt = -1; m_teamTextUntil = 0; }
        else if (Now() - m_teamAskedAt > 4) { m_teamAskedAt = -1; TeamMessage("THE LAUNCHER DOES NOT ANSWER", true); }
    }
    FillTeamView();
    SMenuCanvas canvas(*this);
    const float square = canvas.square;
    // Whatever was selected or held may be gone: a player left, a pad was switched off or joined.
    if (m_view.held >= 0 && m_view.Holder(m_view.held) < 0 && !m_view.Free(m_view.held)) m_view.held = -1;
    if (!m_view.mouse && SplitArt::ItemArea(m_view, square, m_view.focus).w <= 0) m_view.focus = SplitScreen::Player() - 1;
    const SPad& pad = m_pausePad;
    if (m_view.mouse && m_view.held < 0)
    {
        if (pad.Pressed(Pad_B) || pad.Pressed(Pad_Back) || pad.Pressed(Pad_Start)) { CloseTeam(); return; }
        if (pad.Pressed(Pad_Y)) SwitchLayout();
        else if (pad.nav || pad.Pressed(Pad_A))
        {
            // This player's pad takes over from the mouse: the first press only shows where it is.
            m_view.mouse = false;
            m_view.focus = SplitScreen::Player() - 1;
            m_teamPad = SplitScreen::Pad();
        }
    }
    else if (m_view.mouse) MousePosition(m_view.heldX, m_view.heldY);
    else
    {
        const int dx = (pad.nav & Pad_Left) ? -1 : (pad.nav & Pad_Right) ? 1 : 0;
        const int dy = dx ? 0 : (pad.nav & Pad_Up) ? -1 : (pad.nav & Pad_Down) ? 1 : 0;
        if (dx || dy) m_view.focus = SplitArt::NextItem(m_view, square, m_view.focus, dx, dy, m_view.held >= 0);
        if (m_view.held >= 0)
        {
            // The icon follows the selected view, a little above its own pad.
            const SplitArt::Area to = SplitArt::ItemArea(m_view, square, m_view.focus);
            const float step = min(1.0f, gEnv->pTimer->GetRealFrameTime() * 14);
            m_view.heldX += (to.CenterX() + 16 * square - m_view.heldX) * step;
            m_view.heldY += (to.CenterY() - 12 - m_view.heldY) * step;
        }
        const bool back = pad.Pressed(Pad_B) || pad.Pressed(Pad_Back) || pad.Pressed(Pad_Start);
        if (pad.Pressed(Pad_A))
        {
            if (m_view.held >= 0) DropPad(m_view.focus);
            else if (m_teamAskedAt < 0)
            {
                m_view.held = SplitArt::PadOn(m_view, m_view.focus);
                const SplitArt::Area at = SplitArt::ItemArea(m_view, square, m_view.focus);
                m_view.heldX = at.CenterX();
                m_view.heldY = at.CenterY();
                // From the free pads the way goes up to the views.
                if (m_view.held >= 0 && m_view.focus >= 4) m_view.focus = SplitScreen::Player() - 1;
            }
        }
        else if (back && m_view.held >= 0) m_view.held = -1;
        else if (back) { CloseTeam(); return; }
        else if (pad.Pressed(Pad_Y)) SwitchLayout();
    }
    if (!SplitTest::Enabled()) return;
    static string s_logged;
    string state;
    state.Format("open=1 mouse=%d focus=%d held=%d pads=%d,%d,%d,%d connected=%u message=\"%s\"", m_view.mouse ? 1 : 0, m_view.focus, m_view.held + 1,
        m_view.players[0].pad + 1, m_view.players[1].pad + 1, m_view.players[2].pad + 1, m_view.players[3].pad + 1, m_view.connected, m_view.message ? m_view.message : "");
    if (state != s_logged) CryLogAlways("[SplitTest] TEAM %s", state.c_str());
    s_logged = state;
}

// Keyboard and mouse while the page is open; the game hears none of it.
void CSplitMenu::TeamKey(const SInputEvent& event)
{
    if (event.keyId == eKI_Mouse1)
    {
        float x = 0, y = 0;
        if (!MousePosition(x, y)) return;
        SMenuCanvas canvas(*this);
        const int item = SplitArt::ItemAt(m_view, canvas.square, x, y);
        if (event.state == eIS_Pressed && m_teamAskedAt < 0)
        {
            m_view.mouse = true;
            m_view.focus = -1;
            m_view.held = SplitArt::PadOn(m_view, item);
            m_view.heldX = x;
            m_view.heldY = y;
        }
        else if (event.state == eIS_Released && m_view.mouse && m_view.held >= 0) { if (item >= 0 && item < MaxPlayers) DropPad(item); else m_view.held = -1; }
        return;
    }
    if (event.state != eIS_Pressed) return;
    if (event.keyId == eKI_Escape || event.keyId == eKI_F2) CloseTeam();
    else if (event.keyId == eKI_L) SwitchLayout();
}

void CSplitMenu::DrawOverlays()
{
    // Split windows never Init the menu (it lives on the main menu only): no m_framework here.
    IGameFramework* framework = g_pGame ? g_pGame->GetIGameFramework() : nullptr;
    if (!SplitScreen::Enabled() || !framework || !gEnv->pRenderer) return;
    if (SplitScreen::LobbyWaiting() && SplitScreen::CurrentTeam().online)
    {
        DrawGathering();
        return;
    }
    m_gatherButtons = 0xFFFF;
    if (m_gathering) { m_gathering = false; InterlockedIncrement(&g_tapRun); }
    if (SplitScreen::LobbyWaiting())
    {
        const int index = SplitScreen::Player() - 1;
        const float* c = index >= 0 && index < MaxPlayers ? kPlayerColor[index] : kAccent;
        DrawRect(0, 0, 800, 600, 0.02f, 0.03f, 0.03f, 1);
        const float square = SMenuCanvas(*this).square, listW = min(760.0f, 300 * square);
        DrawPlayers(400 - listW * 0.5f, 350, listW, 1);
        DrawLabel(400, 250, SplitScreen::PlayerName(SplitScreen::Player()), 28, c[0], c[1], c[2], 1, true);
        DrawRect(300, 290, 200, 2, c[0], c[1], c[2], 0.8f);
        const int dots = int(SplitScreen::Seconds() * 2) % 4;
        char text[64];
        sprintf_s(text, "WAITING FOR THE OTHER PLAYERS%.*s", dots, "...");
        DrawLabel(400, 305, text, 14, 0.85f, 0.85f, 0.85f, 1, true);
        return;
    }
    // The opening scene starts a moment after the wait: stay dark until it plays.
    const float ended = SplitScreen::LobbyEnded();
    if (ended > 0)
    {
        const float since = SplitScreen::Seconds() - ended;
        bool playing = false;
        if (gEnv->pMovieSystem)
            if (ISequenceIt* it = gEnv->pMovieSystem->GetSequences(true, true))
            {
                playing = it->first() != nullptr;
                it->Release();
            }
        if (since < 2 && !playing)
        {
            DrawRect(0, 0, 800, 600, 0.02f, 0.03f, 0.03f, 1);
            return;
        }
    }
    IActor* local = framework->GetClientActor();
    const float now = SplitScreen::Seconds();
    const float square = SMenuCanvas(*this).square;
    // Online co-op, on a guest's PC: the game stands still until the host answers again.
    const float silence = SplitScreen::CurrentTeam().online == 2 && !framework->IsInLevelLoad() ? SplitScreen::PlayersAge() : -1;
    if (silence > 4)
    {
        char text[64];
        sprintf_s(text, "NO ANSWER FROM THE HOST, WAITING  (%d)", int(silence));
        const float size = SplitArt::Fit(text, 20, 740, square), w = SplitArt::TextWidth(text, size, square) + 40 * square;
        DrawRect(400 - w * 0.5f, 20, w, 30, 0, 0, 0, 0.65f);
        DrawLabel(400, 25, text, size, 0.95f, 0.7f, 0.25f, 1, true);
    }
    // A box as wide as its longest line: letters are wide in this layout when the window is tall and narrow.
    auto box = [this, square](float y, float h, const char* text, float size, const float (&edge)[3])
    {
        const float w = min(780.0f, SplitArt::TextWidth(text, size, square) + 48 * square);
        DrawRect(400 - w * 0.5f, y, w, h, 0, 0, 0, 0.65f);
        DrawRect(400 - w * 0.5f, y, w, 2, edge[0], edge[1], edge[2], 0.9f);
    };
    if (SplitScreen::PadLost())
    {
        const SplitButtons::Hint what("RECONNECT IT, OR PRESS {START} ON ANOTHER ONE");
        const float size = SplitArt::Fit(what, 19, 740, square), edge[3] = {0.95f, 0.7f, 0.25f};
        box(54, 58, what, size, edge);
        DrawLabel(400, 60, "CONTROLLER DISCONNECTED", 22, 0.95f, 0.7f, 0.25f, 1, true);
        DrawLabel(400, 85, what, size, 0.9f, 0.9f, 0.9f, 1, true);
    }
    DrawTeammates(local);
    const SplitScreen::DownedPanel& downed = SplitScreen::Downed();
    if (downed.shown && local && local->GetHealth() > 0)
    {
        const char* wait = CoopText::Get("revive_wait");
        const float size = SplitArt::Fit(wait, 18, 740, square), edge[3] = {0.9f, 0.2f, 0.15f};
        box(376, 92, wait, size, edge);
        DrawLabel(400, 380, CoopText::Get("revive_title"), 24, 0.95f, 0.3f, 0.25f, 1, true);
        DrawLabel(400, 412, wait, size, 0.9f, 0.9f, 0.9f, 1, true);
        string status;
        if (downed.percent > 0)
        {
            string value;
            value.Format("%d", downed.percent);
            status = CoopText::Format("revive_status_reviving", value.c_str());
        }
        else status.Format("%s  %d", CoopText::Get("revive_status_bleeding"), downed.seconds);
        DrawLabel(400, 438, status.c_str(), 21, 0.95f, 0.75f, 0.3f, 1, true);
        m_deadSince = 0;
        return;
    }
    // Two players in a tank: who drives, who has the turret and with which buttons.
    float turretAlpha = 0;
    const char* turret = SplitTurret::Hint(turretAlpha);
    if (turretAlpha > 0 && !SplitScreen::CinemaOn() && local && local->GetHealth() > 0)
    {
        const float size = SplitArt::Fit(turret, 19, 740, square), w = SplitArt::TextWidth(turret, size, square) + 40 * square;
        DrawRect(400 - w * 0.5f, 160, w, 30, 0, 0, 0, 0.6f * turretAlpha);
        DrawRect(400 - w * 0.5f, 160, w, 2, 0.95f, 0.75f, 0.3f, 0.9f * turretAlpha);
        DrawLabel(400, 165, turret, size, 0.95f, 0.95f, 0.9f, turretAlpha, true);
    }
    // Outside the mission: the server counts down, then it hurts.
    SplitScreen::EdgePanel& edgeOf = SplitScreen::Edge();
    if (edgeOf.seconds >= 0 && now - edgeOf.at < 3 && !SplitScreen::CinemaOn() && local && local->GetHealth() > 0)
    {
        const char* turn = "TURN BACK TO YOUR TEAM";
        const float size = SplitArt::Fit(turn, 18, 740, square), edge[3] = {0.9f, 0.2f, 0.15f};
        box(160, 92, "YOU ARE LEAVING THE MISSION", 24, edge);
        DrawLabel(400, 164, "YOU ARE LEAVING THE MISSION", SplitArt::Fit("YOU ARE LEAVING THE MISSION", 24, 740, square), 0.95f, 0.3f, 0.25f, 1, true);
        DrawLabel(400, 196, turn, size, 0.9f, 0.9f, 0.9f, 1, true);
        char left[32];
        if (edgeOf.seconds > 0) sprintf_s(left, "%d", edgeOf.seconds);
        else sprintf_s(left, "DANGER");
        DrawLabel(400, 222, left, 21, 0.95f, 0.75f, 0.3f, 1, true);
        static int s_logged = -1;
        static float s_loggedAt = -10;
        if (edgeOf.seconds != s_logged || now - s_loggedAt > 3) CryLogAlways("[SplitScreen] EDGE warning on the screen, seconds=%d", edgeOf.seconds);
        s_logged = edgeOf.seconds;
        s_loggedAt = now;
    }
    // Bled out: the game waits for fire before it respawns the player, and says nothing.
    CActor* actor = static_cast<CActor*>(local);
    if (!actor || actor->GetHealth() > 0 || actor->GetSpectatorMode() || framework->IsInLevelLoad())
    {
        m_deadSince = 0;
        return;
    }
    if (m_deadSince <= 0) m_deadSince = now;
    if (now - m_deadSince < 3) return;
    // The server brings them back by itself after 15 s (CCoopRules::UpdateAutoRespawn).
    string prompt = "PRESS FIRE TO RESPAWN";
    if (SplitScreen::Pad() >= 0) prompt.Format("PRESS %s TO RESPAWN", SplitControls::FireWord());
    const int left = int(15.0f - (now - m_deadSince) + 0.999f);
    if (left > 0) { char value[16]; sprintf_s(value, "  (%d)", left); prompt += value; }
    box(396, 40, prompt.c_str(), 22, kAccent);
    DrawLabel(400, 404, prompt.c_str(), 22, kAccent[0], kAccent[1], kAccent[2], 1, true);
}

bool CSplitMenu::DraggedPad(float& x, float& y) const { return m_dragPad >= 0 && MousePosition(x, y); }

// Setup screen: the pad under the mouse, in the row of pads or on a player's view, or -1.
int CSplitMenu::SetupPadAt(float x, float y) const
{
    const float trayX = kMonX + (kMonW - (3 * kChipStep + kChipW)) * 0.5f;
    for (int i = 0; i < MaxPlayers; ++i)
        if (m_pads[i].connected && x >= trayX + i * kChipStep && x <= trayX + i * kChipStep + kChipW && y >= kTrayY && y <= kTrayY + kChipH) return i;
    for (int p = 0; p < m_players; ++p)
    {
        float px, py, pw, ph;
        PlayerRect(p, px, py, pw, ph);
        if (x >= px && x <= px + pw && y >= py && y <= py + ph) return m_padOf[p];
    }
    return -1;
}

void CSplitMenu::Draw()
{
    DrawRect(0, 0, 800, 600, 0.02f, 0.03f, 0.03f, 1.0f);
    if (m_startedAt >= 0)
    {
        DrawLabel(400, 254, m_online ? "ONLINE CO-OP" : "SPLITSCREEN CO-OP", 26, kAccent[0], kAccent[1], kAccent[2], 1, true);
        DrawLabel(400, 318, "STARTING...", 13, 0.86f, 0.86f, 0.86f, 1, true);
        return;
    }
    if (m_controls.IsOpen()) { DrawControls(); return; }
    if (m_page != Page_Setup)
    {
        SMenuCanvas canvas(*this);
        if (m_page == Page_Choice) SplitOnline::ChoicePage(canvas, m_onlineSplit, m_choice);
        else if (m_page == Page_Notice) SplitOnline::NoticePage(canvas, m_notice.c_str());
        else if (m_page == Page_Lobby)
        {
            DrawLobby();
            if (m_name.on) DrawName();
        }
        else
        {
            SplitOnline::Typing typing;
            typing.code = m_code.c_str();
            typing.address = m_address.c_str();
            typing.offer = m_offerAddress;
            typing.atAddress = m_atAddress;
            typing.selected = m_key;
            typing.time = Now();
            if (Now() < m_messageUntil) typing.message = m_message.c_str();
            SplitOnline::CodePage(canvas, typing);
        }
        return;
    }
    DrawRect(0, 0, 800, 56, 0, 0, 0, 0.6f);
    DrawRect(0, 56, 800, 2, kAccent[0], kAccent[1], kAccent[2], 0.8f);
    DrawLabel(400, 14, !m_online ? "SPLITSCREEN CO-OP" : m_joinGame ? "ONLINE CO-OP  -  JOIN" : "ONLINE CO-OP  -  HOST", 26, kAccent[0], kAccent[1], kAccent[2], 1, true);

    // Options.
    const char* labels[] = {"PLAYERS", "SCREEN", "KEYBOARD & MOUSE", "CHAPTER", "DIFFICULTY", "SUBTITLES", "SOUND", "BUTTON NAMES", "TEAMMATE TAGS"};
    for (int row = 0; row < Row_Start; ++row)
    {
        float x, y, w, h;
        RowRect(row, x, y, w, h);
        const bool selected = row == m_row;
        DrawRect(x, y, w, h, selected ? kAccent[0] * 0.35f : 0.08f, selected ? kAccent[1] * 0.35f : 0.1f, selected ? kAccent[2] * 0.35f : 0.1f, 0.85f);
        if (selected) DrawRect(x, y, 4, h, kAccent[0], kAccent[1], kAccent[2], 1);
        DrawLabel(x + 12, y + 1, row == Row_Chapter && m_chapter == m_reached && m_reached > 0 ? "CHAPTER  -  CONTINUE WHERE YOU LEFT OFF" : labels[row], 13, 0.7f, 0.75f, 0.72f, 1);
        DrawLabel(x + 12, y + 14, RowText(row).c_str(), 19, 1, 1, 1, 1);
    }

    // Monitor preview.
    SMenuCanvas canvas(*this);
    DrawRect(kMonX - 4, kMonY - 4, kMonW + 8, kMonH + 8, 0.25f, 0.27f, 0.27f, 1);
    DrawRect(kMonX, kMonY, kMonW, kMonH, 0, 0, 0, 1);
    DrawRect(kMonX + kMonW * 0.5f - 30, kMonY + kMonH + 4, 60, 10, 0.25f, 0.27f, 0.27f, 1);
    for (int p = 0; p < m_players; ++p)
    {
        float x, y, w, h;
        PlayerRect(p, x, y, w, h);
        const float* c = kPlayerColor[p];
        DrawRect(x + 2, y + 2, w - 4, h - 4, c[0] * 0.25f, c[1] * 0.25f, c[2] * 0.25f, 1);
        DrawRect(x + 2, y + 2, w - 4, 3, c[0], c[1], c[2], 1);
        const string name = SetupName(p);
        float nameX, nameY, nameW, nameH;
        NameRect(p, nameX, nameY, nameW, nameH);
        DrawRect(nameX, nameY, nameW, nameH, c[0], c[1], c[2], 0.16f);   // a button: it can be changed
        DrawRect(nameX, nameY + nameH - 1.5f, nameW, 1.5f, c[0], c[1], c[2], 0.5f);
        // The pad's picture between the name and the text; a player without one gets no picture.
        const SplitArt::Color color = {c[0], c[1], c[2]};
        const bool drawn = m_padOf[p] >= 0;
        const float icon = drawn ? min(46.0f, h * 0.34f) : 0;
        const float middle = y + h * 0.5f;
        if (drawn) SplitArt::PadIcon(canvas, x + w * 0.5f, middle, icon, m_pads[m_padOf[p]].connected ? color : SplitArt::Color{0.5f, 0.5f, 0.5f}, Dragged(m_padOf[p]) ? 0.25f : 1, m_padOf[p] + 1);
        DrawLabel(x + w * 0.5f, middle - (drawn ? icon * 0.5f + 21 : 22), name.c_str(), SplitArt::Fit(name.c_str(), 20, w - 14, 1), c[0], c[1], c[2], 1, true);
        string input;
        if (m_padOf[p] >= 0) input.Format("PAD %d", m_padOf[p] + 1);
        if (m_keyboardPlayer == p + 1) input += input.empty() ? "KEYBOARD & MOUSE" : " + KB/M";
        if (input.empty()) input = SplitButtons::Hint("PRESS {START} TO JOIN").text;
        const bool missing = m_padOf[p] >= 0 && !m_pads[m_padOf[p]].connected;
        if (missing) input += SplitButtons::Hint(HasInput(p) ? " (PAD NOT CONNECTED)" : " IS OFF: PRESS {START} TO JOIN").text;
        DrawLabel(x + w * 0.5f, drawn ? middle + icon * 0.5f + 5 : middle, input.c_str(), 17, missing ? 1.0f : 0.9f, missing ? 0.4f : 0.9f, missing ? 0.3f : 0.9f, 1, true);
    }

    // Controller tray.
    const float trayX = kMonX + (kMonW - (3 * kChipStep + kChipW)) * 0.5f;
    for (int i = 0; i < MaxPlayers; ++i)
    {
        int player = -1;
        for (int p = 0; p < MaxPlayers; ++p) if (m_padOf[p] == i) player = p;
        const float x = trayX + i * kChipStep;
        const float* c = player >= 0 ? kPlayerColor[player] : nullptr;
        const float dim = m_pads[i].connected ? 1.0f : 0.35f;
        DrawRect(x, kTrayY, kChipW, kChipH, c ? c[0] * 0.3f : 0.12f, c ? c[1] * 0.3f : 0.12f, c ? c[2] * 0.3f : 0.12f, 1);
        DrawRect(x, kTrayY + kChipH - 3, kChipW, 3, c ? c[0] : 0.4f * dim, c ? c[1] : 0.4f * dim, c ? c[2] : 0.4f * dim, 1);
        string chip;
        chip.Format("PAD %d", i + 1);
        DrawLabel(x + kChipW * 0.5f, kTrayY + 1, chip.c_str(), 15, dim, dim, dim, 1, true);
        string state;
        if (!m_pads[i].connected) state = "OFF";
        else if (player >= 0) state.Format("PLAYER %d", player + 1);
        else state = SplitButtons::Hint("PRESS {START}").text;
        DrawLabel(x + kChipW * 0.5f, kTrayY + 15, state.c_str(), 13, dim * 0.8f, dim * 0.8f, dim * 0.8f, 1, true);
    }

    // START / CONTROLS / CANCEL.
    for (int row = Row_Start; row < Row_Count; ++row)
    {
        float x, y, w, h;
        RowRect(row, x, y, w, h);
        const bool selected = row == m_row;
        DrawRect(x, y, w, h, selected ? kAccent[0] * 0.5f : 0.1f, selected ? kAccent[1] * 0.5f : 0.12f, selected ? kAccent[2] * 0.5f : 0.12f, 0.95f);
        DrawRect(x, y + h - 3, w, 3, kAccent[0], kAccent[1], kAccent[2], selected ? 1.0f : 0.4f);
        DrawLabel(x + w * 0.5f, y + 10, row == Row_Controls ? "CONTROLS" : row != Row_Start ? m_online ? "BACK" : "CANCEL" : !m_online ? "START GAME" : m_joinGame ? "NEXT" : "OPEN LOBBY", 18, 1, 1, 1, 1, true);
    }

    if (!m_message.empty() && Now() < m_messageUntil)
        DrawLabel(400, 462, m_message.c_str(), 21, 1, 0.45f, 0.35f, 1, true);
    // What the selected row is about.
    const char* help = "";
    const SplitButtons::Hint later("MORE PLAYERS CAN JOIN LATER: {START} ON A CONTROLLER, WHILE YOU PLAY");
    switch (m_row)
    {
    case Row_Players: help = m_online ? "ON THIS PC. AT MOST 4 OVER ALL PCS" : later.text; break;
    case Row_Layout: help = m_players == 1 ? "ONE PLAYER HAS THE WHOLE SCREEN" : m_layout == 2 ? "VIEWS ON SEVERAL MONITORS" : m_players == 2 ? "CAN ALSO BE CHANGED WHILE YOU PLAY" : "EVERY PLAYER GETS A PART OF THE SCREEN"; break;
    case Row_Keyboard: help = "THIS PLAYER USES KEYBOARD AND MOUSE, AND CAN HAVE A CONTROLLER TOO"; break;
    case Row_Chapter: help = m_online && m_joinGame ? "" : "A CHAPTER STARTS FROM ITS BEGINNING"; break;
    case Row_Difficulty: help = m_online && m_joinGame ? "" : "THE SAME FOR ALL PLAYERS"; break;
    case Row_Subtitles: help = "FOR ALL VIEWS"; break;
    case Row_Sound: help = "WHOSE GAME IS HEARD: ALL VIEWS TOGETHER, OR ONLY PLAYER 1'S"; break;
    case Row_Start: if (Joined() > 0 && Joined() < m_players) help = "STARTS WITH THE PLAYERS WHO JOINED. MORE CAN JOIN WHILE YOU PLAY"; break;
    case Row_Controls: help = "BUTTONS, STICKS AND LAYOUTS, FOR EACH PLAYER. ALSO IN EVERY PLAYER'S PAUSE MENU"; break;
    case Row_Buttons: help = "FOR ALL PLAYERS ON THIS PC. EVERY PLAYER CAN CHANGE THEIR OWN WHILE PLAYING"; break;
    case Row_Tags: help = "NAMES OVER TEAMMATES. EVERY PLAYER CAN CHANGE THIS WHILE PLAYING"; break;
    }
    DrawLabel(400, 420, help, 18, 0.72f, 0.77f, 0.74f, 1, true);
    const SplitButtons::Hint pads("PADS: {START} JOINS   {A} SELECT   {X} LEAVE   {Y} NAME   {B} BACK   RIGHT STICK: POINTER, HOLD {RT} TO DRAG PADS");
    DrawLabel(400, 553, pads, SplitArt::Fit(pads, 15, 780, min(canvas.square, 1.0f)), 0.6f, 0.65f, 0.62f, 1, true);
    DrawLabel(400, 573, "KEYBOARD: ARROWS, ENTER, ESC, N NAME      MOUSE: CLICK, DRAG PADS", 15, 0.6f, 0.65f, 0.62f, 1, true);

    if (m_name.on)
    {
        DrawRect(0, 0, 800, 600, 0, 0, 0, 0.6f);
        DrawName();
    }

    // On top of everything: what is carried, and the pads' pointers.
    float dragX = 0, dragY = 0;
    if (DraggedPad(dragX, dragY)) SplitArt::PadIcon(canvas, dragX, dragY, 50, {0.85f, 0.90f, 0.87f}, 1, m_dragPad + 1);
    for (int i = 0; i < MaxPlayers; ++i)
    {
        const SPointer& pointer = m_pointers[i];
        if (!pointer.shown) continue;
        SplitArt::Color color = {0.85f, 0.90f, 0.87f};
        for (int p = 0; p < MaxPlayers; ++p) if (m_padOf[p] == i) color = SplitArt::kPlayers[p];
        if (pointer.drag >= 0) SplitArt::PadIcon(canvas, pointer.x, pointer.y, 50, {0.85f, 0.90f, 0.87f}, 1, pointer.drag + 1);
        SplitArt::Pointer(canvas, pointer.x, pointer.y, color, 1);
    }
}
