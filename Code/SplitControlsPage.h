#pragma once

#include "SplitArt.h"
#include "SplitPads.h"

// The page CONTROLS: a player's actions and settings on the left, their controller on the right. Used on the setup
// screen and in each player's own pause panel (SplitControls.cpp feeds it). The page itself is always moved with the
// same buttons, whatever the player has assigned, so nobody can lock themselves out.
// No engine types: scripts/controls-test.cpp runs it and draws it outside the game.
namespace SplitControlsPage
{
using namespace SplitPads;
using SplitArt::Area;
using SplitArt::Canvas;
using SplitArt::Color;
using SplitArt::Fit;

enum Tab { Tab_Foot, Tab_Vehicle, Tab_Sticks, Tab_Layouts, Tab_Keys, Tab_Count };
enum StickRow { Row_Look, Row_LookX, Row_LookY, Row_LookAim, Row_Invert, Row_Swap, Row_DeadMove, Row_DeadLook, Row_Sprint, Row_AimHold, Row_Vibration, Row_Names, StickRow_Count };
static const int kRows = 10;   // rows that are seen at once

// What belongs to the game and not to the player's controls file.
struct Host
{
    virtual ~Host() {}
    virtual int Look() = 0;                       // the look speed of the pause menu, 10..100
    virtual void SetLook(int value) = 0;
    virtual bool Invert() = 0;
    virtual void SetInvert(bool on) = 0;
    virtual bool AimHold() = 0;                   // as the game is set
    virtual void SetNames(int style) = 0;
    virtual void Rumble() = 0;                    // a short try of the vibration
    virtual void Changed() = 0;                   // the controls: to be kept
    // Keyboard keys of the game, for the keyboard player in a running game. 0 = none here.
    virtual int Keys() { return 0; }
    virtual const char* KeyLabel(int) { return ""; }
    virtual const char* KeyText(int) { return ""; }
    // Returns the row that had this key, or -1. swap: that row gets the other key.
    virtual int KeyOwner(int, const char*) { return -1; }
    virtual void BindKey(int, const char*, bool) {}
    virtual void ResetKeys() {}
};

struct Input
{
    bool connected = false;
    Raw raw;
    unsigned taps = 0;              // pressed and let go between two frames (1 << Button)
    int up = 0, side = 0;           // arrow keys
    bool accept = false, back = false, clear = false;
    int tab = 0;
    bool click = false, moved = false;
    int wheel = 0;
    float x = 0, y = 0;             // the mouse, in the layout
    const char* key = nullptr;      // a key or mouse button by the game's name, while one is awaited
};

// Where the buttons are in the pictures (a square frame). Measured in the two files; the middle and the size of the light.
struct Spot { float x, y, r; };
inline Spot SpotOf(int button, int style)
{
    static const Spot spots[2][Button_Count] =
    {
        {{0.7444f, 0.4380f, 0.036f}, {0.8115f, 0.3736f, 0.036f}, {0.6800f, 0.3736f, 0.036f}, {0.7451f, 0.3098f, 0.036f}, {0.2555f, 0.2152f, 0.03f}, {0.7438f, 0.2152f, 0.03f},
         {0.2062f, 0.2033f, 0.03f}, {0.7911f, 0.2033f, 0.03f}, {0.2574f, 0.3716f, 0.062f}, {0.6248f, 0.5168f, 0.062f}, {0.5696f, 0.3729f, 0.024f}, {0.4309f, 0.3729f, 0.024f},
         {0.3764f, 0.4840f, 0.024f}, {0.3764f, 0.5714f, 0.024f}, {0.3330f, 0.5274f, 0.024f}, {0.4211f, 0.5274f, 0.024f}},
        {{0.7961f, 0.4341f, 0.035f}, {0.8658f, 0.3644f, 0.035f}, {0.7264f, 0.3644f, 0.035f}, {0.7961f, 0.2929f, 0.035f}, {0.2031f, 0.2126f, 0.03f}, {0.7979f, 0.2126f, 0.03f},
         {0.2031f, 0.1947f, 0.03f}, {0.7979f, 0.1947f, 0.03f}, {0.3478f, 0.4930f, 0.062f}, {0.6532f, 0.4930f, 0.062f}, {0.7229f, 0.2608f, 0.024f}, {0.2763f, 0.2608f, 0.024f},
         {0.2031f, 0.3144f, 0.027f}, {0.2031f, 0.4180f, 0.027f}, {0.1495f, 0.3644f, 0.027f}, {0.2567f, 0.3644f, 0.027f}},
    };
    return spots[style == Style_PlayStation ? 1 : 0][button];
}

inline Area ListArea() { return {14, 84, 398, 420}; }
inline Area RowArea(int line) { const Area list = ListArea(); return {list.x, list.y + line * list.h / kRows, list.w, list.h / kRows - 4}; }
inline Area TabArea(int tab, int tabs) { const float w = 772.0f / tabs; return {14 + tab * w, 46, w - 4, 30}; }

class Page
{
public:
    enum Mode { Browse, Capture, Conflict, Confirm, KeyWait, KeyConflict };

