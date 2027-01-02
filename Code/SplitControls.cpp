#include "StdAfx.h"
#include "SplitControls.h"
#include "SplitChatGame.h"
#include "SplitScreen.h"
#include "SplitTest.h"
#include "Game.h"
#include "GameActions.h"
#include "GameCVars.h"
#include "Player.h"
#include "Weapon.h"
#include "HUD/HUD.h"
#include "IPlayerInput.h"

#include <IActionMapManager.h>
#include <IGameFramework.h>
#include <IPlayerProfiles.h>
#include <windows.h>
#include <shlobj.h>
#include <cstdio>
#include <cstring>

// See SplitControls.h.
using namespace SplitPads;

namespace
{
Controls g_own;
Mapper g_mapper;
Raw g_player, g_game;                    // the pad as the player holds it, and as the game sees it
int g_context = Foot;
bool g_menu = false;                     // a menu of the game is open
unsigned long long g_down = 0;           // functions that are active now
unsigned long long g_fresh = 0;          // began since the last frame
unsigned long long g_raised = 0;         // raised as actions, not let go yet
bool g_raising = false;
int g_gameAimHold = -1;                  // hud_ctrlZoomMode as the game had it
DWORD g_rumbleUntil = 0;
int g_rumblePad = -1;

string PlayerFolder(int profile)
{
    string path;
    const string data = SplitScreen::DataFolder();
    if (!data.empty() && profile > 0) path.Format("%s\\Player%d", data.c_str(), profile);
    return path;
}

CPlayer* LocalPlayer()
{
    IActor* actor = g_pGame ? g_pGame->GetIGameFramework()->GetClientActor() : nullptr;
    return actor && actor->IsPlayer() ? static_cast<CPlayer*>(actor) : nullptr;
}

// Actions that end when the button is let go; the others happen once.
bool Ends(int function) { return Of(function).kind == Kind_Repeat || function == F_Drop; }

void Raise(CPlayer& player, int function, int mode)
{
    const ActionId action(Of(function).action);
    const float value = mode == eAAM_OnRelease ? 0.0f : 1.0f;
    if ((function == F_NightVision || function == F_VNightVision) && g_pGame->GetHUD())
    {
        g_pGame->GetHUD()->OnAction(action, mode, value);
        return;
    }
    if (!player.GetPlayerInput()) return;
    g_raising = true;
    player.GetPlayerInput()->OnAction(action, mode, value);
    g_raising = false;
}

// What the game's own action maps would hold back now.
bool Held(int function)
{
    if (SplitScreen::PadPaused() || SplitScreen::LobbyWaiting() || SplitScreen::CinemaOn()) return true;
    if (gEnv->pConsole->GetStatus() || !g_pGameActions) return true;
    const IActionFilter* const filters[] = {g_pGameActions->FilterFreezeTime(), g_pGameActions->FilterCutscene(), g_pGameActions->FilterCutsceneNoPlayer(), g_pGameActions->FilterNoMove()};
    for (const IActionFilter* filter : filters) if (filter && const_cast<IActionFilter*>(filter)->Enabled()) return true;
    return function == F_VSeat1 && g_pGameActions->FilterVehicleNoSeatChangeAndExit() && g_pGameActions->FilterVehicleNoSeatChangeAndExit()->Enabled();
}

void UpdateActions()
{
    CPlayer* player = LocalPlayer();
    const bool alive = player && player->GetHealth() > 0 && !player->GetSpectatorMode();
    for (int f = 0; f < F_Count; ++f)
    {
        const Info& info = Of(f);
        if (info.kind != Kind_Action && info.kind != Kind_Repeat) continue;
        const unsigned long long bit = 1ull << f;
        const bool down = (g_down & bit) != 0, began = (g_fresh & bit) != 0;
        const bool may = alive && info.context == g_context && !Held(f);
        if (began && may)
        {
            Raise(*player, f, eAAM_OnPress);
            if (Ends(f)) g_raised |= bit;
            if (SplitTest::Enabled()) CryLogAlways("[SplitTest] CONTROLS action %s", info.action);
        }
        else if ((g_raised & bit) && down && may && info.kind == Kind_Repeat) Raise(*player, f, eAAM_OnHold);
        if ((g_raised & bit) && (!down || !may))
        {
            g_raised &= ~bit;
            if (player) Raise(*player, f, eAAM_OnRelease);
        }
    }
    g_fresh = 0;
}

// -split_test: what the buttons brought about, for the driver's group "controls".
void LogState(CPlayer* player)
{
    if (!player) return;
    CItem* item = static_cast<CItem*>(player->GetCurrentItem());
    IWeapon* weapon = item ? item->GetIWeapon() : nullptr;
    const uint32 actions = player->GetPlayerInput() ? player->GetPlayerInput()->GetActions() : 0;
    const CWeapon* gun = weapon ? static_cast<CWeapon*>(item) : nullptr;   // raised, firing, busy: then the game refuses to aim
    string state;
    state.Format("lying=%d crouched=%d sprint=%d zoom=%d vehicle=%d menu=%d raised=%d firing=%d busy=%d", (actions & ACTION_PRONE) ? 1 : 0, (actions & ACTION_CROUCH) ? 1 : 0, (actions & ACTION_SPRINT) ? 1 : 0,
        weapon && weapon->IsZoomed() ? 1 : 0, g_context == Vehicle ? 1 : 0, g_menu ? 1 : 0,
        gun && gun->IsWeaponRaised() ? 1 : 0, weapon && const_cast<CWeapon*>(gun)->IsFiring() ? 1 : 0, item && item->IsBusy() ? 1 : 0);
    static string s_logged;
    if (state != s_logged) CryLogAlways("[SplitTest] CONTROLS state %s", state.c_str());
    s_logged = state;
    // How fast the look stick turns the view.
    static float s_from = -1, s_last = 0, s_turned = 0;
    const float now = SplitScreen::Seconds(), yaw = player->GetEntity()->GetWorldAngles().z;
    if (g_game.rx > 26000)
    {
        if (s_from < 0) { s_from = now; s_turned = 0; }
        else { float by = yaw - s_last; while (by > gf_PI) by -= gf_PI2; while (by < -gf_PI) by += gf_PI2; s_turned += fabsf(by); }
        s_last = yaw;
    }
    else if (s_from >= 0)
    {
        if (now - s_from > 0.5f) CryLogAlways("[SplitTest] CONTROLS turned %.0f degrees a second", RAD2DEG(s_turned) / (now - s_from));
        s_from = -1;
    }
}
}

