#include "StdAfx.h"
#include "SplitChatGame.h"
#include "CoopRules.h"
#include "CoopGame.h"
#include "SplitControls.h"
#include "SplitMenu.h"
#include "SplitPlayers.h"
#include "SplitScreen.h"
#include "SplitTest.h"
#include "Actor.h"
#include "Game.h"
#include "Menus/FlashMenuObject.h"

#include <IInput.h>
#include <IVehicleSystem.h>
#include <windows.h>
#include <shlobj.h>
#include <cstdio>
#include <vector>

// See SplitChatGame.h. While a line is typed this listener is the only one that hears the keyboard and mouse, as the
// co-op menu's while it is open. Every way out goes through GiveBack: the keys must never stay blocked.
namespace
{
using namespace SplitChat;

float Now() { return SplitScreen::Seconds(); }

HKL g_testLayout = nullptr;                        // -split_test: another keyboard layout for this window
HKL Layout() { return g_testLayout ? g_testLayout : GetKeyboardLayout(0); }

// The place of a key on the keyboard, as Windows numbers it. The engine has them in the same order up to F10.
unsigned PlaceOf(int key)
{
    if (key >= eKI_Escape && key <= eKI_F10) return unsigned(key - eKI_Escape + 1);
    return key == eKI_OEM_102 ? 0x56u : 0;
}
// A letter the game's font has: accents it does not have are left out.
unsigned Plain(wchar_t letter)
{
    if (Letter(letter)) return letter;
    static const struct { wchar_t from; char to; } others[] =
    {
        {0x0142, 'l'}, {0x0141, 'L'}, {0x0111, 'd'}, {0x0110, 'D'}, {0x0131, 'i'}, {0x0153, 'o'}, {0x0152, 'O'},
        {0x2018, '\''}, {0x2019, '\''}, {0x201C, '"'}, {0x201D, '"'}, {0x201E, '"'}, {0x2013, '-'}, {0x2014, '-'},
    };
    for (const auto& other : others) if (other.from == letter) return unsigned(other.to);
    wchar_t apart[8] = {};
    if (letter > 255 && FoldStringW(MAP_COMPOSITE, &letter, 1, apart, 8) > 1 && Letter(apart[0])) return apart[0];
    return 0;
}
// A dead key's accent over the next letter, or 0.
unsigned Accented(unsigned accent, unsigned letter)
{
    static const struct { unsigned accent; wchar_t over; } accents[] =
        { {0xB4, 0x301}, {'\'', 0x301}, {'`', 0x300}, {'^', 0x302}, {0x2C6, 0x302}, {0xA8, 0x308}, {'"', 0x308}, {'~', 0x303}, {0x2DC, 0x303}, {0xB0, 0x30A}, {0x2DA, 0x30A}, {0xB8, 0x327} };
    for (const auto& a : accents)
    {
        if (a.accent != accent) continue;
        const wchar_t apart[2] = {wchar_t(letter), a.over};
        wchar_t whole[4] = {};
        if (FoldStringW(MAP_PRECOMPOSED, apart, 2, whole, 4) == 1) return Plain(whole[0]);
    }
    return 0;
}
}

// ---- Typing

void SplitChat::Typist::Begin()
{
    line = Line();
    Modifiers();
}
void SplitChat::Typist::Modifiers()
{
    m_dead = 0;
    m_held = -1;
    const int keys[] = {VK_LSHIFT, VK_RSHIFT, VK_LCONTROL, VK_RCONTROL, VK_LMENU, VK_RMENU};
    bool* const states[] = {&m_shift[0], &m_shift[1], &m_control[0], &m_control[1], &m_alt[0], &m_alt[1]};
    for (int i = 0; i < 6; ++i) *states[i] = (GetAsyncKeyState(keys[i]) & 0x8000) != 0;
}

void SplitChat::Typist::Put(unsigned letter)
{
    if (m_dead)
    {
        const unsigned accent = m_dead, both = Accented(accent, letter);
        m_dead = 0;
        if (both) { line.Add(both); return; }
        const unsigned alone = Plain(wchar_t(accent));
        if (alone) line.Add(alone);
        if (letter == ' ' && alone) return;        // accent and space = the accent itself
    }
    line.Add(letter);
}

