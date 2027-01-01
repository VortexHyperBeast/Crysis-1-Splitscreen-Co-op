#pragma once

#include <cmath>
#include <cstdio>
#include <cstring>
#include "SplitButtons.h"

// Drawing and geometry of the split-screen menus: the controller icon, the main menu's
// SPLITSCREEN CO-OP button and the page of the pause menu where pads are dragged between views.
// Only rectangles and text in the 800x600 layout, and no engine types, so it can be drawn
// (and looked at) outside the game too.
namespace SplitArt
{
// Not std::min/max: windows.h may have made macros of the names.
inline float Lesser(float a, float b) { return a < b ? a : b; }
inline float Greater(float a, float b) { return a > b ? a : b; }

struct Color { float r, g, b; };
const Color kAccent = {0.62f, 0.86f, 0.48f};   // nanosuit HUD green
const Color kPlayers[4] = {{1.00f, 0.58f, 0.15f}, {0.30f, 0.62f, 1.00f}, {0.42f, 0.88f, 0.35f}, {1.00f, 0.42f, 0.72f}};

struct Canvas
{
    // Layout units across for one unit down that look equally long on this window.
    float square = 1;
    virtual ~Canvas() {}
    virtual void Rect(float x, float y, float w, float h, const Color& c, float a) = 0;
    virtual void Label(float x, float y, const char* text, float size, const Color& c, float a, bool center) = 0;
    // Text of the chat: Latin letters beyond ASCII too, one byte each (ISO 8859-1).
    virtual void Latin(float x, float y, const char* text, float size, const Color& c, float a) { Label(x, y, text, size, c, a, false); }
    // The picture of a controller (SplitButtons::Style) in a square frame, 2 = a view of the game for the page CHAT; false = there is none.
    virtual bool Picture(int, float, float, float, float) { return false; }
};

// About how wide a text is; the game's font gives every letter the same width.
inline float TextWidth(const char* text, float size, float square) { return strlen(text) * size * 0.5f * square; }

// The size at which a text fits: tall narrow windows have wide letters in this layout.
inline float Fit(const char* text, float size, float width, float square)
{
    const float needs = TextWidth(text, size, square);
    return needs > width ? size * width / needs : size;
}

// Of a setting drawn as "<  value  >" from left on: the middle between its arrows. A click left of it means "<".
inline float ArrowMiddle(const char* text, float left, float size, float square)
{
    const char* from = strchr(text, '<');
    const char* to = strrchr(text, '>');
    if (!from || !to) return left;
    return left + ((from - text) + (to - text) + 1) * 0.5f * size * 0.5f * square;
}

struct Area
{
    float x = 0, y = 0, w = 0, h = 0;
    bool Has(float px, float py) const { return w > 0 && px >= x && px <= x + w && py >= y && py <= y + h; }
    float CenterX() const { return x + w * 0.5f; }
    float CenterY() const { return y + h * 0.5f; }
};

inline Color Mix(const Color& a, const Color& b, float t) { return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t}; }

inline void Disc(Canvas& canvas, float cx, float cy, float radius, const Color& c, float a, int rows = 10)
{
    for (int i = 0; i < rows; ++i)
    {
        const float v = (i + 0.5f) / rows * 2 - 1;
        const float half = sqrtf(1 - v * v) * radius;
        canvas.Rect(cx - half * canvas.square, cy - radius + i * 2 * radius / rows, half * 2 * canvas.square, 2 * radius / rows, c, a);
    }
}