Controls& SplitControls::Own() { return g_own; }

void SplitControls::Load(Controls& controls, int profile)
{
    controls = Controls();
    const string folder = PlayerFolder(profile);
    FILE* file = folder.empty() ? nullptr : fopen((folder + "\\controls.cfg").c_str(), "r");
    if (!file) return;
    if (!Read(controls, file)) CryLogAlways("[SplitScreen] Player %d: controls.cfg can not be read, standard controls", profile);
    fclose(file);
}

bool SplitControls::Save(const Controls& controls, int profile)
{
    const string folder = PlayerFolder(profile);
    if (folder.empty()) return false;
    SHCreateDirectoryExA(nullptr, folder.c_str(), nullptr);
    // Written beside it first: a full disk or a crash does not leave half a file.
    const string path = folder + "\\controls.cfg", fresh = path + ".new";
    FILE* file = fopen(fresh.c_str(), "w");
    if (!file) return false;
    const bool written = Write(controls, file);
    const bool fine = fclose(file) == 0 && written && MoveFileExA(fresh.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING);
    if (!fine) DeleteFileA(fresh.c_str());
    CryLogAlways("[SplitScreen] Player %d: controls kept=%d", profile, fine ? 1 : 0);
    return fine;
}

void SplitControls::Init()
{
    Load(g_own, SplitScreen::Profile());
    CryLogAlways("[SplitScreen] Controls: %s", g_own.Plain() ? "standard" : "the player's own");
}