// True: a key that types or moves, so it repeats while it is down.
bool SplitChat::Typist::Press(int key)
{
    switch (key)
    {
    case eKI_Backspace: if (m_dead) m_dead = 0; else line.Backspace(); return true;
    case eKI_Delete: line.Delete(); return true;
    case eKI_Left: line.Move(-1); return true;
    case eKI_Right: line.Move(1); return true;
    case eKI_Home: case eKI_Up: line.Move(-kLength); return false;
    case eKI_End: case eKI_Down: line.Move(kLength); return false;
    case eKI_NP_Divide: Put('/'); return true;
    case eKI_NP_Multiply: Put('*'); return true;
    case eKI_NP_Substract: Put('-'); return true;
    case eKI_NP_Add: Put('+'); return true;
    default: break;
    }
    static const struct { int key; char digit; } digits[] = { {eKI_NP_0, '0'}, {eKI_NP_1, '1'}, {eKI_NP_2, '2'}, {eKI_NP_3, '3'}, {eKI_NP_4, '4'},
        {eKI_NP_5, '5'}, {eKI_NP_6, '6'}, {eKI_NP_7, '7'}, {eKI_NP_8, '8'}, {eKI_NP_9, '9'} };
    for (const auto& digit : digits) if (digit.key == key) { Put(unsigned(digit.digit)); return true; }
    unsigned code = 0, place = PlaceOf(key);
    if (key == eKI_NP_Period) code = VK_DECIMAL;
    else if (place && place != 1 && place != 0x0F && place != 0x1C && !(place >= 0x3B && place <= 0x44)) code = MapVirtualKeyExA(place, 1 /* place to key */, Layout());
    if (!code) return false;
    const bool altGr = m_alt[1] || ((m_control[0] || m_control[1]) && m_alt[0]);
    if (!altGr && (m_control[0] || m_control[1] || m_alt[0])) return false;
    const bool shift = m_shift[0] || m_shift[1], caps = (GetKeyState(VK_CAPITAL) & 1) != 0;
    BYTE state[256] = {};
    if (shift) state[VK_SHIFT] = state[VK_LSHIFT] = 0x80;
    if (altGr) state[VK_CONTROL] = state[VK_MENU] = state[VK_LCONTROL] = state[VK_RMENU] = 0x80;
    if (caps) state[VK_CAPITAL] = 1;
    wchar_t letters[8] = {};
    const int count = ToUnicodeEx(code, place, state, letters, 8, 4 /* leaves Windows' own memory of accents alone */, Layout());
    if (count < 0)
    {
        // Before Windows 10 1607 it remembers the accent all the same: taken out again with a space.
        wchar_t none[8] = {};
        ToUnicodeEx(VK_SPACE, 0x39, state, none, 8, 4, Layout());
        if (m_dead) { const unsigned before = Plain(wchar_t(m_dead)); m_dead = 0; if (before) line.Add(before); }
        m_dead = letters[0];
        return false;
    }
    bool typed = false;
    for (int i = 0; i < count; ++i)
        if (const unsigned letter = Plain(letters[i])) { Put(letter); typed = true; }
    // A keyboard with other letters, such as Cyrillic ones: the Latin letter that is on the same key.
    if (!typed && count > 0 && letters[0] > 255 && code >= 'A' && code <= 'Z') { Put(shift != caps ? code : code + 32); typed = true; }
    return typed;
}

SplitChat::Typist::Result SplitChat::Typist::OnKey(const SInputEvent& event)
{
    if (event.deviceId != eDI_Keyboard || (event.state != eIS_Pressed && event.state != eIS_Released)) return Nothing;
    const bool down = event.state == eIS_Pressed;
    switch (event.keyId)
    {
    case eKI_LShift: m_shift[0] = down; return Nothing;
    case eKI_RShift: m_shift[1] = down; return Nothing;
    case eKI_LCtrl: m_control[0] = down; return Nothing;
    case eKI_RCtrl: m_control[1] = down; return Nothing;
    case eKI_LAlt: m_alt[0] = down; return Nothing;
    case eKI_RAlt: m_alt[1] = down; return Nothing;
    case eKI_Enter: case eKI_NP_Enter: return down ? Send : Nothing;
    case eKI_Escape: return down ? Cancel : Nothing;
    default: break;
    }
    if (!down) { if (m_held == event.keyId) m_held = -1; return Nothing; }
    m_held = Press(event.keyId) ? int(event.keyId) : -1;
    m_repeatAt = Now() + 0.45f;
    return Nothing;
}