// A game controller, h units high (about 1.45 times as wide), with its number between the sticks.
inline void PadIcon(Canvas& canvas, float cx, float cy, float h, const Color& c, float a, int number)
{
    const float half = h * 0.725f, top = cy - h * 0.5f;
    const int rows = 36;
    const Color body = Mix(c, {0.05f, 0.06f, 0.06f}, 0.35f);
    for (int i = 0; i < rows; ++i)
    {
        const float v = (i + 0.5f) / rows;
        // Outline: bumpers, a rounded body, then the two grips.
        float out = 0, in = 0;
        if (v < 0.10f) { out = 0.60f + v * 0.8f; in = 0.24f; }
        else if (v < 0.28f) out = 0.70f + 0.16f * sinf((v - 0.10f) / 0.18f * 1.5708f);
        else if (v < 0.80f) out = 0.86f + 0.14f * (v - 0.28f) / 0.52f;
        else { const float t = (v - 0.80f) / 0.20f; out = 0.72f + 0.28f * sqrtf(Greater(0.0f, 1 - t * t)); }
        if (v > 0.62f) in = 0.30f + 0.34f * sqrtf((v - 0.62f) / 0.38f);
        if (in >= out) continue;
        const float y = top + i * h / rows, rowH = h / rows;
        const float x0 = in * half * canvas.square, x1 = out * half * canvas.square;
        const Color& shade = v < 0.10f ? c : body;
        if (in <= 0) canvas.Rect(cx - x1, y, x1 * 2, rowH, shade, a);
        else
        {
            canvas.Rect(cx - x1, y, x1 - x0, rowH, shade, a);
            canvas.Rect(cx + x0, y, x1 - x0, rowH, shade, a);
        }
    }
    const Color dark = {0.03f, 0.04f, 0.04f}, light = {0.95f, 0.97f, 0.95f};
    const float u = half * canvas.square;
    Disc(canvas, cx - 0.56f * u, cy - h * 0.12f, h * 0.115f, dark, a);
    Disc(canvas, cx - 0.56f * u, cy - h * 0.12f, h * 0.065f, Mix(c, light, 0.4f), a, 6);
    // D-pad and right stick, lower and further in.
    canvas.Rect(cx - 0.32f * u - h * 0.09f * canvas.square, cy + h * 0.065f, h * 0.18f * canvas.square, h * 0.06f, dark, a);
    canvas.Rect(cx - 0.32f * u - h * 0.03f * canvas.square, cy + h * 0.005f, h * 0.06f * canvas.square, h * 0.18f, dark, a);
    Disc(canvas, cx + 0.32f * u, cy + h * 0.095f, h * 0.085f, dark, a, 8);
    // A B X Y.
    const float bx = cx + 0.58f * u, by = cy - h * 0.12f, bo = h * 0.085f, br = h * 0.04f;
    Disc(canvas, bx, by + bo, br, {0.45f, 0.95f, 0.40f}, a, 5);
    Disc(canvas, bx + bo * canvas.square, by, br, {1.0f, 0.35f, 0.30f}, a, 5);
    Disc(canvas, bx - bo * canvas.square, by, br, {0.40f, 0.65f, 1.0f}, a, 5);
    Disc(canvas, bx, by - bo, br, {1.0f, 0.85f, 0.30f}, a, 5);
    if (number > 0)
    {
        char text[12];
        snprintf(text, sizeof(text), "%d", number);
        canvas.Label(cx, cy - h * 0.36f, text, h * 0.34f, light, a, true);
    }
}

// A pointer moved with a pad: an arrow in the player's colour, its tip at x, y.
inline void Pointer(Canvas& canvas, float x, float y, const Color& c, float a)
{
    const int rows = 20;
    const float h = 24;
    auto arrow = [&](float grow, const Color& color)
    {
        for (int i = 0; i < rows; ++i)
        {
            const float v = (i + 0.5f) / rows, across = v < 0.72f ? v * 0.72f : (1 - v) * 1.85f;
            canvas.Rect(x - grow * canvas.square, y + i * h / rows - grow, (across * h + 2 * grow) * canvas.square, h / rows + 2 * grow, color, a);
        }
    };
    arrow(1.8f, {0, 0, 0});
    arrow(0, c);
}

// A button's symbol (SplitButtons::Symbol_...) in a text: its cell begins at x, the text is size high.
inline void Symbol(Canvas& canvas, char symbol, float x, float y, float size, const Color& c, float a)
{
    using namespace SplitButtons;
    const float s = canvas.square, r = size * 0.36f, cx = x + size * 0.25f * s, cy = y + size * 0.52f, line = Greater(size * 0.085f, 0.9f);
    const int rows = 14;
    const float high = 2 * r / rows;
    // One row of an outline: from out left and right of the middle inwards.
    auto sides = [&](float top, float out, float thick)
    {
        if (thick >= out) { canvas.Rect(cx - out * s, top, 2 * out * s, high, c, a); return; }
        canvas.Rect(cx - out * s, top, thick * s, high, c, a);
        canvas.Rect(cx + (out - thick) * s, top, thick * s, high, c, a);
    };
    for (int i = 0; i < rows; ++i)
    {
        const float v = (i + 0.5f) / rows * 2 - 1, top = cy - r + i * high;   // -1 at the top, 1 at the bottom
        if (symbol == Symbol_Cross)
        {
            const float out = fabsf(v) * r * 0.86f + line * 0.7f;
            sides(top, out, Lesser(line * 1.4f, out));
        }
        else if (symbol == Symbol_Circle)
        {
            const float out = sqrtf(1 - v * v) * r, inner = r - line, in = fabsf(v) * r < inner ? sqrtf(inner * inner - v * v * r * r) : 0;
            sides(top, out, out - in);
        }
        else if (symbol == Symbol_Square) sides(top, r * 0.86f, i == 0 || i == rows - 1 ? r : line);
        else
        {
            const float out = (v + 1) * 0.5f * r + line * 0.6f;
            sides(top, out, i == rows - 1 ? out : Lesser(line * 1.25f, out));
        }
    }
}