void SplitControls::RestPad()
{
    // What is held now must not count as let go: a tap would follow.
    g_mapper.Reset();
    g_player = g_game = Raw();
    g_down = g_fresh = 0;
}

void SplitControls::MapPad(Raw& pad)
{
    g_player = pad;
    const Mapper::Result result = g_mapper.Update(pad, g_own, g_context, g_menu, GetTickCount());
    g_fresh |= result.down & ~g_down;
    g_down = result.down;
    // Nothing of their own: the game gets exactly what the pad says.
    if (!g_own.Plain()) pad = result.pad;
    if (SplitTest::Enabled() && (pad.buttons != g_game.buttons || (pad.lt >= kTriggerOn) != (g_game.lt >= kTriggerOn) || (pad.rt >= kTriggerOn) != (g_game.rt >= kTriggerOn)))
        CryLogAlways("[SplitTest] CONTROLS pad %04x %d %d game %04x %d %d", int(g_player.buttons), int(g_player.lt), int(g_player.rt), int(pad.buttons), int(pad.lt), int(pad.rt));
    g_game = pad;
}

void SplitControls::UpdateRumble()
{
    if (g_rumblePad >= 0 && int(GetTickCount() - g_rumbleUntil) >= 0) Rumble(g_rumblePad, 0);
}

void SplitControls::Update()
{
    if (!SplitScreen::Enabled() || !g_pGame || !g_pGameCVars) return;
    CPlayer* player = LocalPlayer();
    g_context = player && player->GetLinkedVehicle() ? Vehicle : Foot;
    CHUD* hud = g_pGame->GetHUD();
    // Not the suit menu: it is held open while the player runs and shoots on.
    g_menu = hud && (hud->IsPDAActive() || hud->IsBuyMenuActive() || (hud->GetModalHUD() && hud->GetModalHUD() == hud->GetWeaponMenu()));
    if (g_gameAimHold < 0) g_gameAimHold = g_pGameCVars->hud_ctrlZoomMode ? 1 : 0;
    g_pGameCVars->hud_ctrlZoomMode = g_own.aimHold < 0 ? g_gameAimHold : g_own.aimHold;
    UpdateActions();
    if (SplitTest::Enabled()) LogState(player);
}

bool SplitControls::GamePadDown(unsigned short mask) { return (g_game.buttons & mask) == mask; }
bool SplitControls::FireDown()
{
    const int button = g_own.slots[F_Fire].button;
    return (SplitPads::Held(g_player) >> (button < 0 ? int(RT) : button) & 1) != 0;
}
bool SplitControls::Raising() { return g_raising; }
bool SplitControls::SprintHold() { return g_own.sprintHold; }
bool SplitControls::PronesOnCrouch()
{
    const Slot &crouch = g_own.slots[F_Crouch], &prone = g_own.slots[F_Prone];
    return crouch.button >= 0 && crouch.button == prone.button && crouch.gesture == Press && prone.gesture == Hold;
}
bool SplitControls::ReloadsAlone() { return g_own.slots[F_Reload].button >= 0; }

namespace
{
bool Aiming()
{
    CPlayer* player = LocalPlayer();
    CItem* item = player ? static_cast<CItem*>(player->GetCurrentItem()) : nullptr;
    IWeapon* weapon = item ? item->GetIWeapon() : nullptr;
    return weapon && weapon->IsZoomed();
}
}

void SplitControls::ScaleLook(float& pitch, float& yaw)
{
    const float aim = g_own.lookAim != 100 && Aiming() ? g_own.lookAim / 100.0f : 1.0f;
    pitch *= aim * g_own.lookY / 100.0f;
    yaw *= aim * g_own.lookX / 100.0f;
}