void SplitChat::Typist::Repeat()
{
    const float now = Now();
    if (m_held < 0 || now < m_repeatAt) return;
    m_repeatAt = now + 0.035f;
    Press(m_held);
}

// ---- Settings

namespace
{
string SettingsFile(int profile)
{
    const string folder = SplitScreen::DataFolder();
    string path;
    if (!folder.empty() && profile >= 1) path.Format("%s\\Player%d\\chat.cfg", folder.c_str(), profile);
    return path;
}
void Keep(const Settings& settings, int profile)
{
    const string path = SettingsFile(profile);
    if (path.empty()) return;
    SHCreateDirectoryExA(nullptr, path.substr(0, path.rfind('\\')).c_str(), nullptr);
    char text[128];
    Write(settings, text);
    SplitScreen::SaveText(path, text);
}
// The engine's number of a key by its name, or -1.
int KeyNamed(const char* name)
{
    for (int id = eKI_Escape; id <= eKI_OEM_102; ++id)
        if (const SInputSymbol* symbol = gEnv->pInput->LookupSymbol(eDI_Keyboard, EKeyId(id)))
            if (!stricmp(symbol->name.c_str(), name)) return id;
    return -1;
}
// The key of these settings by the game's name: theirs, or the one of the game's own chat.
string KeyName(const Settings& settings)
{
    if (settings.key[0]) return settings.key;
    char key[32] = "";
    SplitControls::ActionKey("default", "hud_openchat", key, sizeof(key));
    return key[0] ? key : "y";
}

struct GameHost : SplitChat::Host
{
    bool Keyboard() override { return SplitScreen::KeyboardPlayer(); }
    const char* KeyText() override { return SplitChat::KeyText(Own()); }
    bool SetKey(const char* key, char* text, size_t size) override
    {
        // Typing needs these, or they have their own work here (co-op menu, skip vote, console, pictures).
        static const int own[] = {eKI_Escape, eKI_Enter, eKI_NP_Enter, eKI_Backspace, eKI_F2, eKI_F5, eKI_Tilde, eKI_Print, eKI_LShift, eKI_RShift, eKI_LCtrl, eKI_RCtrl, eKI_LAlt, eKI_RAlt,
            eKI_LWin, eKI_RWin, eKI_CapsLock, eKI_NumLock, eKI_ScrollLock, eKI_Apps};
        const int id = KeyNamed(key);
        bool taken = id < 0;                       // the mouse
        for (int other : own) taken = taken || other == id;
        Settings tried = Own();
        _snprintf_s(tried.key, sizeof(tried.key), _TRUNCATE, "%s", key);
        const string shown = SplitChat::KeyText(tried);
        const char* user = taken ? "" : SplitControls::KeyUser(key);
        if (taken || user)
        {
            if (taken || !*user) _snprintf_s(text, size, _TRUNCATE, "%s CANNOT BE THE CHAT KEY.  PRESS ANOTHER ONE, OR ESC", shown.c_str());
            else _snprintf_s(text, size, _TRUNCATE, "%s IS ALREADY  %s.  PRESS ANOTHER ONE, OR ESC", shown.c_str(), user);
            return false;
        }
        GiveKey(key);
        _snprintf_s(text, size, _TRUNCATE, "%s OPENS THE CHAT NOW", shown.c_str());
        return true;
    }
    void Changed() override { Keep(Own(), SplitScreen::Profile()); }
} g_host;
}

