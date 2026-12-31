#pragma once

#include "SplitArt.h"

// The pages of ONLINE CO-OP: the choice (split-screen YES / NO, HOST, JOIN), the code of the host's game, and the
// screen on which the players of all PCs gather. Like SplitArt.h: only rectangles and text in the 800x600
// layout and no engine types, so all of it can be drawn and tested outside the game.
namespace SplitOnline
{
using namespace SplitArt;

// ---- The code (JoinCode in Code/Launcher/Online.cs makes it): 12 letters and digits, no I, L, O, U.
const char kLetters[] = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";
const int kCodeLength = 12;

// A typed letter as the code has it, or 0.
inline char Letter(int c)
{
    if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
    if (c == 'O') c = '0';
    if (c == 'I' || c == 'L') c = '1';
    if (c == 'U') c = 'V';
    return c > 0 && strchr(kLetters, c) ? char(c) : 0;
}

// False: not complete, or a typing mistake.
inline bool CodeFits(const char* code)
{
    unsigned long long value = 0;
    int count = 0;
    for (; *code; ++code)
    {
        const char* at = strchr(kLetters, *code);
        if (!at || ++count > kCodeLength) return false;
        value = value << 5 | (unsigned long long)(at - kLetters);
    }
    return count == kCodeLength && ((value >> 5) * 0x9E3779B97F4A7C15ull) >> 59 == (value & 31);
}

// ---- The choice
enum EChoice { Choice_Split, Choice_Host, Choice_Join, Choice_Back, Choice_Count };
inline Area ChoiceArea(int row) { return row == Choice_Back ? Area{310, 470, 180, 40} : Area{220, 130.0f + row * 100, 360, 78}; }
inline int ChoiceAt(float x, float y) { for (int i = 0; i < Choice_Count; ++i) if (ChoiceArea(i).Has(x, y)) return i; return -1; }

inline void Head(Canvas& canvas, const char* title)
{
    canvas.Rect(0, 0, 800, 600, {0.02f, 0.03f, 0.03f}, 1);
    canvas.Rect(0, 0, 800, 56, {0, 0, 0}, 0.6f);
    canvas.Rect(0, 56, 800, 2, kAccent, 0.8f);
    canvas.Label(400, 14, title, 26, kAccent, 1, true);
}
inline void Button(Canvas& canvas, const Area& b, const char* text, bool selected, float size = 18)
{
    canvas.Rect(b.x, b.y, b.w, b.h, selected ? Color{0.31f, 0.43f, 0.24f} : Color{0.1f, 0.12f, 0.12f}, 0.95f);
    canvas.Rect(b.x, b.y + b.h - 3, b.w, 3, kAccent, selected ? 1.0f : 0.4f);
    canvas.Label(b.CenterX(), b.CenterY() - size * 0.55f, text, Fit(text, size, b.w - 8, canvas.square), {1, 1, 1}, 1, true);
}

inline void ChoicePage(Canvas& canvas, bool split, int selected)
{
    Head(canvas, "ONLINE CO-OP");
    canvas.Label(400, 82, "UP TO 4 PLAYERS ON SEVERAL PCS, IN ONE NETWORK OR ONE VPN", Fit("UP TO 4 PLAYERS ON SEVERAL PCS, IN ONE NETWORK OR ONE VPN", 18, 760, canvas.square), {0.72f, 0.77f, 0.74f}, 1, true);
    const char* const names[] = {split ? "SPLITSCREEN CO-OP   <  YES  >" : "SPLITSCREEN CO-OP   <  NO  >", "HOST", "JOIN"};
    const char* const notes[] = {split ? "SEVERAL PLAYERS ON THIS PC" : "ONE PLAYER ON THIS PC, WITH THE WHOLE SCREEN", "THE OTHERS JOIN YOUR GAME WITH A CODE", "TYPE IN THE CODE OF THE HOST"};
    for (int i = 0; i < Choice_Back; ++i)
    {
        const Area b = ChoiceArea(i);
        const bool on = i == selected;
        canvas.Rect(b.x, b.y, b.w, b.h, on ? Color{0.22f, 0.30f, 0.17f} : Color{0.08f, 0.1f, 0.1f}, 0.95f);
        if (on) canvas.Rect(b.x, b.y, 4, b.h, kAccent, 1);
        canvas.Rect(b.x, b.y + b.h - 2, b.w, 2, kAccent, on ? 1.0f : 0.3f);
        const float size = i ? 30.0f : 23.0f;
        canvas.Label(400, b.y + (i ? 10 : 14), names[i], Fit(names[i], size, b.w - 20, canvas.square), {1, 1, 1}, 1, true);
        canvas.Label(400, b.y + 50, notes[i], Fit(notes[i], 15, b.w - 20, canvas.square), {0.7f, 0.75f, 0.72f}, 1, true);
    }
    Button(canvas, ChoiceArea(Choice_Back), "BACK", selected == Choice_Back);
    canvas.Label(400, 553, "CONTROLLER: D-PAD, A SELECT, B BACK      KEYBOARD: ARROWS, ENTER, ESC      MOUSE: CLICK", Fit("CONTROLLER: D-PAD, A SELECT, B BACK      KEYBOARD: ARROWS, ENTER, ESC      MOUSE: CLICK", 15, 780, canvas.square), {0.6f, 0.65f, 0.62f}, 1, true);
}

// ---- Typing the code: 32 letters in four rows of eight, and a row of four buttons
enum EKey { Key_Delete = 32, Key_Paste, Key_Join, Key_Back, Key_Count };
inline Area KeyArea(int key)
{
    if (key >= Key_Delete) return {130.0f + (key - Key_Delete) * 138, 458, 126, 40};
    return {130.0f + key % 8 * 68.6f, 230.0f + key / 8 * 54, 60, 46};
}
inline int KeyAt(float x, float y) { for (int i = 0; i < Key_Count; ++i) if (KeyArea(i).Has(x, y)) return i; return -1; }
// The next key in a direction.
inline int KeyMove(int key, int up, int side)
{
    int row = key < 32 ? key / 8 : 4, column = key < 32 ? key % 8 : key - 32;
    if (side) { const int n = row == 4 ? 4 : 8; column = (column + side + n) % n; }
    if (up)
    {
        const int next = (row + up + 5) % 5;
        if (row == 4) column = column * 2; else if (next == 4) column /= 2;
        row = next;
    }
    return row == 4 ? 32 + column : row * 8 + column;
}

inline void CodePage(Canvas& canvas, const char* code, int selected, float time, const char* message)
{
    Head(canvas, "ONLINE CO-OP  -  JOIN");
    canvas.Label(400, 78, "TYPE IN THE CODE ON THE HOST'S SCREEN", 19, {0.85f, 0.88f, 0.86f}, 1, true);
    const int length = int(strlen(code));
    const float w = 44, step = 48, gap = 22, left = 400 - (12 * step + 2 * gap - 4) * 0.5f;
    for (int i = 0; i < kCodeLength; ++i)
    {
        const float x = left + i * step + i / 4 * gap;
        const bool next = i == length;
        canvas.Rect(x, 118, w, 56, {0.08f, 0.1f, 0.1f}, 1);
        canvas.Rect(x, 171, w, 3, kAccent, next ? 0.4f + 0.6f * (0.5f + 0.5f * sinf(time * 5)) : i < length ? 1.0f : 0.25f);
        if (i && i % 4 == 0) canvas.Rect(x - gap * 0.5f - 6, 144, 8, 3, {0.5f, 0.55f, 0.52f}, 1);
        const char text[2] = {i < length ? code[i] : ' ', 0};
        if (i < length) canvas.Label(x + w * 0.5f, 126, text, 34, {1, 1, 1}, 1, true);
    }
    if (message && *message) canvas.Label(400, 190, message, Fit(message, 20, 780, canvas.square), {1, 0.45f, 0.35f}, 1, true);
    for (int i = 0; i < Key_Delete; ++i) { const char text[2] = {kLetters[i], 0}; Button(canvas, KeyArea(i), text, i == selected, 24); }
    Button(canvas, KeyArea(Key_Delete), "DELETE", selected == Key_Delete);
    Button(canvas, KeyArea(Key_Paste), "PASTE", selected == Key_Paste);
    Button(canvas, KeyArea(Key_Join), "JOIN", selected == Key_Join);
    Button(canvas, KeyArea(Key_Back), "BACK", selected == Key_Back);
    const char* pads = "CONTROLLER: A TYPES, X DELETES, START JOINS, B BACK";
    const char* keys = "KEYBOARD: TYPE IT OR CTRL + V, ENTER JOINS, ESC BACK";
    canvas.Label(400, 533, pads, Fit(pads, 15, 780, canvas.square), {0.6f, 0.65f, 0.62f}, 1, true);
    canvas.Label(400, 553, keys, Fit(keys, 15, 780, canvas.square), {0.6f, 0.65f, 0.62f}, 1, true);
}

// ---- Why an online game did not start or ended, in lines of whole words
inline void NoticePage(Canvas& canvas, const char* text)
{
    Head(canvas, "ONLINE CO-OP");
    const int most = 58;
    float y = 170;
    while (*text && y < 440)
    {
        int length = int(strlen(text));
        if (length > most) { length = most; while (length > 0 && text[length] != ' ') --length; if (!length) length = most; }
        char line[most + 1];
        memcpy(line, text, length);
        line[length] = 0;
        canvas.Label(400, y, line, Fit(line, 21, 760, canvas.square), {0.92f, 0.93f, 0.92f}, 1, true);
        text += length;
        while (*text == ' ') ++text;
        y += 30;
    }
    Button(canvas, {310, 470, 180, 40}, "OK", true);
}

// ---- Before the game: everybody gathers, and the host starts it
struct Gathering
{
    bool host = false, begun = false, keyboard = false;
    int self = 1;                         // whose window this is
    unsigned here = 0, away = 0;          // players on this PC and on others, one bit each
    const char* codes[3] = {};            // the host's codes, and what each one is for
    const char* networks[3] = {};
    float time = 0;
};
inline void GatherPage(Canvas& canvas, const Gathering& g)
{
    canvas.Rect(0, 0, 800, 600, {0.02f, 0.03f, 0.03f}, 1);
    canvas.Label(400, 60, "ONLINE CO-OP", 28, kAccent, 1, true);
    canvas.Rect(400 - 110 * canvas.square, 96, 220 * canvas.square, 2, kAccent, 0.8f);
    if (g.host)
    {
        const char* what = "THE OTHERS CHOOSE  ONLINE CO-OP, JOIN  AND TYPE IN THIS CODE";
        canvas.Label(400, 116, what, Fit(what, 19, 760, canvas.square), {0.8f, 0.83f, 0.8f}, 1, true);
        float y = 150;
        for (int i = 0; i < 3 && g.codes[i]; ++i, y += 68)
        {
            canvas.Label(400, y, g.networks[i], Fit(g.networks[i], 16, 700, canvas.square), {0.6f, 0.65f, 0.62f}, 1, true);
            canvas.Label(400, y + 18, g.codes[i], Fit(g.codes[i], i ? 30.0f : 40.0f, 760, canvas.square), {1, 0.93f, 0.75f}, 1, true);
        }
    }
    const float w = Lesser(150 * canvas.square, 180), step = w + 12 * canvas.square, left = 400 - (4 * step - 12 * canvas.square) * 0.5f;
    int players = 0;
    for (int p = 0; p < 4; ++p)
    {
        const bool here = (g.here >> p & 1) != 0, away = (g.away >> p & 1) != 0;
        players += here || away ? 1 : 0;
        const Color c = here || away ? kPlayers[p] : Color{0.35f, 0.38f, 0.36f};
        canvas.Rect(left + p * step, 376, w, 70, Mix({0, 0, 0}, c, 0.25f), 1);
        canvas.Rect(left + p * step, 376, w, 3, c, 1);
        char name[16];
        sprintf(name, "PLAYER %d", p + 1);
        canvas.Label(left + p * step + w * 0.5f, 388, name, Fit(name, 20, w - 8, canvas.square), c, 1, true);
        const char* where = p + 1 == g.self ? "YOU" : here ? "THIS PC" : away ? "ANOTHER PC" : "FREE";
        canvas.Label(left + p * step + w * 0.5f, 418, where, Fit(where, 15, w - 8, canvas.square), {0.75f, 0.78f, 0.76f}, 1, true);
    }
    const char* dots[] = {"", ".", "..", "..."};
    char text[96];
    if (g.begun) sprintf(text, "THE GAME BEGINS ONCE EVERYBODY HAS LOADED%s", dots[int(g.time * 2) & 3]);
    else if (g.host) sprintf(text, "%d OF 4 ARE HERE.  PRESS %s TO BEGIN", players, g.keyboard ? "ENTER OR START" : "START");
    else sprintf(text, "WAITING FOR THE HOST TO BEGIN%s", dots[int(g.time * 2) & 3]);
    canvas.Label(400, 480, text, Fit(text, 22, 760, canvas.square), g.host && !g.begun ? Color{1, 0.93f, 0.75f} : Color{0.85f, 0.85f, 0.85f}, 1, true);
    if (g.host && !g.begun)
    {
        const char* late = "WHO COMES LATER CAN STILL JOIN WHILE YOU PLAY: THE CODE IS IN THE PAUSE MENU";
        canvas.Label(400, 514, late, Fit(late, 16, 780, canvas.square), {0.6f, 0.65f, 0.62f}, 1, true);
    }
    const char* leave = g.keyboard ? "LEAVE: ALT + F4, OR HOLD B" : "HOLD B TO LEAVE";
    canvas.Label(400, 553, leave, Fit(leave, 15, 780, canvas.square), {0.5f, 0.55f, 0.52f}, 1, true);
}

// ---- The main menu's second button, below SPLITSCREEN CO-OP
inline Area ButtonArea() { return {452, 404, 310, 84}; }
inline void MenuButton(Canvas& canvas, float hover)
{
    const Area b = ButtonArea();
    const Color edge = Mix(kAccent, {1.0f, 0.72f, 0.20f}, hover);
    CutPanel(canvas, {b.x - 5 * canvas.square, b.y - 5, b.w + 10 * canvas.square, b.h + 10}, 20, edge, 0.05f + 0.06f * hover);
    CutPanel(canvas, b, 20, edge, 0.75f);
    const Area in = {b.x + 1.5f * canvas.square, b.y + 1.5f, b.w - 3 * canvas.square, b.h - 3};
    CutPanel(canvas, in, 19, {0.03f, 0.055f, 0.035f}, 1);
    for (int i = 0; i < 8; ++i) canvas.Rect(in.x, in.y + i * 6, in.w, 6, edge, (0.16f + 0.10f * hover) * (1 - i / 8.0f));
    canvas.Rect(in.x, in.y, in.w, 4, edge, 1);
    canvas.Label(b.CenterX(), b.y + 14, "ONLINE CO-OP", Fit("ONLINE CO-OP", 28, b.w - 24, canvas.square), hover > 0.5f ? Color{1, 0.93f, 0.75f} : Color{0.86f, 1.0f, 0.78f}, 1, true);
    const char* what = "UP TO 4 PLAYERS ON SEVERAL PCS";
    canvas.Label(b.CenterX(), b.y + 52, what, Fit(what, 16, b.w - 40, canvas.square), {0.92f, 0.95f, 0.92f}, 1, true);
}
}
