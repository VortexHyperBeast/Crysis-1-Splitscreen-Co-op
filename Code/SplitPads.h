#pragma once

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "SplitButtons.h"

// Each player's own controls: what every action of the game sits on, and the pad that the game gets to see because of it.
// The game keeps its own action maps. They know one fixed pad ("the game's pad"), and Mapper turns the buttons that the
// player really presses into that pad's. So everything that listens to the pad in the game (action maps, menus, skip
// votes) stays as it is. What the game has on no pad button is raised as an action (SplitControls.cpp).
// BACK and START are never remapped: pause menu, map, joining and skipping always work.
// No engine types, so it is tested outside the game (scripts/controls-test.cpp).
namespace SplitPads
{
using namespace SplitButtons;

enum { kHoldMs = 300, kPulseMs = 90, kTriggerOn = 60, kTriggerOff = 30 };

struct Raw
{
    unsigned short buttons = 0;
    unsigned char lt = 0, rt = 0;
    short lx = 0, ly = 0, rx = 0, ry = 0;
};

inline unsigned short Mask(int button)
{
    static const unsigned short masks[Button_Count] = {0x1000, 0x2000, 0x4000, 0x8000, 0x0100, 0x0200, 0, 0, 0x0040, 0x0080, 0x0010, 0x0020, 0x0001, 0x0002, 0x0004, 0x0008};
    return button >= 0 && button < Button_Count ? masks[button] : static_cast<unsigned short>(0);
}
inline bool Assignable(int button) { return button >= 0 && button < Button_Count && button != Start && button != Back; }

// The buttons that are down, one bit each (1 << Button).
inline unsigned Held(const Raw& raw)
{
    unsigned held = 0;
    for (int b = 0; b < Button_Count; ++b) if (raw.buttons & Mask(b)) held |= 1u << b;
    if (raw.lt >= kTriggerOn) held |= 1u << LT;
    if (raw.rt >= kTriggerOn) held |= 1u << RT;
    return held;
}

enum Context { Foot, Vehicle };
enum Gesture { Press, Hold };   // Hold: the second action of a button, once it is held
enum Kind
{
    Kind_Pad,      // a button of the game's pad
    Kind_Action,   // an action of the game that its pad does not have
    Kind_Repeat,   // the same, sent again every frame while it is held
    Kind_Gas, Kind_Reverse   // the left stick, forward and back
};

enum Function
{
    F_Fire, F_Aim, F_Use, F_Reload, F_Jump, F_Crouch, F_Prone, F_Sprint, F_Melee, F_Grenade, F_Binoculars, F_SuitMenu,
    F_NextWeapon, F_PreviousWeapon, F_FireMode, F_Attachments, F_LeanLeft, F_LeanRight, F_Armour, F_Speed, F_Strength, F_Cloak,
    F_NightVision, F_Small, F_Medium, F_Explosive, F_Drop,
    F_VFire, F_VAim, F_VExit, F_VSeat, F_VView, F_VBrake, F_VBoost, F_VLights, F_VHorn, F_VUp, F_VDown, F_VSuitMenu,
    F_VGas, F_VReverse, F_VSeat1, F_VRollLeft, F_VRollRight, F_VNightVision,
    F_Count, F_None = -1
};

struct Info
{
    const char* id;        // in the player's file
    const char* label;
    int context, kind;
    int button;            // Kind_Pad: the button of the game's pad
    const char* action;    // the game's name; Kind_Pad: names that the game's hints use, with commas around each
};
inline const Info& Of(int function)
{
    static const Info infos[F_Count] =
    {
        {"fire", "FIRE", Foot, Kind_Pad, RT, ",attack1,"},
        {"aim", "AIM / ZOOM IN", Foot, Kind_Pad, RB, ",zoom,xi_zoom,zoom_in,"},
        {"use", "USE / RELOAD", Foot, Kind_Pad, X, ",use,xi_use,"},
        {"reload", "RELOAD ONLY", Foot, Kind_Action, Button_None, "reload"},
        {"jump", "JUMP", Foot, Kind_Pad, A, ",jump,"},
        {"crouch", "CROUCH", Foot, Kind_Pad, B, ",crouch,togglestance,"},
        {"prone", "LIE DOWN", Foot, Kind_Action, Button_None, "prone"},
        {"sprint", "SPRINT", Foot, Kind_Pad, L3, ",sprint,"},
        {"melee", "MELEE", Foot, Kind_Pad, R3, ",special,"},
        {"grenade", "GRENADE (HELD: OTHER TYPE)", Foot, Kind_Pad, Y, ",grenade,xi_grenade,handgrenade,xi_handgrenade,"},
        {"binoculars", "BINOCULARS / ZOOM OUT", Foot, Kind_Pad, LB, ",binoculars,xi_binoculars,zoom_out,"},
        {"suitmenu", "SUIT MENU", Foot, Kind_Pad, LT, ",hud_suit_menu,hud_suit_mod,suitmode,"},
        {"nextweapon", "NEXT WEAPON", Foot, Kind_Pad, Left, ",nextitem,"},
        {"previousweapon", "PREVIOUS WEAPON", Foot, Kind_Action, Button_None, "previtem"},
        {"firemode", "FIRE MODE", Foot, Kind_Pad, Up, ",firemode,"},
        {"attachments", "WEAPON ATTACHMENTS", Foot, Kind_Pad, Down, ",hud_weapon_mod,"},
        {"leanleft", "LEAN LEFT", Foot, Kind_Repeat, Button_None, "leanleft"},
        {"leanright", "LEAN RIGHT", Foot, Kind_Repeat, Button_None, "leanright"},
        {"armour", "SUIT: ARMOR", Foot, Kind_Action, Button_None, "defensemode"},
        {"speed", "SUIT: SPEED", Foot, Kind_Action, Button_None, "speedmode"},
        {"strength", "SUIT: STRENGTH", Foot, Kind_Action, Button_None, "strengthmode"},
        {"cloak", "SUIT: CLOAK", Foot, Kind_Action, Button_None, "suitcloak"},
        {"nightvision", "NIGHT VISION", Foot, Kind_Action, Button_None, "hud_night_vision"},
        {"small", "PISTOL", Foot, Kind_Action, Button_None, "small"},
        {"medium", "RIFLE", Foot, Kind_Action, Button_None, "medium"},
        {"explosive", "EXPLOSIVES", Foot, Kind_Action, Button_None, "explosive"},
        {"drop", "DROP WEAPON", Foot, Kind_Action, Button_None, "drop"},

        {"v_fire", "FIRE", Vehicle, Kind_Pad, RT, ",attack1,"},
        {"v_aim", "SECOND WEAPON", Vehicle, Kind_Pad, RB, ",zoom,xi_zoom,"},
        {"v_exit", "GET OUT", Vehicle, Kind_Pad, X, ",use,xi_use,"},
        {"v_seat", "CHANGE SEAT", Vehicle, Kind_Pad, Y, ",v_changeseat,"},
        {"v_view", "CHANGE VIEW", Vehicle, Kind_Pad, B, ",v_changeview,"},
        {"v_brake", "HANDBRAKE", Vehicle, Kind_Pad, A, ",v_brake,"},
        {"v_boost", "BOOST", Vehicle, Kind_Pad, LB, ",v_boost,"},
        {"v_lights", "LIGHTS", Vehicle, Kind_Pad, L3, ",v_lights,"},
        {"v_horn", "HORN", Vehicle, Kind_Pad, R3, ",v_horn,"},
        {"v_up", "FIRE MODE / VTOL UP", Vehicle, Kind_Pad, Up, ",firemode,v_moveup,"},
        {"v_down", "VTOL DOWN", Vehicle, Kind_Pad, Down, ",v_movedown,"},
        {"v_suitmenu", "SUIT MENU", Vehicle, Kind_Pad, LT, ",hud_suit_menu,hud_suit_mod,suitmode,"},
        {"v_gas", "ACCELERATE", Vehicle, Kind_Gas, Button_None, ""},
        {"v_reverse", "BRAKE / REVERSE", Vehicle, Kind_Reverse, Button_None, ""},
        {"v_seat1", "DRIVER'S SEAT", Vehicle, Kind_Action, Button_None, "v_changeseat1"},
        {"v_rollleft", "ROLL LEFT", Vehicle, Kind_Repeat, Button_None, "v_rollleft"},
        {"v_rollright", "ROLL RIGHT", Vehicle, Kind_Repeat, Button_None, "v_rollright"},
        {"v_nightvision", "NIGHT VISION", Vehicle, Kind_Action, Button_None, "hud_night_vision"},
    };
    return infos[function];
}
inline int First(int context) { return context == Vehicle ? int(F_VFire) : 0; }
inline int Count(int context) { return context == Vehicle ? int(F_Count) - int(F_VFire) : int(F_VFire); }
// These open a menu of the game, and close it with the same button.
inline bool OpensMenu(int function) { return function == F_SuitMenu || function == F_VSuitMenu || function == F_Attachments; }

struct Slot { signed char button = Button_None, gesture = Press; };
inline bool operator==(const Slot& a, const Slot& b) { return a.button == b.button && (a.button < 0 || a.gesture == b.gesture); }

enum Layout { Layout_Standard, Layout_Modern, Layout_Original, Layout_Bumpers, Layout_Left, Layout_Drive, Layout_Count };
inline const char* LayoutName(int layout)
{
    static const char* const names[Layout_Count] = {"STANDARD", "MODERN SHOOTER", "ORIGINAL CRYSIS", "BUMPER SHOOTER", "LEFT-HANDED", "DRIVE WITH TRIGGERS"};
    return names[layout];
}

struct Controls
{
    Slot slots[F_Count];
    int lookX = 100, lookY = 100, lookAim = 100;   // percent of the player's look speed
    int deadMove = -1, deadLook = -1;              // dead zone in percent of the stick's way; -1 = the game's own
    bool swapSticks = false;
    bool sprintHold = false;                       // sprint while the button is held; false = a press starts it
    int aimHold = -1;                              // 1 = aim while held, 0 = a press aims, -1 = as the game is set
    int vibration = 100;                           // percent

