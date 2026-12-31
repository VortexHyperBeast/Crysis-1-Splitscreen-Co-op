#pragma once

#include <cstdio>
#include <cstring>

// The one place that turns a button of the pad into the name or the symbol a player reads. Every hint of our own menus
// is written with the button in braces, "{A}  SELECT", and passes through Hint; the game's own hints get their button
// names here too (HUDTextEvents, see PatchObjectives.cmake). The setting BUTTONS is each player's own (this window's:
// Current). It changes no input: a PlayStation controller arrives as an Xbox one, from Steam Input or DS4Windows.
// No engine types, so it can be tested outside the game.
namespace SplitButtons
{
enum Style { Style_Xbox, Style_PlayStation };
inline int& Current() { static int s_style = Style_Xbox; return s_style; }
inline const char* StyleName(int style) { return style == Style_PlayStation ? "PLAYSTATION" : "XBOX"; }

enum Button { A, B, X, Y, LB, RB, LT, RT, L3, R3, Start, Back, Up, Down, Left, Right, Button_Count, Button_None = -1 };

// One letter wide in a text, and drawn by SplitArt::Symbol: made of plain rectangles, no maker's artwork.
enum : char { Symbol_Cross = 1, Symbol_Circle, Symbol_Square, Symbol_Triangle };
inline bool IsSymbol(char c) { return c >= Symbol_Cross && c <= Symbol_Triangle; }

inline const char* Word(int button, int style = Current())
{
    static const char* const words[2][Button_Count] =
    {
        {"A", "B", "X", "Y", "LB", "RB", "LT", "RT", "L3", "R3", "START", "BACK", "D-PAD UP", "D-PAD DOWN", "D-PAD LEFT", "D-PAD RIGHT"},
        {"CROSS", "CIRCLE", "SQUARE", "TRIANGLE", "L1", "R1", "L2", "R2", "L3", "R3", "OPTIONS", "SHARE", "D-PAD UP", "D-PAD DOWN", "D-PAD LEFT", "D-PAD RIGHT"},
    };
    return button >= 0 && button < Button_Count ? words[style == Style_PlayStation ? 1 : 0][button] : "";
}
// For our own menus: the four main buttons of a PlayStation controller as their symbols.
inline const char* Label(int button, int style = Current())
{
    static const char symbols[4][2] = {{Symbol_Cross, 0}, {Symbol_Circle, 0}, {Symbol_Square, 0}, {Symbol_Triangle, 0}};
    return style == Style_PlayStation && button >= A && button <= Y ? symbols[button] : Word(button, style);
}

// A button by its name between the braces of a hint.
inline int FromName(const char* name, size_t length)
{
    static const char* const names[Button_Count] = {"A", "B", "X", "Y", "LB", "RB", "LT", "RT", "L3", "R3", "START", "BACK", "UP", "DOWN", "LEFT", "RIGHT"};
    for (int i = 0; i < Button_Count; ++i) if (strlen(names[i]) == length && !strncmp(names[i], name, length)) return i;
    return Button_None;
}
// A button by the name of its key in the game's action maps (xi_shoulderl ...).
inline int FromKey(const char* key)
{
    static const struct { const char* name; int button; } keys[] =
    {
        {"xi_shoulderl", LB}, {"xi_shoulderr", RB}, {"xi_triggerl", LT}, {"xi_triggerr", RT}, {"xi_start", Start}, {"xi_back", Back},
        {"xi_dpad_up", Up}, {"xi_dpad_down", Down}, {"xi_dpad_left", Left}, {"xi_dpad_right", Right},
    };
    static const struct { const char* name; int button; } whole[] = {{"xi_a", A}, {"xi_b", B}, {"xi_x", X}, {"xi_y", Y}, {"xi_thumbl", L3}, {"xi_thumbr", R3}};
    for (const auto& entry : whole) if (!strcmp(key, entry.name)) return entry.button;
    for (const auto& entry : keys) if (!strncmp(key, entry.name, strlen(entry.name))) return entry.button;   // xi_triggerl_btn too
    return Button_None;
}
// A button by what it does, where our pad layout differs from the game's action maps (SplitPadActions.inc).
inline int FromAction(const char* action)
{
    if (!strcmp(action, "sprint")) return L3;
    if (!strcmp(action, "crouch") || !strcmp(action, "prone")) return B;
    if (!strcmp(action, "binoculars")) return LB;
    return Button_None;
}

// "{A}  SELECT      {B}  BACK" for a player to read.
struct Hint
{
    char text[224];
    explicit Hint(const char* from, int style = Current())
    {
        size_t used = 0;
        while (*from && used < sizeof(text) - 1)
        {
            const char* end = *from == '{' ? strchr(from, '}') : nullptr;
            const int button = end ? FromName(from + 1, size_t(end - from - 1)) : int(Button_None);
            if (button < 0) { text[used++] = *from++; continue; }
            for (const char* label = Label(button, style); *label && used < sizeof(text) - 1; ++label) text[used++] = *label;
            from = end + 1;
        }
        text[used] = 0;
    }
    operator const char*() const { return text; }
};
}