// A panel with one cut corner, like the game's own menu buttons.
inline void CutPanel(Canvas& canvas, const Area& area, float cut, const Color& c, float a)
{
    canvas.Rect(area.x, area.y, area.w, area.h - cut, c, a);
    const int rows = 14;
    for (int i = 0; i < rows; ++i)
    {
        const float in = cut * (i + 0.5f) / rows * canvas.square;
        canvas.Rect(area.x + in, area.y + area.h - cut + i * cut / rows, area.w - in, cut / rows, c, a);
    }
}

inline Area MainButtonArea() { return {452, 200, 310, 190}; }

// The main menu's button; also shown over the keyboard player's pause menu. hover 0..1.
inline void MainButton(Canvas& canvas, float hover, float time, bool inGame)
{
    const Area b = MainButtonArea();
    const float pulse = 0.5f + 0.5f * sinf(time * 2.2f);
    const Color orange = {1.0f, 0.72f, 0.20f};
    const Color edge = Mix(kAccent, orange, hover);
    // Glow around it.
    for (int i = 4; i >= 1; --i)
    {
        const float g = i * 2.5f;
        CutPanel(canvas, {b.x - g * canvas.square, b.y - g, b.w + 2 * g * canvas.square, b.h + 2 * g}, 26, edge, (0.025f + 0.03f * hover) * (0.6f + 0.4f * pulse));
    }
    CutPanel(canvas, b, 26, edge, 0.75f);
    const Area in = {b.x + 1.5f * canvas.square, b.y + 1.5f, b.w - 3 * canvas.square, b.h - 3};
    CutPanel(canvas, in, 25, {0.03f, 0.055f, 0.035f}, 1);
    for (int i = 0; i < 12; ++i)
        canvas.Rect(in.x, in.y + i * 7, in.w, 7, Mix(kAccent, orange, hover), (0.16f + 0.10f * hover) * (1 - i / 12.0f));
    canvas.Rect(in.x, in.y, in.w, 4, edge, 1);
    // A light that runs down now and then.
    const float sweep = fmodf(time * 0.35f, 1.6f);
    if (sweep < 1) canvas.Rect(in.x, in.y + 4 + sweep * (in.h - 36), in.w, 1.5f, edge, 0.35f * (1 - sweep));

    canvas.Label(b.CenterX(), b.y + 11, "SPLITSCREEN CO-OP", Fit("SPLITSCREEN CO-OP", 28, b.w - 24, canvas.square), hover > 0.5f ? Color{1, 0.93f, 0.75f} : Color{0.86f, 1.0f, 0.78f}, 1, true);

    // A monitor in four views, each with its controller.
    const float mh = 92, mw = mh * 16 / 9 * canvas.square, mx = b.CenterX() - mw * 0.5f, my = b.y + 48;
    canvas.Rect(mx - 3 * canvas.square, my - 3, mw + 6 * canvas.square, mh + 6, {0.32f, 0.36f, 0.34f}, 1);
    for (int p = 0; p < 4; ++p)
    {
        const float x = mx + (p % 2) * mw * 0.5f, y = my + (p / 2) * mh * 0.5f;
        const float beat = 0.5f + 0.5f * sinf(time * 1.6f - p * 1.2f);
        canvas.Rect(x + canvas.square, y + 1, mw * 0.5f - 2 * canvas.square, mh * 0.5f - 2, Mix({0, 0, 0}, kPlayers[p], 0.22f + 0.14f * beat), 1);
        canvas.Rect(x + canvas.square, y + 1, mw * 0.5f - 2 * canvas.square, 2, kPlayers[p], 1);
        PadIcon(canvas, x + mw * 0.25f, y + mh * 0.26f, 26, kPlayers[p], 1, 0);
    }
    canvas.Rect(b.CenterX() - 16 * canvas.square, my + mh + 3, 32 * canvas.square, 4, {0.32f, 0.36f, 0.34f}, 1);
    const char* what = inGame ? "WHO PLAYS WHICH VIEW" : "1 - 4 PLAYERS ON THIS PC";
    const SplitButtons::Hint how(inGame ? "CLICK  OR  F2" : "CLICK,  F2  OR  {BACK} + {START}");
    canvas.Label(b.CenterX(), b.y + 150, what, Fit(what, 17, b.w - 24, canvas.square), {0.92f, 0.95f, 0.92f}, 1, true);
    canvas.Label(b.CenterX(), b.y + 169, how, Fit(how, 14, b.w - 60, canvas.square), edge, 0.75f + 0.25f * pulse, true);
}