void SplitChat::LoadSettings(Settings& settings, int profile)
{
    settings = Settings();
    const string path = SettingsFile(profile);
    FILE* file = path.empty() ? nullptr : fopen(path.c_str(), "r");
    if (!file) return;
    char text[256] = {};
    text[fread(text, 1, sizeof(text) - 1, file)] = 0;
    fclose(file);
    settings = Read(text);
}
SplitChat::Settings& SplitChat::Own()
{
    static Settings s_own;
    static bool s_read = false;
    if (!s_read) { s_read = true; LoadSettings(s_own, SplitScreen::Profile()); }
    return s_own;
}
SplitChat::Host& SplitChat::PageHost() { return g_host; }
const char* SplitChat::Key() { static string s_key; s_key = KeyName(Own()); return s_key.c_str(); }
void SplitChat::GiveKey(const char* key)
{
    Settings& own = Own();
    _snprintf_s(own.key, sizeof(own.key), _TRUNCATE, "%s", key);
    Keep(own, SplitScreen::Profile());
    CryLogAlways("[SplitScreen] Chat key: %s", Key());
}
bool SplitChat::IsKey(const Settings& settings, const char* key) { return !stricmp(KeyName(settings).c_str(), key); }
const char* SplitChat::KeyText(const Settings& settings)
{
    static char s_text[32];
    const string key = KeyName(settings);
    // The letter that is printed on that key here: on a German keyboard the key Y of the game is the one with Z.
    if (strncmp(key.c_str(), "np_", 3))
        for (int id = eKI_Escape; id <= eKI_OEM_102 && gEnv->pInput; ++id)
        {
            const SInputSymbol* symbol = PlaceOf(id) ? gEnv->pInput->LookupSymbol(eDI_Keyboard, EKeyId(id)) : nullptr;
            if (!symbol || stricmp(symbol->name.c_str(), key.c_str())) continue;
            const unsigned code = MapVirtualKeyExA(PlaceOf(id), 1, Layout());
            const wchar_t letter = wchar_t((code ? MapVirtualKeyExW(code, 2 /* key to letter */, Layout()) : 0) & 0xFFFF);
            // The labels are ASCII; anything else keeps the game's name for the key.
            if (letter <= 32 || letter > 126) break;
            s_text[0] = char(toupper(int(letter)));
            s_text[1] = 0;
            return s_text;
        }
    size_t i = 0;
    for (; i < key.length() && i < sizeof(s_text) - 1; ++i) s_text[i] = key[i] == '_' ? ' ' : char(toupper(static_cast<unsigned char>(key[i])));
    s_text[i] = 0;
    return s_text;
}

// ---- In the game