    Controls() { SetLayout(Layout_Standard); }

    int Find(int context, int button, int gesture) const
    {
        if (button < 0) return F_None;
        for (int f = First(context), end = f + Count(context); f < end; ++f)
            if (slots[f].button == button && slots[f].gesture == gesture) return f;
        return F_None;
    }
    void Set(int function, int button, int gesture = Press)
    {
        const int other = Find(Of(function).context, button, gesture);
        if (other >= 0) slots[other] = Slot();
        slots[function].button = static_cast<signed char>(button);
        slots[function].gesture = static_cast<signed char>(button < 0 ? int(Press) : gesture);
    }
    // The action that is on the wanted button gets this one's button.
    void Swap(int function, int button, int gesture)
    {
        const int other = Find(Of(function).context, button, gesture);
        const Slot before = slots[function];
        slots[function] = Slot();
        Set(function, button, gesture);
        if (other >= 0 && other != function) slots[other] = before;
    }
    void SetLayout(int layout)
    {
        // Driving with the triggers is about vehicles only, everything on foot stays.
        for (int f = layout == Layout_Drive ? First(Vehicle) : 0; f < F_Count; ++f)
        {
            slots[f] = Slot();
            slots[f].button = static_cast<signed char>(Of(f).kind == Kind_Pad ? Of(f).button : int(Button_None));
        }
        if (layout == Layout_Drive)
        {
            Set(F_VSuitMenu, Button_None);
            Set(F_VGas, RT);
            Set(F_VReverse, LT);
            Set(F_VFire, RB);
            Set(F_VAim, LB);
            Set(F_VBoost, B);
            Set(F_VView, Right);
            Set(F_VSuitMenu, Left);
            return;
        }
        // crouch, and prone when held
        Set(F_Prone, B, Hold);
        swapSticks = false;
        sprintHold = false;
        switch (layout)
        {
        case Layout_Modern:
            Set(F_Aim, LT); Set(F_SuitMenu, LB); Set(F_Grenade, RB); Set(F_NextWeapon, Y); Set(F_Binoculars, Left); Set(F_NightVision, Right);
            Set(F_VAim, LT); Set(F_VSuitMenu, LB); Set(F_VBoost, RB);
            break;
        case Layout_Original:
            Set(F_Binoculars, B); Set(F_Prone, Button_None); Set(F_Sprint, LB); Set(F_Crouch, L3);
            sprintHold = true;
            break;
        case Layout_Bumpers:
            Set(F_Fire, RB); Set(F_Aim, LB); Set(F_Binoculars, RT);
            Set(F_VFire, RB); Set(F_VAim, LB); Set(F_VBoost, RT);
            break;
        case Layout_Left:
            Set(F_Fire, LT); Set(F_SuitMenu, RT); Set(F_Aim, LB); Set(F_Binoculars, RB); Set(F_Sprint, R3); Set(F_Melee, L3);
            Set(F_VFire, LT); Set(F_VSuitMenu, RT); Set(F_VAim, LB); Set(F_VBoost, RB); Set(F_VHorn, L3); Set(F_VLights, R3);
            swapSticks = true;
            break;
        }
    }
    bool Matches(const Controls& other, int context) const
    {
        for (int f = First(context), end = f + Count(context); f < end; ++f) if (!(slots[f] == other.slots[f])) return false;
        return true;
    }
    // Driving with the triggers can go with any of the others.
    bool HasLayout(int layout) const
    {
        Controls other;
        other.SetLayout(layout);
        if (layout == Layout_Drive) return Matches(other, Vehicle);
        return Matches(other, Foot) && swapSticks == other.swapSticks && sprintHold == other.sprintHold && (Matches(other, Vehicle) || HasLayout(Layout_Drive));
    }
    // The pad goes to the game as it is.
    bool Plain() const { const Controls standard; return Matches(standard, Foot) && Matches(standard, Vehicle) && !swapSticks && deadMove < 0 && deadLook < 0; }
};

inline int Clamp(int value, int low, int high) { return value < low ? low : value > high ? high : value; }

struct Setting { const char* name; int low, high; };
inline const Setting* Settings()
{
    static const Setting settings[] = {{"lookx", 25, 200}, {"looky", 25, 200}, {"lookaim", 25, 200}, {"deadmove", -1, 50}, {"deadlook", -1, 50},
        {"swapsticks", 0, 1}, {"sprinthold", 0, 1}, {"aimhold", -1, 1}, {"vibration", 0, 100}, {nullptr, 0, 0}};
    return settings;
}
inline int Get(const Controls& c, int setting)
{
    const int values[] = {c.lookX, c.lookY, c.lookAim, c.deadMove, c.deadLook, c.swapSticks ? 1 : 0, c.sprintHold ? 1 : 0, c.aimHold, c.vibration};
    return values[setting];
}
inline void Put(Controls& c, int setting, int value)
{
    value = Clamp(value, Settings()[setting].low, Settings()[setting].high);
    switch (setting)
    {
    case 0: c.lookX = value; break;
    case 1: c.lookY = value; break;
    case 2: c.lookAim = value; break;
    case 3: c.deadMove = value; break;
    case 4: c.deadLook = value; break;
    case 5: c.swapSticks = value != 0; break;
    case 6: c.sprintHold = value != 0; break;
    case 7: c.aimHold = value; break;
    case 8: c.vibration = value; break;
    }
}

// One line for each action and setting. A file by hand or from another version: what is missing keeps the standard,
// what is not known is left out, and no button does two things at once.
inline bool Write(const Controls& controls, FILE* file)
{
    bool fine = fprintf(file, "controls 1\n") > 0;
    for (int f = 0; f < F_Count; ++f)
    {
        const Slot& slot = controls.slots[f];
        static const char* const names[Button_Count] = {"A", "B", "X", "Y", "LB", "RB", "LT", "RT", "L3", "R3", "START", "BACK", "UP", "DOWN", "LEFT", "RIGHT"};
        fine = fprintf(file, "%s %s%s\n", Of(f).id, slot.button < 0 ? "none" : names[int(slot.button)], slot.button >= 0 && slot.gesture == Hold ? " hold" : "") > 0 && fine;
    }
    for (int s = 0; Settings()[s].name; ++s) fine = fprintf(file, "%s %d\n", Settings()[s].name, Get(controls, s)) > 0 && fine;
    return fine;
}
inline bool Read(Controls& controls, FILE* file)
{
    controls = Controls();
    char line[128], key[32], value[32], more[32];
    bool known = false;
    while (fgets(line, sizeof(line), file))
    {
        key[0] = value[0] = more[0] = 0;
        if (sscanf(line, "%31s %31s %31s", key, value, more) < 2) continue;
        if (!strcmp(key, "controls")) { known = true; continue; }
        for (int f = 0; f < F_Count; ++f)
            if (!strcmp(key, Of(f).id))
            {
                const int button = FromName(value, strlen(value));
                if (!strcmp(value, "none")) controls.Set(f, Button_None);
                else if (Assignable(button)) { controls.slots[f] = Slot(); controls.Set(f, button, strcmp(more, "hold") ? Press : Hold); }
            }
        for (int s = 0; Settings()[s].name; ++s) if (!strcmp(key, Settings()[s].name)) Put(controls, s, atoi(value));
    }
    return known;
}

// The stick's way beyond the dead zone counts in full. The game has a dead zone of its own (about 24 %): what leaves ours starts there.
inline void DeadZone(short& x, short& y, int percent)
{
    if (percent < 0) return;
    const float fx = x / 32767.0f, fy = y / 32767.0f, size = sqrtf(fx * fx + fy * fy), dead = percent / 100.0f, own = 0.245f;
    if (size <= dead || size < 0.01f) { x = y = 0; return; }
    const float way = size >= 1 ? 1.0f : (size - dead) / (1 - dead);
    const float scale = (own + way * (1 - own)) / size * 32767.0f;
    auto whole = [](float value) { return static_cast<short>(value > 32767 ? 32767 : value < -32767 ? -32767 : value); };
    x = whole(fx * scale);
    y = whole(fy * scale);
}

// From the player's buttons to the game's pad, one call for each time the game asks for the pad.
class Mapper
{
public:
    struct Result
    {
        Raw pad;
        unsigned long long down = 0;   // functions that are active, one bit each
    };