// The vehicles take the stick to the power of three: the root of it makes the turning speed right.
float SplitControls::VehicleStick(const char* action, float value)
{
    const int percent = !strcmp(action, "xi_v_rotateyaw") ? g_own.lookX : !strcmp(action, "xi_v_rotatepitch") ? g_own.lookY : 100;
    return percent == 100 ? value : value * powf(percent / 100.0f, 1.0f / 3);
}

const char* SplitControls::HintWord(const char* action, const char* key, bool pad)
{
    static char s_text[48];
    if (!pad && strncmp(key, "xi_", 3)) return "";
    int function = FromGameAction(action, g_context);
    if (function < 0) function = FromGameAction(action, g_context == Vehicle ? Foot : Vehicle);
    // The game's pad has these on another action's button.
    if (function == F_Reload && g_own.slots[F_Reload].button < 0) function = F_Use;
    if (function == F_PreviousWeapon && g_own.slots[F_PreviousWeapon].button < 0) function = F_NextWeapon;
    if (function >= 0)
    {
        if (g_own.slots[function].button < 0) return "NO BUTTON";
        SlotText(g_own.slots[function], s_text, sizeof(s_text));
        return s_text;
    }
    const int button = FromKey(key);
    return button >= 0 ? Word(button) : "";
}

const char* SplitControls::FireWord()
{
    static char s_text[48];
    SlotText(g_own.slots[F_Fire], s_text, sizeof(s_text));
    return g_own.slots[F_Fire].button < 0 ? SplitButtons::Word(RT) : s_text;
}

const char* SplitControls::VehicleWord(int function)
{
    static char s_text[48];
    SlotText(g_own.slots[function], s_text, sizeof(s_text));
    return g_own.slots[function].button < 0 ? "NO BUTTON" : s_text;
}

unsigned SplitControls::Vibration() { return unsigned(g_own.vibration); }

void SplitControls::Rumble(int pad, int percent)
{
    typedef DWORD (WINAPI* SetState)(DWORD, void*);
    static SetState s_set = nullptr;
    if (!s_set)
        for (const char* name : {"xinput1_3.dll", "xinput1_4.dll", "xinput9_1_0.dll"})
            if (HMODULE module = GetModuleHandleA(name))
                if ((s_set = reinterpret_cast<SetState>(GetProcAddress(module, "XInputSetState")))) break;
    if (!s_set || pad < 0) return;
    if (g_rumblePad >= 0 && g_rumblePad != pad && percent) Rumble(g_rumblePad, 0);
    WORD motors[2] = {WORD(45000 * percent / 100), WORD(30000 * percent / 100)};
    s_set(DWORD(pad), motors);
    g_rumblePad = percent ? pad : -1;
    g_rumbleUntil = GetTickCount() + 350;
}