namespace
{
enum State { Closed, Asked, Open, Closing };       // Asked: from the next frame on; Closing: the last key is still down
struct Listener : IInputEventListener { bool OnInputEvent(const SInputEvent& event) override; } g_listener;
State g_state = Closed;
Typist g_typist;
Log g_log;
SplitChat::Limit g_limit;
IInputEventListener* g_before = nullptr;
bool g_exclusive = false, g_passing = false;       // the keyboard is ours; ClearKeyState tells the game about its keys
int g_ownKey = -1;                                 // the key that opened it, until it was let go
int g_endKey = -1;                                 // the key that closed it
float g_endAt = 0, g_noteUntil = 0;
bool g_wasFront = false;
float g_awayAt = -1;                               // since when another window of this game is in front
SplitChat::Line g_kept;                                  // what was typed when something closed the line
float g_keptAt = -1000;
EntityId g_actor = 0;

bool Front() { return gEnv->pRenderer && GetForegroundWindow() == static_cast<HWND>(gEnv->pRenderer->GetHWND()); }
IGameFramework* Framework() { return g_pGame ? g_pGame->GetIGameFramework() : nullptr; }

// Why no line can be typed now, or nullptr.
const char* Hindered()
{
    IGameFramework* framework = Framework();
    if (!framework || !g_pGame->GetGameRules()) return "no game";
    const int online = SplitScreen::CurrentTeam().online;
    if (!online) return "not online";
    if (!framework->GetClientChannel()) return "no connection";
    if (framework->IsInLevelLoad()) return "level change";
    if (!framework->GetClientActor() && !SplitScreen::LobbyWaiting()) return "no player";
    if (online == 2 && SplitScreen::PlayersAge() > 4) return "no answer from the host";
    if (static_cast<CCoopGame*>(g_pGame)->SplitMenu().IsPaused()) return "pause menu";
    CFlashMenuObject* menu = g_pGame->GetMenu();
    if (menu && menu->IsActive()) return "the game's menu";
    if (gEnv->pConsole->GetStatus()) return "console";
    if (SplitScreen::Behind()) return "behind a scene";
    return nullptr;
}

// Everything that is down is let go for the game. Our own listener lets those events pass.
void LetGo()
{
    g_passing = true;
    gEnv->pInput->ClearKeyState();
    g_passing = false;
}
// A vehicle keeps the last throttle and steering it was given; it rolls on, nothing brakes it. Somebody who also has a
// pad in their hands goes on driving with that.
void ReleaseVehicle()
{
    auto* local = static_cast<CActor*>(Framework()->GetClientActor());
    IVehicle* vehicle = local ? local->GetLinkedVehicle() : nullptr;
    IVehicleSeat* seat = vehicle ? vehicle->GetSeatForPassenger(local->GetEntityId()) : nullptr;
    if (!seat || SplitScreen::Pad() >= 0) return;
    const EntityId id = local->GetEntityId();
    if (IVehicleClient* client = Framework()->GetIVehicleSystem()->GetVehicleClient())
        for (const char* name : {"v_moveforward", "v_moveback", "v_turnleft", "v_turnright"}) client->OnAction(vehicle, id, ActionId(name), eAAM_OnRelease, 0);
    for (EVehicleActionIds action : {eVAI_MoveForward, eVAI_MoveBack, eVAI_TurnLeft, eVAI_TurnRight, eVAI_StrafeLeft, eVAI_StrafeRight, eVAI_Boost})
        vehicle->OnAction(action, eAAM_OnRelease, 0, id);
}

// The one way back. Safe to call at any time.
void GiveBack()
{
    g_state = Closed;
    g_ownKey = g_endKey = -1;
    if (!g_exclusive) return;
    g_exclusive = false;
    SplitChat::KeepConsoleShut(false);
    if (!gEnv->pInput) return;
    if (gEnv->pInput->GetExclusiveListener() == &g_listener) gEnv->pInput->SetExclusiveListener(g_before);
    g_before = nullptr;
    LetGo();
}

void Take()
{
    g_state = Open;
    LetGo();
    ReleaseVehicle();
    g_before = gEnv->pInput->GetExclusiveListener();
    gEnv->pInput->SetExclusiveListener(&g_listener);
    SplitChat::KeepConsoleShut(true);
    g_exclusive = true;
    g_awayAt = -1;
    g_wasFront = Front();
    g_actor = Framework()->GetClientActorId();
}

void Finish(int key)
{
    g_state = Closing;
    g_endKey = key;
    g_endAt = Now();
}

void OnTyped(const SInputEvent& event)
{
    if (g_state == Closing)
    {
        // The key that closed it must be up before the game hears the keyboard again: ESC would open its menu.
        if (event.state == eIS_Released && event.keyId == g_endKey) g_endKey = -1;
        return;
    }
    if (event.keyId == g_ownKey && event.deviceId == eDI_Keyboard)
    {
        // Still the press that opened the line: not a letter in it, whatever the engine makes of it.
        if (event.state == eIS_Released) { g_ownKey = -1; return; }
        const unsigned code = MapVirtualKeyA(PlaceOf(g_ownKey), 1);
        if (!code || (GetAsyncKeyState(int(code)) & 0x8000) || g_state == Asked) return;
        g_ownKey = -1;
    }
    const Typist::Result result = g_typist.OnKey(event);
    if (result == Typist::Nothing) return;
    if (result == Typist::Cancel) { Finish(event.keyId); return; }
    const Text text = Clean(g_typist.line.text.text);
    if (!text.text[0]) { Finish(event.keyId); return; }
    if (!g_limit.Free(Now())) { g_noteUntil = Now() + 2; return; }
    auto* rules = static_cast<CCoopRules*>(g_pGame->GetGameRules());
    if (!rules || Hindered()) return;              // the next frame closes the line
    g_limit.Take(Now());
    char coded[kCoded];
    Encode(text, coded);
    rules->SendChat(coded);
    Finish(event.keyId);
}

bool Listener::OnInputEvent(const SInputEvent& event)
{
    if (g_passing) return false;
    if (event.deviceId != eDI_Keyboard && event.deviceId != eDI_Mouse) return false;   // pads play on
    OnTyped(event);
    return true;
}

// ---- -split_test: what a keyboard does, and what another PC could send. PlayerN/chat.txt (main menu: chat.txt), one command a line.
std::vector<string> g_testLines;
float g_testNext = 0;

void Feed(int key, bool down)
{
    SInputSymbol* symbol = gEnv->pInput->LookupSymbol(eDI_Keyboard, EKeyId(key));
    if (!symbol) return;
    SInputEvent event;
    symbol->PressEvent(down);
    symbol->AssignTo(event);
    gEnv->pInput->EnableEventPosting(true);        // off in a window that is not in front
    gEnv->pInput->PostInputEvent(event);
}
void FeedText(const char* text)
{
    for (; *text; ++text)
    {
        const short way = VkKeyScanExW(wchar_t(static_cast<unsigned char>(*text)), Layout());
        const unsigned place = way == -1 ? 0 : MapVirtualKeyExA(unsigned(way) & 0xFF, 0 /* key to place */, Layout());
        if (!place || place > 0x56) { CryLogAlways("[SplitTest] CHAT no key for letter %d", int(static_cast<unsigned char>(*text))); continue; }
        const int key = place == 0x56 ? int(eKI_OEM_102) : int(eKI_Escape + place - 1);
        const bool shift = (way >> 8 & 1) != 0, altGr = (way >> 8 & 6) == 6;
        if (shift) Feed(eKI_LShift, true);
        if (altGr) Feed(eKI_RAlt, true);
        Feed(key, true);
        Feed(key, false);
        if (altGr) Feed(eKI_RAlt, false);
        if (shift) Feed(eKI_LShift, false);
    }
}
void TestLine(const string& line)
{
    char verb[16] = "", first[32] = "";
    int rest = 0;
    if (sscanf(line.c_str(), "%15s %n", verb, &rest) < 1) return;
    const char* more = rest ? line.c_str() + rest : "";
    sscanf(more, "%31s", first);
    auto* rules = SplitScreen::Enabled() ? static_cast<CCoopRules*>(g_pGame->GetGameRules()) : nullptr;
    bool known = true;
    if (!stricmp(verb, "wait")) g_testNext = Now() + atoi(more) / 1000.0f;
    else if (!stricmp(verb, "key") || !stricmp(verb, "down") || !stricmp(verb, "up"))
    {
        const int key = KeyNamed(first);
        known = key >= 0;
        if (known && stricmp(verb, "up")) Feed(key, true);
        if (known && stricmp(verb, "down")) Feed(key, false);
    }
    else if (!stricmp(verb, "scan"))
    {
        // A key by its place, whatever the engine calls it: "scan 1a", "scan 2a+08" with SHIFT held.
        unsigned with = 0, place = 0;
        if (sscanf(more, "%x+%x", &with, &place) < 2) { place = with; with = 0; }
        known = place >= 1 && place <= 0x44 && with <= 0x44;
        if (known && with) Feed(eKI_Escape + int(with) - 1, true);
        if (known) { Feed(eKI_Escape + int(place) - 1, true); Feed(eKI_Escape + int(place) - 1, false); }
        if (known && with) Feed(eKI_Escape + int(with) - 1, false);
    }
    else if (!stricmp(verb, "type")) FeedText(more);
    else if (!stricmp(verb, "layout")) { g_testLayout = strcmp(first, "0") ? LoadKeyboardLayoutA(first, 0x80 /* this window only */) : nullptr; known = g_testLayout || !strcmp(first, "0"); }
    else if (!stricmp(verb, "text")) { if (rules) rules->SendChat(more); }                 // past our own limits and cleaning, as another PC could
    else if (!stricmp(verb, "burst")) { for (int i = 1; rules && i <= atoi(more); ++i) { char text[16]; sprintf_s(text, "burst %d", i); rules->SendChat(text); } }
    else if (!stricmp(verb, "forge"))
    {
        // In somebody else's name, by the game's own chat.
        IEntity* other = gEnv->pEntitySystem->FindEntityByName(first);
        if (rules && other) rules->TestForgeChat(other->GetId());
        known = other != nullptr;
    }
    else known = false;
    CryLogAlways("[SplitTest] CHAT DID %s%s", line.c_str(), known ? "" : ": NOT UNDERSTOOD");
}
void RunTest(const string& path);
void UpdateTest()
{
    const float now = Now();
    static float s_state = 0;
    if (now >= s_state)
    {
        // Four times a second, only what changes: the line, and whether the game moves this player.
        s_state = now + 0.25f;
        static string s_said;
        static Vec3 s_place(ZERO);
        IActor* local = Framework() ? Framework()->GetClientActor() : nullptr;
        const Vec3 place = local ? local->GetEntity()->GetWorldPos() : Vec3(ZERO);
        char coded[kCoded];
        Encode(g_typist.line.text, coded);
        string state;
        state.Format("state=%d exclusive=%d moves=%d health=%d menu=%d seen=%d line=%s", int(g_state), gEnv->pInput->GetExclusiveListener() == &g_listener ? 1 : 0, (place - s_place).GetLengthSquared() > 0.01f ? 1 : 0,
            local ? local->GetHealth() : 0, g_pGame->GetMenu() && g_pGame->GetMenu()->IsActive() ? 1 : 0, Visible(g_log, Own(), false, now) > 0 ? 1 : 0, g_state == Closed ? "" : coded);
        s_place = place;
        if (state != s_said) CryLogAlways("[SplitTest] CHAT %s", state.c_str());
        s_said = state;
    }
    string path = SettingsFile(SplitScreen::Profile());
    path.replace("chat.cfg", "chat.txt");
    RunTest(path);
}
void RunTest(const string& path)
{
    const float now = Now();
    if (now < g_testNext) return;
    if (!g_testLines.empty())
    {
        const string line = g_testLines.front();
        g_testLines.erase(g_testLines.begin());
        g_testNext = now + 0.05f;
        TestLine(line);
        return;
    }
    g_testNext = now + 0.3f;
    if (path.empty()) return;
    FILE* file = fopen(path.c_str(), "r");
    if (!file) return;
    char line[512];
    while (fgets(line, sizeof(line), file)) { line[strcspn(line, "\r\n")] = 0; if (line[0]) g_testLines.push_back(line); }
    fclose(file);
    DeleteFileA(path.c_str());
}
}