// The page of the pause menu: the monitor with every player's view, and the free pads below it.
struct TeamView
{
    struct Player { bool in = false; const char* name = nullptr; int pad = -1; float x = 0, y = 0, w = 0, h = 0; } players[4];   // views in desktop pixels
    int keyboard = 0;             // the keyboard player, 1-based
    int self = 0;                 // whose window this is, 1-based
    unsigned connected = 0;       // pads that are on, one bit each
    int focus = -1;               // 0-3 a view, 4-7 a free pad (pad players; -1 with the mouse)
    int held = -1;                // the pad being moved
    float heldX = 0, heldY = 0;   // where it is, in the layout
    bool mouse = false;
    const char* layout = nullptr; // name of the two-player layout, if it can be changed here
    const char* message = nullptr;
    bool problem = false;
    float time = 0;

    int Count() const { int n = 0; for (const Player& p : players) n += p.in ? 1 : 0; return n; }
    int Holder(int pad) const { for (int p = 0; p < 4; ++p) if (players[p].in && players[p].pad == pad) return p; return -1; }
    bool Free(int pad) const { return pad >= 0 && pad < 4 && ((connected >> pad) & 1) && Holder(pad) < 0; }
};

inline Area MonitorArea(const TeamView& view, float square)
{
    float left = 1e9f, top = 1e9f, right = -1e9f, bottom = -1e9f;
    for (const TeamView::Player& p : view.players)
        if (p.in && p.w > 0) { left = Lesser(left, p.x); top = Lesser(top, p.y); right = Greater(right, p.x + p.w); bottom = Greater(bottom, p.y + p.h); }
    const float aspect = right > left && bottom > top ? (right - left) / (bottom - top) : 16.0f / 9;
    float h = 292, w = h * aspect * square;
    if (w > 740) { h *= 740 / w; w = 740; }
    return {400 - w * 0.5f, 100 + (292 - h) * 0.5f, w, h};
}

// Focus items: 0-3 = the views, 4-7 = the free pads. No width = not there.
inline Area ItemArea(const TeamView& view, float square, int item)
{
    if (item < 0 || item > 7) return {};
    if (item >= 4)
    {
        if (!view.Free(item - 4)) return {};
        int index = 0, count = 0;
        for (int i = 0; i < 4; ++i) if (view.Free(i)) { if (i < item - 4) ++index; ++count; }
        const float w = Lesser(120.0f * square, 180.0f), step = w + 12 * square;
        return {400 - (count * step - 12 * square) * 0.5f + index * step, 420, w, 62};
    }
    const TeamView::Player& p = view.players[item];
    if (!p.in || p.w <= 0) return {};
    float left = 1e9f, top = 1e9f, right = -1e9f, bottom = -1e9f;
    for (const TeamView::Player& o : view.players)
        if (o.in && o.w > 0) { left = Lesser(left, o.x); top = Lesser(top, o.y); right = Greater(right, o.x + o.w); bottom = Greater(bottom, o.y + o.h); }
    const Area m = MonitorArea(view, square);
    const float sx = m.w / (right - left), sy = m.h / (bottom - top);
    return {m.x + (p.x - left) * sx, m.y + (p.y - top) * sy, p.w * sx, p.h * sy};
}

inline int ItemAt(const TeamView& view, float square, float x, float y)
{
    for (int i = 0; i < 8; ++i) if (ItemArea(view, square, i).Has(x, y)) return i;
    return -1;
}