    // menu: a menu of the game is open (suit, weapon, map): there the buttons are the game's own.
    Result Update(const Raw& raw, const Controls& controls, int context, bool menu, unsigned now)
    {
        Result result;
        const Raw& r = raw;
        result.pad.buttons = static_cast<unsigned short>(r.buttons & (Mask(Start) | Mask(Back)));
        const bool swap = controls.swapSticks;
        result.pad.lx = swap ? r.rx : r.lx; result.pad.ly = swap ? r.ry : r.ly;
        result.pad.rx = swap ? r.lx : r.rx; result.pad.ry = swap ? r.ly : r.ry;
        DeadZone(result.pad.lx, result.pad.ly, controls.deadMove);
        DeadZone(result.pad.rx, result.pad.ry, controls.deadLook);
        for (int b = 0; b < Button_Count; ++b) if (Assignable(b)) Step(b, raw, controls, context, menu, now, result);
        return result;
    }
    void Reset() { for (State& state : m_states) state = State(); }

private:
    struct State
    {
        bool down = false, held = false;       // held: the second action has begun
        bool plain = false;                    // pressed in a menu of the game
        int press = F_None, hold = F_None;     // as the button was assigned when it went down
        unsigned since = 0;
        int pulse = F_None;                    // a tap, for a moment
        unsigned pulseAt = 0;
    } m_states[Button_Count];