bool SplitChat::Typing() { return g_state != Closed; }

bool SplitChat::OnKey(const SInputEvent& event)
{
    if (g_passing) return false;
    if (g_state != Closed)
    {
        if (event.deviceId != eDI_Keyboard && event.deviceId != eDI_Mouse) return false;
        OnTyped(event);
        return true;
    }
    if (event.deviceId != eDI_Keyboard || event.state != eIS_Pressed || !gEnv->pInput || !SplitScreen::CurrentTeam().online) return false;
    if (!IsKey(Own(), event.keyName.c_str())) return false;
    if (const char* why = Hindered()) { CryLogAlways("[SplitScreen] Chat not opened: %s", why); return false; }
    g_state = Asked;
    g_ownKey = event.keyId;
    g_noteUntil = 0;
    g_typist.Begin();
    if (Now() - g_keptAt < 60) g_typist.line = g_kept;
    g_keptAt = -1000;
    return true;
}

void SplitChat::Close(const char* why)
{
    if (g_state == Closed) return;
    CryLogAlways("[SplitScreen] Chat closed: %s", why);
    if (g_state == Open && g_typist.line.text.Length()) { g_kept = g_typist.line; g_keptAt = Now(); }
    GiveBack();
}

// The console hears every key, whoever has the keyboard: test175 opened it with the ~ of a message.
void SplitChat::KeepConsoleShut(bool on)
{
    static bool s_on = false;
    if (on == s_on || !gEnv->pConsole) return;
    s_on = on;
    gEnv->pConsole->EnableActivationKey(!on);
}