// The pad that lies on an item, or -1.
inline int PadOn(const TeamView& view, int item)
{
    if (item >= 4) return view.Free(item - 4) ? item - 4 : -1;
    return item >= 0 && view.players[item].in ? view.players[item].pad : -1;
}

// The item next to this one in a direction (dx, dy = -1, 0, 1), or the same one.
inline int NextItem(const TeamView& view, float square, int item, int dx, int dy, bool viewsOnly)
{
    const Area from = ItemArea(view, square, item);
    int best = item;
    float bestScore = 1e9f;
    for (int i = 0; i < (viewsOnly ? 4 : 8); ++i)
    {
        const Area to = ItemArea(view, square, i);
        if (i == item || to.w <= 0) continue;
        const float x = (to.CenterX() - from.CenterX()) / square, y = to.CenterY() - from.CenterY();
        const float along = x * dx + y * dy, across = fabsf(x * dy) + fabsf(y * dx);
        if (along < 8) continue;
        const float score = along + across * 2;
        if (score < bestScore) { bestScore = score; best = i; }
    }
    return best;
}

// What dropping the held pad there would do.
inline bool DropText(const TeamView& view, int target, char* text, size_t size)
{
    const int from = view.Holder(view.held), other = view.players[target].pad;
    if (from == target) { snprintf(text, size, "PLAYER %d KEEPS PAD %d", target + 1, view.held + 1); return true; }
    if (from >= 0 && other < 0 && view.keyboard != from + 1) { snprintf(text, size, "PLAYER %d WOULD HAVE NO CONTROLLER", from + 1); return false; }
    if (from >= 0 && other >= 0) snprintf(text, size, "PLAYER %d GETS PAD %d,  PLAYER %d GETS PAD %d", target + 1, view.held + 1, from + 1, other + 1);
    else if (other >= 0) snprintf(text, size, "PLAYER %d GETS PAD %d,  PAD %d BECOMES FREE", target + 1, view.held + 1, other + 1);
    else snprintf(text, size, "PLAYER %d GETS PAD %d", target + 1, view.held + 1);
    return true;
}

inline float IconHeight(const Area& area, float square) { return Lesser(Lesser(area.h * 0.36f, 62.0f), area.w / square * 0.5f); }