    void Open(Controls* controls, Host* host, int player, bool keyboard, float now)
    {
        *this = Page();
        m_controls = controls;
        m_host = host;
        m_player = player;
        m_keyboard = keyboard;
        m_now = now;
        m_open = true;
        m_last = ~0u;   // what is held now is no press
    }
    // Another player's controls (setup screen).
    void Show(Controls* controls, int player) { m_controls = controls; m_player = player; m_name[0] = 0; m_mode = Browse; m_message[0] = 0; m_last = ~0u; }
    void Close() { m_open = false; }
    bool IsOpen() const { return m_open; }
    bool WantsKey() const { return m_open && m_mode == KeyWait; }
    // Every press belongs to the page while it waits for one: the pause panel must not take B or START then.
    int GetMode() const { return m_mode; }
    int GetTab() const { return m_tab; }
    int Player() const { return m_player; }
    void SetName(const char* name) { snprintf(m_name, sizeof(m_name), "%s", name); }   // "" = PLAYER N
    void SetCanSwitch(bool on) { m_canSwitch = on; }
    // Setup screen: the next or previous player is asked for (-1, 0, 1).
    int TakeSwitch() { const int by = m_switch; m_switch = 0; return by; }

    int Tabs() const { return m_host && m_host->Keys() > 0 ? int(Tab_Count) : int(Tab_Keys); }
    int Rows() const
    {
        switch (m_tab)
        {
        case Tab_Foot: return Count(Foot);
        case Tab_Vehicle: return Count(Vehicle);
        case Tab_Sticks: return StickRow_Count;
        case Tab_Layouts: return Layout_Count + 1;
        default: return m_host->Keys() + 1;
        }
    }
    int Function() const { return m_tab == Tab_Foot ? m_row : m_tab == Tab_Vehicle ? First(Vehicle) + m_row : int(F_None); }

    void Update(const Input& in, float now)
    {
        if (!m_open) return;
        const float step = now - m_now > 0.1f ? 0.1f : now - m_now;
        m_now = now;
        m_connected = in.connected;
        m_raw = in.raw;
        const unsigned held = in.connected ? Held(in.raw) | in.taps : 0;
        const unsigned pressed = held & ~m_last;
        m_held = held;
        m_last = Held(in.raw);
        for (int b = 0; b < Button_Count; ++b) { float& glow = m_glow[b]; glow = held >> b & 1 ? 1.0f : SplitArt::Greater(0.0f, glow - step * 4); }

        if (m_mode == Capture) { UpdateCapture(in, held, pressed); return; }
        if (m_mode == KeyWait) { UpdateKeyWait(in, pressed); return; }

        int up = in.up, side = in.side;
        Directions(held, in.raw, up, side);
        const bool accept = in.accept || (pressed >> A & 1), back = in.back || (pressed >> B & 1) || (pressed >> Back & 1) || (pressed >> Start & 1);
        if (m_mode != Browse) { UpdateChoice(in, up, accept, back); return; }

        const int tab = in.tab + (pressed >> RB & 1 ? 1 : 0) - (pressed >> LB & 1 ? 1 : 0);
        if (tab) { SetTab((m_tab + tab + Tabs()) % Tabs()); return; }
        if (m_canSwitch && (pressed >> Y & 1)) { m_switch = 1; return; }
        if (back) { m_open = false; return; }
        if (in.wheel) Scroll(in.wheel);
        if (in.click && Click(in.x, in.y)) return;
        if (up) { m_row = (m_row + up + Rows()) % Rows(); Follow(); m_message[0] = 0; }
        else if (side) Change(side);
        else if (accept) Accept();
        else if (in.clear || (pressed >> X & 1)) Clear();
    }

    // For the test log.
    void Describe(char* text, size_t size) const
    {
        static const char* const tabs[] = {"foot", "vehicle", "sticks", "layouts", "keys"};
        static const char* const modes[] = {"browse", "capture", "conflict", "confirm", "keywait", "keyconflict"};
        char value[64] = "";
        if (m_open) RowValue(m_row, value, sizeof(value), Style_Xbox);
        snprintf(text, size, "open=%d player=%d tab=%s row=%d mode=%s choice=%d item=%s value=%s", m_open ? 1 : 0, m_player, tabs[m_tab], m_row, modes[m_mode], m_choice,
            !m_open ? "" : Function() >= 0 ? Of(Function()).id : RowLabel(m_row), value);
    }

    void Draw(Canvas& canvas, const Color& color) const;

private:
    bool m_open = false, m_keyboard = false, m_canSwitch = false, m_connected = false;
    Controls* m_controls = nullptr;
    Host* m_host = nullptr;
    int m_player = 1, m_switch = 0;
    int m_tab = Tab_Foot, m_row = 0, m_top = 0;
    int m_mode = Browse, m_choice = 0;
    float m_now = 0, m_since = 0;
    unsigned m_last = 0, m_held = 0;
    float m_glow[Button_Count] = {};
    Raw m_raw;
    int m_directions = 0;
    float m_repeatAt = 0;
    bool m_ready = false;                         // capture: everything was let go first
    int m_button = Button_None, m_gesture = Press;   // capture: the button that is down, and what was chosen
    float m_downAt = 0;
    unsigned m_ignored = 0;
    int m_other = F_None;
    char m_key[32] = {};
    char m_name[32] = {};
    char m_message[128] = {};
    float m_messageUntil = 0;

    void Say(const char* text, float seconds = 5) { snprintf(m_message, sizeof(m_message), "%s", text); m_messageUntil = m_now + seconds; }