void SplitChat::TestMenu()
{
    const string folder = SplitScreen::DataFolder();
    if (!folder.empty() && gEnv->pInput) RunTest(folder + "\\chat.txt");
}

void SplitChat::Update()
{
    if (!gEnv->pInput) return;
    if (SplitTest::Enabled() && g_pGame) UpdateTest();
    if (g_state == Closed) return;
    if (g_exclusive && gEnv->pConsole->GetStatus())
    {
        CryLogAlways("[SplitScreen] The console opened while somebody typed: shut again");
        gEnv->pConsole->ShowConsole(false);
    }
    const char* why = Hindered();
    if (!why && g_exclusive && gEnv->pInput->GetExclusiveListener() != &g_listener) why = "something else took the keyboard";
    if (!why && g_state == Open)
    {
        // Another window in front (ALT+TAB). A test's window may never have been there.
        const bool front = Front();
        // A window of this very game that came to the front (somebody drops in) loses the keyboard again in a moment:
        // the line waits for that.
        if (g_wasFront && !front)
        {
            if (!SplitScreen::OwnGameInFront()) why = "the window is not in front any more";
            else if (g_awayAt < 0) g_awayAt = Now();
            else if (Now() - g_awayAt > 3) why = "another player's window is in front";
        }
        else if (g_awayAt >= 0) { g_awayAt = -1; g_typist.Modifiers(); }
        g_wasFront = g_wasFront || front;
        const EntityId actor = Framework()->GetClientActorId();
        if (!g_actor) g_actor = actor; else if (actor != g_actor) why = "another player entity";
    }
    if (why) { Close(why); return; }
    if (g_state == Asked) { Take(); return; }
    if (g_state == Closing) { if (g_endKey < 0 || Now() - g_endAt > 0.4f) GiveBack(); return; }
    g_typist.Repeat();
}