// ---- The page's side
namespace
{
struct Look { int look = -1, invert = -1; string others; };
// PlayerN/pausemenu.cfg of a player on the setup screen (SplitScreen::KeepSettings writes it in the game).
Look ReadLook(int profile)
{
    Look look;
    const string folder = PlayerFolder(profile);
    FILE* file = folder.empty() ? nullptr : fopen((folder + "\\pausemenu.cfg").c_str(), "r");
    if (file)
    {
        char key[64] = {};
        int value = 0;
        while (fscanf(file, "%63s %d", key, &value) == 2)
        {
            if (!strcmp(key, "look")) look.look = Clamp(value, 10, 100);
            else if (!strcmp(key, "invert")) look.invert = value ? 1 : 0;
            else { string line; line.Format("%s %d\n", key, value); look.others += line; }
        }
        fclose(file);
    }
    // Never set: what the game brings.
    if (look.look < 0) look.look = g_pGameCVars ? Clamp(int(g_pGameCVars->cl_controllersensitivity + 0.5f), 10, 100) : 45;
    if (look.invert < 0) look.invert = g_pGameCVars && g_pGameCVars->cl_invertController ? 1 : 0;
    return look;
}
void WriteLook(int profile, const Look& look)
{
    const string folder = PlayerFolder(profile);
    if (folder.empty()) return;
    SHCreateDirectoryExA(nullptr, folder.c_str(), nullptr);
    string text;
    text.Format("look %d\ninvert %d\n", look.look, look.invert);
    SplitScreen::SaveText(folder + "\\pausemenu.cfg", text + look.others);
}

struct KeyRow { const char* map; const char* action; const char* label; int where; };   // where: 1 on foot, 2 in vehicles, 3 both
const KeyRow kKeys[] =
{
    {"player", "moveforward", "FORWARD", 1}, {"player", "moveback", "BACK", 1}, {"player", "moveleft", "LEFT", 1}, {"player", "moveright", "RIGHT", 1},
    {"player", "jump", "JUMP", 1}, {"player", "crouch", "CROUCH", 1}, {"player", "prone", "LIE DOWN", 1}, {"player", "sprint", "SPRINT", 1},
    {"default", "attack1", "FIRE", 3}, {"default", "zoom", "AIM", 3}, {"player", "reload", "RELOAD", 1}, {"default", "use", "USE / GET OUT", 3},
    {"player", "special", "MELEE", 1}, {"player", "grenade", "GRENADE", 1}, {"player", "handgrenade", "OTHER GRENADE", 1}, {"player", "binoculars", "BINOCULARS", 1},
    {"default", "hud_suit_menu", "SUIT MENU", 3}, {"player", "nextitem", "NEXT WEAPON", 1}, {"player", "previtem", "PREVIOUS WEAPON", 1},
    {"player", "small", "PISTOL", 1}, {"player", "medium", "RIFLE", 1}, {"player", "explosive", "EXPLOSIVES", 1}, {"player", "utility", "TOOLS", 1},
    {"default", "firemode", "FIRE MODE", 3}, {"player", "hud_weapon_mod", "WEAPON ATTACHMENTS", 1}, {"player", "drop", "DROP WEAPON", 1},
    {"player", "leanleft", "LEAN LEFT", 1}, {"player", "leanright", "LEAN RIGHT", 1}, {"default", "hud_night_vision", "NIGHT VISION", 3}, {"default", "hud_show_pda_map", "MAP", 3},
    {"landvehicle", "v_moveforward", "VEHICLE: FORWARD", 2}, {"landvehicle", "v_moveback", "VEHICLE: BACK", 2}, {"landvehicle", "v_turnleft", "VEHICLE: LEFT", 2}, {"landvehicle", "v_turnright", "VEHICLE: RIGHT", 2},
    {"landvehicle", "v_brake", "VEHICLE: HANDBRAKE", 2}, {"landvehicle", "v_boost", "VEHICLE: BOOST", 2},
    {"vehicle", "v_changeview", "VEHICLE: VIEW", 2}, {"vehicle", "v_lights", "VEHICLE: LIGHTS", 2}, {"vehicle", "v_horn", "VEHICLE: HORN", 2},
};
const int kKeyCount = int(sizeof(kKeys) / sizeof(kKeys[0]));
int g_keyRows[kKeyCount];   // those that this game's action maps have
int g_keyRowCount = -1;

IPlayerProfileManager* Profiles() { return g_pGame ? g_pGame->GetIGameFramework()->GetIPlayerProfileManager() : nullptr; }
IPlayerProfile* Profile()
{
    IPlayerProfileManager* profiles = Profiles();
    return profiles ? profiles->GetCurrentProfile(profiles->GetCurrentUser()) : nullptr;
}
bool KeyOf(const KeyRow& row, char* key, size_t size)
{
    key[0] = 0;
    IPlayerProfile* profile = Profile();
    IActionMap* map = profile ? profile->GetActionMap(row.map) : nullptr;
    if (!map) return false;
    // The iterator, as the game's own key menu reads them.
    if (IActionMapBindInfoIteratorPtr iterator = map->CreateBindInfoIterator())
        while (const SActionMapBindInfo* info = iterator->Next())
            if (!strcmp(info->action, row.action))
            {
                if (info->nKeys > 0 && info->keys[0] && strncmp(info->keys[0], "xi_", 3) && info->keys[0][0] != '<') _snprintf_s(key, size, _TRUNCATE, "%s", info->keys[0]);
                return true;
            }
    return false;
}
void Bind(const KeyRow& row, const char* key)
{
    IPlayerProfile* profile = Profile();
    if (!profile) return;
    if (IActionMap* map = profile->GetActionMap(row.map)) map->BindAction(row.action, key, 0);
    // Boats have a map of their own with the same keys; the game's key menu does this too.
    if (!strcmp(row.map, "landvehicle"))
        if (IActionMap* sea = profile->GetActionMap("seavehicle")) sea->BindAction(row.action, key, 0);
}
void KeepKeys()
{
    IPlayerProfileManager::EProfileOperationResult result;
    const bool kept = Profiles() && Profiles()->SaveProfile(Profiles()->GetCurrentUser(), result);
    CryLogAlways("[SplitScreen] Keys kept=%d", kept ? 1 : 0);
}
}