inline void TeamPage(Canvas& canvas, const TeamView& view)
{
    const Color white = {1, 1, 1}, soft = {0.72f, 0.77f, 0.74f};
    canvas.Rect(0, 0, 800, 600, {0.01f, 0.02f, 0.02f}, 0.86f);
    // One line in the middle, as large as asked for or as fits.
    auto line = [&canvas](float y, const char* text, float size, const Color& c, float a) { canvas.Label(400, y, text, Fit(text, size, 770, canvas.square), c, a, true); };
    line(14, "SPLITSCREEN CO-OP", 32, kAccent, 1);
    line(50, view.mouse ? "DRAG A CONTROLLER ONTO THE VIEW IT SHOULD PLAY" : "MOVE A CONTROLLER TO THE VIEW IT SHOULD PLAY", 20, soft, 1);
    canvas.Rect(400 - 170 * canvas.square, 77, 340 * canvas.square, 1.5f, kAccent, 0.7f);

    const Area m = MonitorArea(view, canvas.square);
    canvas.Rect(m.x - 5 * canvas.square, m.y - 5, m.w + 10 * canvas.square, m.h + 10, {0.27f, 0.30f, 0.29f}, 1);
    canvas.Rect(m.x, m.y, m.w, m.h, {0, 0, 0}, 1);
    canvas.Rect(400 - 34 * canvas.square, m.y + m.h + 5, 68 * canvas.square, 8, {0.27f, 0.30f, 0.29f}, 1);
    const int target = view.held < 0 ? -1 : view.mouse ? ItemAt(view, canvas.square, view.heldX, view.heldY) : view.focus;
    const float pulse = 0.5f + 0.5f * sinf(view.time * 5);
    for (int p = 0; p < 4; ++p)
    {
        const Area a = ItemArea(view, canvas.square, p);
        if (a.w <= 0) continue;
        const Color& c = kPlayers[p];
        const bool lit = view.held >= 0 ? target == p : view.focus == p;
        const float e = lit ? 3.0f : 1.5f;
        canvas.Rect(a.x + canvas.square, a.y + 1, a.w - 2 * canvas.square, a.h - 2, lit ? Mix(c, white, 0.35f * pulse) : c, lit ? 1 : 0.65f);
        canvas.Rect(a.x + e * canvas.square, a.y + e, a.w - 2 * e * canvas.square, a.h - 2 * e, Mix({0.01f, 0.015f, 0.015f}, c, lit ? 0.34f : 0.18f), 1);
        const float icon = IconHeight(a, canvas.square), middle = a.CenterY();
        char text[64];
        char number[16];
        snprintf(number, sizeof(number), "PLAYER %d", p + 1);
        snprintf(text, sizeof(text), "%s%s", view.players[p].name ? view.players[p].name : number, view.self == p + 1 ? "  (YOU)" : "");
        canvas.Label(a.CenterX(), middle - icon * 0.62f - 25, text, Fit(text, 21, a.w - 12, canvas.square), Mix(c, white, 0.25f), 1, true);
        const int pad = view.players[p].pad;
        const bool off = pad >= 0 && !((view.connected >> pad) & 1);
        const bool keys = view.keyboard == p + 1;
        if (pad >= 0)
        {
            PadIcon(canvas, a.CenterX(), middle, icon, off ? Color{0.5f, 0.5f, 0.5f} : c, pad == view.held ? 0.25f : 1, pad + 1);
            snprintf(text, sizeof(text), off ? "PAD %d IS OFF" : keys ? "PAD %d + KEYBOARD" : "PAD %d", pad + 1);
        }
        else snprintf(text, sizeof(text), "%s", keys ? "KEYBOARD & MOUSE" : "NO CONTROLLER");
        canvas.Label(a.CenterX(), pad >= 0 ? middle + icon * 0.62f - 1 : middle - 9, text, Fit(text, 19, a.w - 12, canvas.square), off || (pad < 0 && !keys) ? Color{1.0f, 0.55f, 0.4f} : white, 1, true);
    }

    int spare = 0;
    for (int i = 0; i < 4; ++i)
    {
        const Area a = ItemArea(view, canvas.square, 4 + i);
        if (a.w <= 0) continue;
        ++spare;
        const bool lit = view.focus == 4 + i && view.held < 0;
        canvas.Rect(a.x, a.y, a.w, a.h, lit ? kAccent : Color{0.3f, 0.34f, 0.32f}, lit ? 1 : 0.8f);
        canvas.Rect(a.x + 1.5f * canvas.square, a.y + 1.5f, a.w - 3 * canvas.square, a.h - 3, {0.06f, 0.08f, 0.07f}, 1);
        PadIcon(canvas, a.CenterX(), a.y + 22, 30, {0.75f, 0.80f, 0.77f}, i == view.held ? 0.25f : 1, i + 1);
        canvas.Label(a.CenterX(), a.y + 41, "FREE", 17, soft, 1, true);
    }
    if (view.Count() < 4)
        line(spare ? 488.0f : 440.0f, SplitButtons::Hint(spare ? "PRESS {START} ON A FREE PAD TO JOIN AS A NEW PLAYER" : "CONNECT ANOTHER PAD AND PRESS {START} TO JOIN"), 19, kAccent, 0.7f + 0.3f * pulse);

    if (view.held >= 0)
        PadIcon(canvas, view.heldX, view.heldY, 50, view.Holder(view.held) >= 0 ? kPlayers[view.Holder(view.held)] : Color{0.8f, 0.85f, 0.82f}, 1, view.held + 1);

    const Color warning = {1, 0.5f, 0.38f};
    char drop[80];
    if (target >= 0 && target < 4 && view.players[target].in)
    {
        const bool fine = DropText(view, target, drop, sizeof(drop));
        line(510, drop, 21, fine ? white : warning, 1);
    }
    else if (view.message && *view.message) line(510, view.message, 21, view.problem ? warning : white, 1);
    char keys[160];
    if (view.mouse) snprintf(keys, sizeof(keys), "MOUSE  DRAG      %s%sESC  BACK", view.layout ? "L  " : "", view.layout ? view.layout : "");
    else if (view.held >= 0) snprintf(keys, sizeof(keys), "STICK  CHOOSE A VIEW      {A}  DROP HERE      {B}  PUT BACK");
    else snprintf(keys, sizeof(keys), "{A}  PICK UP      %s%s{B}  BACK", view.layout ? "{Y}  " : "", view.layout ? view.layout : "");
    line(564, SplitButtons::Hint(keys), 20, soft, 1);
}
}