    static unsigned char Value(const Raw& raw, int button) { return button == LT ? raw.lt : button == RT ? raw.rt : raw.buttons & Mask(button) ? 255 : 0; }

    static void Down(Result& result, int button, unsigned char value)
    {
        if (button == LT) { if (value > result.pad.lt) result.pad.lt = value; }
        else if (button == RT) { if (value > result.pad.rt) result.pad.rt = value; }
        else if (value) result.pad.buttons |= Mask(button);
    }
    static void Push(Result& result, int function, unsigned char value)
    {
        if (function < 0) return;
        const Info& info = Of(function);
        result.down |= 1ull << function;
        if (info.kind == Kind_Pad) Down(result, info.button, value);
        else if (info.kind == Kind_Gas || info.kind == Kind_Reverse)
        {
            const int y = result.pad.ly + (info.kind == Kind_Gas ? 1 : -1) * value * 32767 / 255;
            result.pad.ly = static_cast<short>(Clamp(y, -32767, 32767));
        }
    }

    void Step(int button, const Raw& raw, const Controls& controls, int context, bool menu, unsigned now, Result& result)
    {
        State& state = m_states[button];
        const unsigned char value = Value(raw, button);
        const bool trigger = button == LT || button == RT;
        const bool down = trigger ? value >= (state.down ? kTriggerOff : kTriggerOn) : value != 0;
        if (down && !state.down)
        {
            state.down = true;
            state.held = false;
            state.since = now;
            state.press = controls.Find(context, button, Press);
            state.hold = controls.Find(context, button, Hold);
            state.plain = menu && !OpensMenu(state.press);
        }
        else if (!down && state.down)
        {
            state.down = false;
            // Let go early: it was a tap. The game must see it for at least one of its frames.
            if (!state.plain && state.hold >= 0 && !Together(state) && !state.held && state.press >= 0) { state.pulse = state.press; state.pulseAt = now; }
        }
        if (state.pulse >= 0)
        {
            Push(result, state.pulse, 255);
            if (now - state.pulseAt >= kPulseMs) state.pulse = F_None;
        }
        if (!state.down)
        {
            // A trigger's first way, before it counts as pressed, belongs to the action too (acceleration).
            if (trigger && value)
            {
                const int function = controls.Find(context, button, Press);
                if (function >= 0 && controls.Find(context, button, Hold) < 0)
                {
                    const Info& info = Of(function);
                    if (info.kind == Kind_Gas || info.kind == Kind_Reverse || (info.kind == Kind_Pad && (info.button == LT || info.button == RT)))
                    {
                        const unsigned long long before = result.down;
                        Push(result, function, value);
                        result.down = before;
                    }
                }
            }
            return;
        }
        if (state.plain) { Down(result, button, value); return; }
        if (state.hold < 0) { Push(result, state.press, OnTrigger(state.press, value)); return; }
        if (Together(state)) { Push(result, F_Crouch, 255); return; }
        if (!state.held && now - state.since >= kHoldMs) state.held = true;
        if (state.held) Push(result, state.hold, 255);
    }
    // Crouch with prone on the same button: crouching starts at once, and the game's side goes on to prone (SplitPadUpdate.inc).
    static bool Together(const State& state) { return state.press == F_Crouch && state.hold == F_Prone; }
    // Only what is made for a trigger gets its way; for the rest a trigger is pressed or not.
    static unsigned char OnTrigger(int function, unsigned char value)
    {
        if (function < 0) return 255;
        const Info& info = Of(function);
        return info.kind == Kind_Gas || info.kind == Kind_Reverse || (info.kind == Kind_Pad && (info.button == LT || info.button == RT)) ? value : static_cast<unsigned char>(255);
    }
};

// "B", or "HOLD B".
inline void SlotText(const Slot& slot, char* text, size_t size, int style = Current())
{
    if (slot.button < 0) snprintf(text, size, "NONE");
    else snprintf(text, size, "%s%s", slot.gesture == Hold ? "HOLD " : "", Word(slot.button, style));
}

// Which action of ours a name from the game's action maps is, or F_None.
inline int FromGameAction(const char* action, int context)
{
    char name[48];
    snprintf(name, sizeof(name), ",%s,", action);
    for (int f = First(context), end = f + Count(context); f < end; ++f)
        if (Of(f).kind == Kind_Pad ? strstr(Of(f).action, name) != nullptr : !strcmp(Of(f).action, action)) return f;
    return F_None;
}
}