int SplitControls::Host::Look()
{
    return game ? int(g_pGameCVars->cl_controllersensitivity + 0.5f) : ReadLook(profile).look;
}
void SplitControls::Host::SetLook(int value)
{
    touched = true;
    if (!game) { ::Look look = ReadLook(profile); look.look = value; WriteLook(profile, look); return; }
    char text[16];
    sprintf_s(text, "%d", value);
    if (ICVar* speed = gEnv->pConsole->GetCVar("cl_controllersensitivity")) speed->Set(text);
    g_pGameCVars->cl_controllersensitivity = float(value);
    SplitScreen::KeepSettings();
}
bool SplitControls::Host::Invert()
{
    return game ? g_pGameCVars->cl_invertController != 0 : ReadLook(profile).invert != 0;
}
void SplitControls::Host::SetInvert(bool on)
{
    touched = true;
    if (!game) { ::Look look = ReadLook(profile); look.invert = on ? 1 : 0; WriteLook(profile, look); return; }
    if (ICVar* invert = gEnv->pConsole->GetCVar("cl_invertController")) invert->Set(on ? 1 : 0);
    SplitScreen::KeepSettings();
}
bool SplitControls::Host::AimHold() { return g_gameAimHold >= 0 ? g_gameAimHold != 0 : g_pGameCVars && g_pGameCVars->hud_ctrlZoomMode != 0; }
void SplitControls::Host::SetNames(int style)
{
    if (game) SplitScreen::SetButtons(style);
    else { SplitButtons::Current() = style; SplitScreen::WriteButtons(profile, style); }
}
void SplitControls::Host::Rumble() { SplitControls::Rumble(pad, controls->vibration); }
void SplitControls::Host::Changed() { Save(*controls, game ? SplitScreen::Profile() : profile); }