void SplitChat::Receive(const char* number, const char* coded)
{
    const int who = atoi(number);
    if (!who) { Close("checkpoint"); return; }
    if (who < 1 || who > 4 || !SplitScreen::CurrentTeam().online) return;
    const Text text = Decode(coded);
    g_log.Add(who, SplitScreen::PlayerName(who), text, Now());
    if (!SplitTest::Enabled()) return;
    // The pictures of the test, without the engine's numbers over them.
    if (ICVar* numbers = gEnv->pConsole->GetCVar("r_DisplayInfo")) if (numbers->GetIVal()) numbers->Set(0);
    char again[kCoded];
    Encode(text, again);
    CryLogAlways("[SplitTest] CHAT GOT number=%d name=%s length=%d text=%s", who, SplitScreen::PlayerName(who), text.Length(), again);
}

namespace
{
SplitChat::View Show(bool typing)
{
    SplitChat::View view;
    view.log = &g_log;
    view.time = Now();
    view.number = SplitScreen::Player();
    view.visible = Visible(g_log, Own(), typing, view.time);
    if (!typing) return view;
    view.line = &g_typist.line;
    if (view.time < g_noteUntil) view.note = "WAIT A MOMENT, THEN PRESS ENTER AGAIN";
    return view;
}
}

void SplitChat::DrawInGame(Canvas& canvas)
{
    if (!SplitScreen::CurrentTeam().online) return;
    SplitChat::View view = Show(g_state == Asked || g_state == Open);
    auto* local = Framework() ? static_cast<CActor*>(Framework()->GetClientActor()) : nullptr;
    view.frame.raised = SplitScreen::Downed().shown || (local && local->GetHealth() <= 0);
    view.frame.vote = SplitScreen::InSkipScene();
    Draw(canvas, view, Own());
}

void SplitChat::DrawWaiting(Canvas& canvas)
{
    const SplitChat::View view = Show(g_state == Asked || g_state == Open);
    const float w = SplitArt::Lesser(640 * canvas.square, 760);
    const Area area = {400 - w * 0.5f, 504, w, 92};
    Settings settings = Own();
    settings.opacity = 100;
    const Area drawn = Draw(canvas, view, settings, &area);
    if (drawn.h > 0 || !SplitScreen::KeyboardPlayer()) return;
    char hint[64];
    _snprintf_s(hint, sizeof(hint), _TRUNCATE, "%s   CHAT", KeyText(Own()));
    canvas.Label(400, 574, hint, 15, {0.6f, 0.65f, 0.62f}, 1, true);
}