    void Directions(unsigned held, const Raw& raw, int& up, int& side)
    {
        int now = 0;
        if (held >> Up & 1 || raw.ly > 20000) now = 1;
        else if (held >> Down & 1 || raw.ly < -20000) now = 2;
        else if (held >> Left & 1 || raw.lx < -20000) now = 3;
        else if (held >> Right & 1 || raw.lx > 20000) now = 4;
        if (m_directions < 0) { if (!now) m_directions = 0; return; }   // held since before the page opened
        bool go = false;
        if (now != m_directions) { go = now != 0; m_repeatAt = m_now + 0.4f; }
        else if (now && m_now >= m_repeatAt) { go = true; m_repeatAt = m_now + 0.09f; }
        m_directions = now;
        if (!go) return;
        if (now == 1) up = -1; else if (now == 2) up = 1; else side = now == 3 ? -1 : 1;
    }
    void SetTab(int tab) { m_tab = tab; m_row = m_top = 0; m_message[0] = 0; }
    void Follow()
    {
        if (m_row < m_top) m_top = m_row;
        if (m_row >= m_top + kRows) m_top = m_row - kRows + 1;
    }
    void Scroll(int by) { m_top = Clamp(m_top + by, 0, Rows() > kRows ? Rows() - kRows : 0); if (m_row < m_top) m_row = m_top; if (m_row >= m_top + kRows) m_row = m_top + kRows - 1; }

    bool Click(float x, float y)
    {
        for (int t = 0; t < Tabs(); ++t) if (TabArea(t, Tabs()).Has(x, y)) { SetTab(t); return true; }
        if (m_canSwitch && y < 42 && x > 560) { m_switch = x > 676 ? 1 : -1; return true; }
        for (int line = 0; line < kRows && m_top + line < Rows(); ++line)
        {
            const Area area = RowArea(line);
            if (!area.Has(x, y)) continue;
            m_row = m_top + line;
            if (m_tab == Tab_Sticks) Change(x < area.x + area.w * 0.78f ? -1 : 1);
            else Accept();
            return true;
        }
        return false;
    }

    void Accept()
    {
        if (Function() >= 0)
        {
            m_mode = Capture;
            m_ready = false;
            m_button = Button_None;
            m_since = m_now;
            m_message[0] = 0;
            if (!m_connected) { m_mode = Browse; Say("NO CONTROLLER IS ON FOR THIS PLAYER"); }
        }
        else if (m_tab == Tab_Sticks) Change(1);
        else if (m_tab == Tab_Layouts) { m_mode = Confirm; m_choice = 0; }
        else if (m_row == m_host->Keys()) { m_mode = Confirm; m_choice = 0; }
        else { m_mode = KeyWait; m_since = m_now; m_message[0] = 0; m_ready = false; }
    }
    void Clear()
    {
        const int function = Function();
        if (function < 0 || m_controls->slots[function].button < 0) return;
        m_controls->Set(function, Button_None);
        m_host->Changed();
        char text[96];
        snprintf(text, sizeof(text), "%s HAS NO BUTTON NOW", Of(function).label);
        Say(text);
    }

    void UpdateCapture(const Input& in, unsigned held, unsigned pressed)
    {
        if (in.back || (pressed >> Start & 1) || (pressed >> Back & 1) || m_now - m_since > 10 || !in.connected) { m_mode = Browse; m_last = ~0u; return; }
        if (!m_ready) { m_ready = !held; if (!m_ready) return; }
        if (m_button < 0)
        {
            for (int b = 0; b < Button_Count && m_button < 0; ++b) if (Assignable(b) && (pressed >> b & 1)) { m_button = b; m_downAt = m_now; }
            if (m_button < 0 || !(in.taps >> m_button & 1)) return;
        }
        const bool down = Held(in.raw) >> m_button & 1;
        if (down && m_now - m_downAt < 0.6f) return;
        m_gesture = down ? Hold : Press;
        m_last = ~0u;
        m_directions = -1;
        Take();
    }
    void Take()
    {
        const int function = Function();
        const Slot& own = m_controls->slots[function];
        if (own.button == m_button && own.gesture == m_gesture) { m_mode = Browse; Say("NOTHING CHANGED"); return; }
        m_other = m_controls->Find(Of(function).context, m_button, m_gesture);
        if (m_other < 0 || m_other == function) { Apply(false); return; }
        m_mode = Conflict;
        m_choice = 0;
    }
    // Crouch and prone on one button is what the standard has: a tap and a hold of the same button.
    bool CanShare() const { return m_gesture == Press && m_controls->Find(Of(Function()).context, m_button, Hold) < 0; }
    int Choices() const { return m_mode == Conflict ? CanShare() ? 4 : 3 : m_mode == KeyConflict ? 3 : 2; }
    void Apply(bool swap)
    {
        const int function = Function();
        if (swap) m_controls->Swap(function, m_button, m_gesture); else m_controls->Set(function, m_button, m_gesture);
        m_mode = Browse;
        m_host->Changed();
        const int press = m_controls->Find(Of(function).context, m_button, Press), hold = m_controls->Find(Of(function).context, m_button, Hold);
        char text[128];
        if (press >= 0 && hold >= 0) snprintf(text, sizeof(text), "%s:  TAP = %s,  HOLD = %s", Word(m_button), Of(press).label, Of(hold).label);
        else if (m_gesture == Hold) snprintf(text, sizeof(text), "%s:  HOLD %s", Of(function).label, Word(m_button));
        else snprintf(text, sizeof(text), "%s IS ON %s NOW", Of(function).label, Word(m_button));
        Say(text);
    }
    void UpdateKeyWait(const Input& in, unsigned pressed)
    {
        if (!m_ready) { m_ready = m_now - m_since > 0.15f; return; }
        if (in.back || (pressed && !in.key) || m_now - m_since > 10) { m_mode = Browse; m_last = ~0u; return; }
        if (!in.key) return;
        snprintf(m_key, sizeof(m_key), "%s", in.key);
        m_other = m_host->KeyOwner(m_row, m_key);
        if (m_other >= 0 && m_other != m_row) { m_mode = KeyConflict; m_choice = 0; return; }
        m_mode = Browse;
        m_host->BindKey(m_row, m_key, false);
    }
    void UpdateChoice(const Input& in, int up, bool accept, bool back)
    {
        const int count = Choices();
        if (up) m_choice = (m_choice + up + count) % count;
        if (in.click)
            for (int i = 0; i < count; ++i) if (ChoiceArea(i).Has(in.x, in.y)) { m_choice = i; accept = true; }
        if (back) { m_mode = Browse; return; }
        if (!accept) return;
        const int mode = m_mode, choice = m_choice;
        m_mode = Browse;
        if (choice == count - 1) return;   // CANCEL is always the last
        if (mode == Conflict)
        {
            if (choice == 2) { m_gesture = Hold; Apply(false); }
            else Apply(choice == 0);
        }
        else if (mode == KeyConflict) m_host->BindKey(m_row, m_key, choice == 0);
        else if (m_tab == Tab_Keys) { m_host->ResetKeys(); Say("ALL KEYS ARE AS THE GAME BRINGS THEM"); }
        else
        {
            if (m_row == Layout_Count) { *m_controls = Controls(); Say("ALL CONTROLS ARE STANDARD AGAIN"); }
            else
            {
                m_controls->SetLayout(m_row);
                char text[96];
                snprintf(text, sizeof(text), "LAYOUT %s IS ON", LayoutName(m_row));
                Say(text);
            }
            m_host->Changed();
        }
    }
    static Area ChoiceArea(int choice) { return {28, 214 + choice * 50.0f, 370, 42}; }