int SplitControls::Host::Keys()
{
    if (!game || SplitScreen::PadPlayer()) return 0;
    if (g_keyRowCount < 0)
    {
        g_keyRowCount = 0;
        char key[32];
        for (int i = 0; i < kKeyCount; ++i) if (KeyOf(kKeys[i], key, sizeof(key))) g_keyRows[g_keyRowCount++] = i;
        CryLogAlways("[SplitScreen] Keys: %d of %d actions found", g_keyRowCount, kKeyCount);
    }
    return g_keyRowCount;
}
// The chat of online co-op is no action of the game: it counts as one row more when a key is given out.
const char* SplitControls::Host::KeyLabel(int row) { return row >= Keys() ? "CHAT (ONLINE)" : kKeys[g_keyRows[row]].label; }
bool SplitControls::ActionKey(const char* map, const char* action, char* key, size_t size)
{
    const KeyRow row = {map, action, "", 3};
    return KeyOf(row, key, size) && key[0];
}
const char* SplitControls::KeyUser(const char* key)
{
    char other[32];
    for (const KeyRow& row : kKeys) if (KeyOf(row, other, sizeof(other)) && !stricmp(other, key)) return row.label;
    IActionMapManager* manager = g_pGame->GetIGameFramework()->GetIActionMapManager();
    IActionMapIteratorPtr maps = manager ? manager->CreateActionMapIterator() : nullptr;
    while (IActionMap* map = maps ? maps->Next() : nullptr)
        if (IActionMapBindInfoIteratorPtr actions = map->CreateBindInfoIterator())
            while (const SActionMapBindInfo* info = actions->Next())
            {
                // The game's own chat windows never open in co-op.
                if (!strcmp(info->action, "hud_openchat") || !strcmp(info->action, "hud_openteamchat")) continue;
                for (int i = 0; i < info->nKeys; ++i) if (info->keys[i] && !stricmp(info->keys[i], key)) return "";
            }
    return nullptr;
}
const char* SplitControls::Host::KeyText(int row)
{
    static char s_text[48];
    char key[32];
    KeyOf(kKeys[g_keyRows[row]], key, sizeof(key));
    static const struct { const char* key; const char* text; } names[] =
    {
        {"mouse1", "LEFT MOUSE"}, {"mouse2", "RIGHT MOUSE"}, {"mouse3", "MIDDLE MOUSE"}, {"mwheel_up", "WHEEL UP"}, {"mwheel_down", "WHEEL DOWN"},
        {"lctrl", "LEFT CTRL"}, {"rctrl", "RIGHT CTRL"}, {"lshift", "LEFT SHIFT"}, {"rshift", "RIGHT SHIFT"}, {"lalt", "LEFT ALT"}, {"ralt", "RIGHT ALT"},
        {"pgup", "PAGE UP"}, {"pgdn", "PAGE DOWN"}, {"capslock", "CAPS LOCK"},
    };
    for (const auto& name : names) if (!strcmp(key, name.key)) return name.text;
    size_t i = 0;
    for (; key[i]; ++i) s_text[i] = key[i] == '_' ? ' ' : char(toupper(static_cast<unsigned char>(key[i])));
    s_text[i] = 0;
    return i ? s_text : "NONE";
}
int SplitControls::Host::KeyOwner(int row, const char* key)
{
    char other[32];
    for (int i = 0; i < Keys(); ++i)
        if (i != row && (kKeys[g_keyRows[i]].where & kKeys[g_keyRows[row]].where) && KeyOf(kKeys[g_keyRows[i]], other, sizeof(other)) && !stricmp(other, key)) return i;
    return !stricmp(SplitChat::Key(), key) ? Keys() : -1;
}
void SplitControls::Host::BindKey(int row, const char* key, bool swap)
{
    const int owner = KeyOwner(row, key);
    char before[32];
    KeyOf(kKeys[g_keyRows[row]], before, sizeof(before));
    if (owner >= Keys())
    {
        // It can only have a key of the keyboard; without one it is opened by none.
        char refused[96];
        Bind(kKeys[g_keyRows[row]], key);
        if (!swap || !before[0] || !SplitChat::PageHost().SetKey(before, refused, sizeof(refused))) SplitChat::GiveKey("none");
    }
    else if (owner >= 0) Bind(kKeys[g_keyRows[owner]], swap && before[0] ? before : "<unknown>");
    Bind(kKeys[g_keyRows[row]], key);
    CryLogAlways("[SplitScreen] Key %s: %s -> %s", kKeys[g_keyRows[row]].action, before, key);
    KeepKeys();
}
void SplitControls::Host::ResetKeys()
{
    // As RESTORE DEFAULTS in the game's own menu.
    IActionMapManager* maps = g_pGame->GetIGameFramework()->GetIActionMapManager();
    XmlNodeRef root = GetISystem()->LoadXmlFile("libs/config/defaultProfile.xml");
    if (!maps || !root) return;
    maps->LoadFromXML(root);
    KeepKeys();
    SplitChat::GiveKey("");
}