    void Change(int by)
    {
        if (m_tab != Tab_Sticks) return;
        Controls& c = *m_controls;
        auto step = [by](int value, int size, int low, int high) { return Clamp((value + (by > 0 ? size : -size)) / size * size, low, high); };
        switch (m_row)
        {
        case Row_Look: m_host->SetLook(step(m_host->Look(), 5, 10, 100)); return;
        case Row_Invert: m_host->SetInvert(!m_host->Invert()); return;
        case Row_Names: m_host->SetNames(Current() ? 0 : 1); return;
        case Row_LookX: c.lookX = step(c.lookX, 5, 25, 200); break;
        case Row_LookY: c.lookY = step(c.lookY, 5, 25, 200); break;
        case Row_LookAim: c.lookAim = step(c.lookAim, 5, 25, 200); break;
        case Row_Swap: c.swapSticks = !c.swapSticks; break;
        case Row_DeadMove: c.deadMove = Dead(c.deadMove, by); break;
        case Row_DeadLook: c.deadLook = Dead(c.deadLook, by); break;
        case Row_Sprint: c.sprintHold = !c.sprintHold; break;
        case Row_AimHold: c.aimHold = (c.aimHold < 0 ? m_host->AimHold() : c.aimHold != 0) ? 0 : 1; break;
        case Row_Vibration: c.vibration = step(c.vibration, 25, 0, 100); m_host->Changed(); m_host->Rumble(); return;
        }
        m_host->Changed();
    }
    // STANDARD, 5 %, 10 % ... 50 %
    static int Dead(int value, int by) { const int next = (value < 0 ? 0 : value) + by * 5; return next < 5 ? -1 : next > 50 ? 50 : next; }

    const char* RowLabel(int row) const
    {
        static const char* const sticks[StickRow_Count] = {"LOOK SPEED", "   LEFT / RIGHT", "   UP / DOWN", "   WHILE AIMING", "INVERT UP / DOWN", "SWAP STICKS", "DEAD ZONE: MOVE STICK", "DEAD ZONE: LOOK STICK",
            "SPRINT", "AIM", "VIBRATION", "BUTTON NAMES"};
        switch (m_tab)
        {
        case Tab_Foot: return Of(row).label;
        case Tab_Vehicle: return Of(First(Vehicle) + row).label;
        case Tab_Sticks: return sticks[row];
        case Tab_Layouts: return row < Layout_Count ? LayoutName(row) : "RESET EVERYTHING";
        default: return row < m_host->Keys() ? m_host->KeyLabel(row) : "RESET ALL KEYS";
        }
    }
    void RowValue(int row, char* text, size_t size, int style) const
    {
        const Controls& c = *m_controls;
        text[0] = 0;
        if (m_tab == Tab_Foot || m_tab == Tab_Vehicle) { SlotText(c.slots[m_tab == Tab_Vehicle ? First(Vehicle) + row : row], text, size, style); return; }
        if (m_tab == Tab_Layouts) { if (row < Layout_Count && c.HasLayout(row)) snprintf(text, size, "ON"); return; }
        if (m_tab == Tab_Keys) { if (row < m_host->Keys()) snprintf(text, size, "%s", m_host->KeyText(row)); return; }
        const char* word = nullptr;
        int number = 0;
        switch (row)
        {
        case Row_Look: snprintf(text, size, "<  %d  >", m_host->Look()); return;
        case Row_LookX: number = c.lookX; break;
        case Row_LookY: number = c.lookY; break;
        case Row_LookAim: number = c.lookAim; break;
        case Row_Invert: word = m_host->Invert() ? "ON" : "OFF"; break;
        case Row_Swap: word = c.swapSticks ? "ON" : "OFF"; break;
        case Row_DeadMove: if (c.deadMove < 0) word = "STANDARD"; else number = c.deadMove; break;
        case Row_DeadLook: if (c.deadLook < 0) word = "STANDARD"; else number = c.deadLook; break;
        case Row_Sprint: word = c.sprintHold ? "HOLD" : "PRESS ONCE"; break;
        case Row_AimHold: word = (c.aimHold < 0 ? m_host->AimHold() : c.aimHold != 0) ? "HOLD" : "PRESS ONCE"; break;
        case Row_Vibration: if (!c.vibration) word = "OFF"; else number = c.vibration; break;
        case Row_Names: word = StyleName(style); break;
        }
        if (word) snprintf(text, size, "<  %s  >", word); else snprintf(text, size, "<  %d %%  >", number);
    }
    void DrawPad(Canvas& canvas, const Color& color) const;
    void DrawList(Canvas& canvas) const;
    void DrawChoice(Canvas& canvas) const;
};

// A ring of light around a button.
inline void Ring(Canvas& canvas, float cx, float cy, float radius, float thick, const Color& c, float a)
{
    const int rows = 26;
    const float outer = radius + thick, h = 2 * outer / rows;
    for (int i = 0; i < rows; ++i)
    {
        const float v = -outer + (i + 0.5f) * h;
        const float out = sqrtf(outer * outer - v * v), in = fabsf(v) < radius ? sqrtf(radius * radius - v * v) : 0;
        if (in <= 0) canvas.Rect(cx - out * canvas.square, cy + v - h * 0.5f, 2 * out * canvas.square, h, c, a);
        else
        {
            canvas.Rect(cx - out * canvas.square, cy + v - h * 0.5f, (out - in) * canvas.square, h, c, a);
            canvas.Rect(cx + in * canvas.square, cy + v - h * 0.5f, (out - in) * canvas.square, h, c, a);
        }
    }
}

inline void Page::DrawPad(Canvas& canvas, const Color& color) const
{
    const int style = Current();
    const Color white = {1, 1, 1}, soft = {0.72f, 0.77f, 0.74f}, lit = {1.0f, 0.80f, 0.25f};
    const float cx = 604, cy = 284, size = SplitArt::Lesser(354 / canvas.square, 450.0f), wide = size * canvas.square;
    const float left = cx - wide * 0.5f, top = cy - size * 0.5f;
    // A lighter ground, so that a black controller stands out too.
    SplitArt::CutPanel(canvas, {424, 84, 362, 420}, 18, {0.13f, 0.155f, 0.15f}, 1);
    if (!canvas.Picture(style, left, top, wide, size)) SplitArt::PadIcon(canvas, cx, cy, size * 0.62f, color, 1, 0);

    // What is chosen in the list, also a waiting press.
    unsigned chosen = 0;
    const int function = Function();
    if (m_mode == Capture || m_mode == Conflict) { if (m_button >= 0) chosen = 1u << m_button; }
    else if (function >= 0 && m_controls->slots[function].button >= 0) chosen = 1u << m_controls->slots[function].button;
    else if (m_tab == Tab_Sticks) chosen = m_row == Row_DeadMove ? 1u << (m_controls->swapSticks ? R3 : L3) : m_row == Row_DeadLook || (m_row >= Row_Look && m_row <= Row_Invert) ? 1u << (m_controls->swapSticks ? L3 : R3) : m_row == Row_Swap ? 1u << L3 | 1u << R3 : 0;
    const float pulse = 0.5f + 0.5f * sinf(m_now * 6);
    for (int b = 0; b < Button_Count; ++b)
    {
        const bool on = chosen >> b & 1;
        const float glow = m_glow[b];
        const Spot spot = SpotOf(b, style);
        const float x = left + spot.x * wide, y = top + spot.y * size, r = spot.r * size;
        if (b >= LB && b <= RT)
        {
            // Hardly seen from the front: plates above the controller, the trigger over the bumper.
            const bool trigger = b >= LT, onLeft = b == LB || b == LT;
            const float h = 21, w = 58 * canvas.square, px = cx + (onLeft ? -1 : 1) * wide * 0.30f - w * 0.5f, py = top + size * 0.175f - (trigger ? 46 : 23);
            const Color ground = on ? SplitArt::Mix(lit, white, 0.3f * pulse) : SplitArt::Mix({0.16f, 0.19f, 0.18f}, white, glow);
            canvas.Rect(px, py, w, h, ground, 1);
            if (b >= LT && !on)
            {
                const float way = (b == LT ? m_raw.lt : m_raw.rt) / 255.0f;
                canvas.Rect(px, py + h - 3, w * way, 3, lit, 1);
            }
            canvas.Label(px + w * 0.5f, py + 1, Word(b, style), Fit(Word(b, style), 18, w - 4, canvas.square), on || glow > 0.5f ? Color{0.05f, 0.05f, 0.05f} : white, 1, true);
            continue;
        }
        if (glow > 0) SplitArt::Disc(canvas, x, y, r, white, 0.65f * glow, 16);
        if (on)
        {
            SplitArt::Disc(canvas, x, y, r, lit, 0.30f + 0.25f * pulse, 16);
            Ring(canvas, x, y, r, 2.6f + 1.4f * pulse, lit, 1);
        }
    }
    // The sticks as they are held.
    for (int s = 0; s < 2; ++s)
    {
        const float x = (s ? m_raw.rx : m_raw.lx) / 32767.0f, y = (s ? m_raw.ry : m_raw.ly) / 32767.0f;
        const Spot spot = SpotOf(s ? R3 : L3, style);
        const float r = spot.r * size, sx = left + spot.x * wide, sy = top + spot.y * size;
        const int dead = (s != 0) != m_controls->swapSticks ? m_controls->deadLook : m_controls->deadMove;
        if (m_tab == Tab_Sticks && (m_row == Row_DeadMove || m_row == Row_DeadLook) && dead > 0) SplitArt::Disc(canvas, sx, sy, r * dead / 100, {1, 0.35f, 0.25f}, 0.7f, 12);
        if (x * x + y * y < 0.01f && m_tab != Tab_Sticks) continue;
        SplitArt::Disc(canvas, sx + x * r * canvas.square, sy - y * r, 5, {0, 0, 0}, 1, 8);
        SplitArt::Disc(canvas, sx + x * r * canvas.square, sy - y * r, 3.8f, SplitArt::kAccent, 1, 8);
    }

    // What the button does: the one that is pressed, else the chosen one.
    int shown = Button_None;
    for (int b = 0; b < Button_Count; ++b) if (m_glow[b] >= 1) shown = b;
    for (int b = 0; b < Button_Count && shown < 0; ++b) if (chosen >> b & 1) shown = b;
    if (m_tab > Tab_Vehicle || shown < 0) return;
    const float at = SplitArt::Lesser(top + size * 0.86f, 436.0f);
    auto line = [&canvas, cx](float y, const char* text, float height, const Color& c) { canvas.Label(cx, y, text, Fit(text, height, 372, canvas.square), c, 1, true); };
    line(at, Word(shown, style), 24, lit);
    if (shown == Start || shown == Back) { line(at + 27, shown == Back ? "PAUSE MENU, HELD: OBJECTIVES" : "MAP. CAN'T BE CHANGED", 18, soft); return; }
    const int context = m_tab == Tab_Vehicle ? Vehicle : Foot;
    const int press = m_controls->Find(context, shown, Press), hold = m_controls->Find(context, shown, Hold);
    char text[96];
    snprintf(text, sizeof(text), "%s%s", hold >= 0 ? "TAP:  " : "", press >= 0 ? Of(press).label : hold >= 0 ? "NOTHING" : "FREE");
    line(at + 26, text, 18, press >= 0 ? white : soft);
    if (hold < 0) return;
    snprintf(text, sizeof(text), "HOLD:  %s", Of(hold).label);
    line(at + 46, text, 18, white);
}

inline void Page::DrawList(Canvas& canvas) const
{
    const Color white = {1, 1, 1}, soft = {0.72f, 0.77f, 0.74f}, none = {1, 0.55f, 0.42f}, &accent = SplitArt::kAccent;
    // One size for all rows: that of the longest.
    float size = 20;
    for (int row = 0; row < Rows(); ++row)
    {
        char value[64];
        RowValue(row, value, sizeof(value), Current());
        const size_t letters = strlen(RowLabel(row)) + strlen(value) + (value[0] ? 2 : 0);
        const float needs = letters * size * 0.5f * canvas.square, has = ListArea().w - 22 * canvas.square - 8;
        if (needs > has) size *= has / needs;
    }
    for (int line = 0; line < kRows && m_top + line < Rows(); ++line)
    {
        const int row = m_top + line;
        const Area area = RowArea(line);
        const bool selected = row == m_row;
        canvas.Rect(area.x, area.y, area.w, area.h, selected ? SplitArt::Mix({0, 0, 0}, accent, 0.35f) : Color{0.08f, 0.1f, 0.1f}, 0.92f);
        if (selected) canvas.Rect(area.x, area.y, 4 * canvas.square, area.h, accent, 1);
        char value[64];
        RowValue(row, value, sizeof(value), Current());
        const float y = area.y + (area.h - size * 1.15f) * 0.5f;
        canvas.Label(area.x + 12 * canvas.square, y, RowLabel(row), size, white, 1, false);
        const bool empty = !strcmp(value, "NONE");
        // Actions the game has no button for start without one: only a missing standard one stands out.
        const int function = m_tab == Tab_Vehicle ? First(Vehicle) + row : row;
        const bool missing = empty && m_tab <= Tab_Vehicle && Of(function).kind == Kind_Pad;
        canvas.Label(area.x + area.w - 10 * canvas.square - SplitArt::TextWidth(value, size, canvas.square), y, value, size, missing ? none : empty ? Color{0.45f, 0.5f, 0.48f} : m_tab == Tab_Sticks ? white : Color{1.0f, 0.86f, 0.45f}, 1, false);
    }
    if (Rows() > kRows)
    {
        const Area list = ListArea();
        const float h = list.h - 4;
        canvas.Rect(list.x + list.w + 3, list.y, 3, h, {0.2f, 0.23f, 0.22f}, 1);
        canvas.Rect(list.x + list.w + 3, list.y + h * m_top / Rows(), 3, h * kRows / Rows(), soft, 1);
    }
}

inline void Page::DrawChoice(Canvas& canvas) const
{
    const Color white = {1, 1, 1}, soft = {0.72f, 0.77f, 0.74f}, lit = {1.0f, 0.80f, 0.25f};
    const Area list = ListArea();
    canvas.Rect(list.x, list.y, list.w + 8, list.h, {0.02f, 0.03f, 0.03f}, 0.95f);
    canvas.Rect(list.x, list.y, list.w + 8, 2, lit, 1);
    const float cx = list.x + list.w * 0.5f;
    auto line = [&canvas, cx](float y, const char* text, float size, const Color& c) { canvas.Label(cx, y, text, Fit(text, size, 380, canvas.square), c, 1, true); };
    char text[4][96] = {};
    if (m_mode == Capture)
    {
        line(190, Of(Function()).label, 28, lit);
        if (m_button < 0)
        {
            line(236, "PRESS THE NEW BUTTON", 24, white);
            line(276, "KEEP IT HELD TO USE THE BUTTON'S HOLD", 18, soft);
            line(330, "ONE BUTTON CAN DO TWO THINGS: TAP AND HOLD", 17, soft);
        }
        else
        {
            const float way = SplitArt::Lesser(1.0f, (m_now - m_downAt) / 0.6f);
            line(236, Word(m_button), 28, white);
            canvas.Rect(cx - 110, 284, 220, 8, {0.2f, 0.23f, 0.22f}, 1);
            canvas.Rect(cx - 110, 284, 220 * way, 8, lit, 1);
            line(300, "LET GO = PRESS       KEEP HOLDING = HOLD", 17, soft);
        }
        line(440, Hint(m_keyboard ? "{BACK} OR ESC  CANCEL" : "{BACK}  CANCEL"), 18, soft);
        return;
    }
    if (m_mode == KeyWait)
    {
        line(190, m_host->KeyLabel(m_row), 28, lit);
        line(236, "PRESS THE NEW KEY OR MOUSE BUTTON", 22, white);
        line(440, "ESC  CANCEL", 18, soft);
        return;
    }
    if (m_mode == Conflict)
    {
        const Info& own = Of(Function());
        const Info& other = Of(m_other);
        char slot[32], before[32], title[96];
        Slot wanted; wanted.button = static_cast<signed char>(m_button); wanted.gesture = static_cast<signed char>(m_gesture);
        SlotText(wanted, slot, sizeof(slot));
        SlotText(m_controls->slots[Function()], before, sizeof(before));
        snprintf(title, sizeof(title), "%s IS ALREADY USED", slot);
        line(112, title, 24, lit);
        snprintf(title, sizeof(title), "IT DOES:  %s", other.label);
        line(146, title, 19, white);
        snprintf(title, sizeof(title), "YOU WANT:  %s", own.label);
        line(170, title, 19, white);
        const bool free = m_controls->slots[Function()].button < 0;
        if (free) snprintf(text[0], sizeof(text[0]), "SWAP:  %s GETS NO BUTTON", other.label);
        else snprintf(text[0], sizeof(text[0]), "SWAP:  %s GOES TO %s", other.label, before);
        snprintf(text[1], sizeof(text[1]), "REPLACE:  %s GETS NO BUTTON", other.label);
        if (CanShare()) snprintf(text[2], sizeof(text[2]), "BOTH:  HOLD %s FOR %s", Word(m_button), own.label);
    }
    else if (m_mode == KeyConflict)
    {
        char title[96];
        line(112, "THIS KEY IS ALREADY USED", 24, lit);
        snprintf(title, sizeof(title), "IT DOES:  %s", m_host->KeyLabel(m_other));
        line(146, title, 19, white);
        snprintf(text[0], sizeof(text[0]), "SWAP THE TWO KEYS");
        snprintf(text[1], sizeof(text[1]), "USE IT FOR BOTH");
    }
    else
    {
        const bool all = m_tab == Tab_Keys || m_row == Layout_Count;
        line(112, RowLabel(m_row), 26, lit);
        line(150, m_tab == Tab_Keys ? "YOUR OWN KEYS ARE LOST" : all ? "BUTTONS, STICKS AND LOOK SETTINGS" : m_row == Layout_Drive ? "ONLY FOR VEHICLES, ON FOOT NOTHING CHANGES" : "YOUR OWN BUTTONS ARE REPLACED", 18, soft);
        snprintf(text[0], sizeof(text[0]), "%s", all ? "RESET" : "USE THIS LAYOUT");
    }
    const int count = Choices();
    snprintf(text[count - 1], sizeof(text[0]), "CANCEL");
    for (int i = 0; i < count; ++i)
    {
        const Area area = ChoiceArea(i);
        const bool selected = i == m_choice;
        canvas.Rect(area.x, area.y, area.w, area.h, selected ? SplitArt::Mix({0, 0, 0}, SplitArt::kAccent, 0.45f) : Color{0.1f, 0.12f, 0.12f}, 1);
        if (selected) canvas.Rect(area.x, area.y, 4 * canvas.square, area.h, SplitArt::kAccent, 1);
        const float size = Fit(text[i], 19, area.w - 24, canvas.square);
        canvas.Label(area.CenterX(), area.y + (area.h - size * 1.15f) * 0.5f, text[i], size, white, 1, true);
    }
}

inline void Page::Draw(Canvas& canvas, const Color& color) const
{
    const Color white = {1, 1, 1}, soft = {0.72f, 0.77f, 0.74f}, &accent = SplitArt::kAccent;
    canvas.Rect(0, 0, 800, 600, {0.02f, 0.03f, 0.03f}, 0.94f);
    canvas.Rect(0, 0, 800, 3, color, 1);
    char title[48];
    if (m_name[0]) snprintf(title, sizeof(title), "%s", m_name); else snprintf(title, sizeof(title), "PLAYER %d", m_player);
    canvas.Label(14 + 4 * canvas.square, 8, title, Fit(title, 28, 290, canvas.square), color, 1, false);
    canvas.Label(400, 8, "CONTROLS", 28, accent, 1, true);
    if (m_canSwitch)
    {
        const Hint text("{Y}  NEXT PLAYER");
        const float size = Fit(text, 18, 200, canvas.square);
        canvas.Label(784 - SplitArt::TextWidth(text, size, canvas.square), 14, text, size, soft, 1, false);
    }
    static const char* const names[Tab_Count] = {"ON FOOT", "VEHICLES", "STICKS & LOOK", "LAYOUTS", "KEYBOARD"};
    for (int t = 0; t < Tabs(); ++t)
    {
        const Area area = TabArea(t, Tabs());
        const bool selected = t == m_tab;
        canvas.Rect(area.x, area.y, area.w, area.h, selected ? SplitArt::Mix({0, 0, 0}, accent, 0.45f) : Color{0.1f, 0.12f, 0.12f}, 1);
        canvas.Rect(area.x, area.y + area.h - 3, area.w, 3, accent, selected ? 1.0f : 0.25f);
        const float size = Fit(names[t], 19, area.w - 10, canvas.square);
        canvas.Label(area.CenterX(), area.y + (area.h - 3 - size * 1.15f) * 0.5f, names[t], size, selected ? white : soft, 1, true);
    }
    DrawPad(canvas, color);
    if (m_mode == Browse) DrawList(canvas); else DrawChoice(canvas);

    auto line = [&canvas](float y, const char* text, float size, const Color& c) { canvas.Label(400, y, text, Fit(text, size, 772, canvas.square), c, 1, true); };
    // What the row is about, or what just happened.
    const char* help = "";
    if (m_message[0] && m_now < m_messageUntil) line(516, m_message, 21, {1.0f, 0.86f, 0.45f});
    else
    {
        const int function = Function();
        if (function == F_Use) help = "ALSO GRABS, OPENS DOORS, GETS INTO VEHICLES AND REVIVES. IT RELOADS ONLY WHILE RELOAD ONLY HAS NO BUTTON";
        else if (function == F_Fire) help = "ALSO BRINGS YOU BACK AFTER YOU DIED";
        else if (function == F_Aim) help = "ALSO PUTS DOWN WHAT YOU CARRY";
        else if (function == F_VUp || function == F_VDown) help = "THE VTOL RISES AND SINKS WITH THESE";
        else if (function == F_VGas || function == F_VReverse) help = "THE LEFT STICK DRIVES TOO, AND ALWAYS STEERS";
        else if (m_tab == Tab_Sticks)
        {
            if (m_row >= Row_LookX && m_row <= Row_LookAim) help = "IN PERCENT OF YOUR LOOK SPEED";
            else if (m_row == Row_DeadMove || m_row == Row_DeadLook) help = "HOW FAR THE STICK MOVES BEFORE IT COUNTS. MORE HELPS AGAINST DRIFTING";
            else if (m_row == Row_Swap) help = "THE RIGHT STICK WALKS, THE LEFT ONE LOOKS";
            else if (m_row == Row_Names) help = "THE CONTROLLER IN THE PICTURE AND ALL BUTTON NAMES";
        }
        else if (m_tab == Tab_Layouts) help = "A LAYOUT IS A START: CHANGE ANY BUTTON AFTERWARDS";
        else if (m_tab == Tab_Keys) help = "THE GAME'S OWN KEY SETTINGS, FOR THIS PLAYER ONLY";
        if (help[0]) line(518, help, 17, soft);
    }
    const bool buttons = m_tab <= Tab_Vehicle;
    if (m_mode == Browse && (m_connected || !m_keyboard))
        line(546, Hint(buttons ? "{A}  CHANGE     {X}  NO BUTTON     {LB} / {RB}  PAGE     {B}  BACK" : m_tab == Tab_Sticks ? "LEFT / RIGHT  CHANGE     {LB} / {RB}  PAGE     {B}  BACK" : "{A}  SELECT     {LB} / {RB}  PAGE     {B}  BACK"), 19, soft);
    else if (m_mode > Capture && m_mode != KeyWait && (m_connected || !m_keyboard)) line(546, Hint("{A}  SELECT     {B}  CANCEL"), 19, soft);
    if (m_keyboard) line(571, buttons ? "ENTER  CHANGE     DEL  NO BUTTON     TAB  PAGE     ESC  BACK     OR CLICK" : "ARROWS, ENTER     TAB  PAGE     ESC  BACK     OR CLICK", 17, soft);
}
}
