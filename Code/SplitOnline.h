#pragma once

#include "SplitArt.h"

// The pages of ONLINE CO-OP: the choice (split-screen YES / NO, HOST, JOIN), the code of the host's game, and the
// screen on which the players of all PCs gather. Like SplitArt.h: only rectangles and text in the 800x600
// layout and no engine types, so all of it can be drawn and tested outside the game.
namespace SplitOnline
{
using namespace SplitArt;

// ---- The code (JoinCode in Code/Launcher/Online.cs makes it): six digits, shown as 123 456.
const int kCodeLength = 6, kAddressLength = 15;

// A typed character as the code (or the address) has it, or 0.
inline char Letter(int c, bool address = false)
{
    if (address && (c == '.' || c == ',')) return '.';
    return c >= '0' && c <= '9' ? char(c) : 0;
}
inline bool CodeFits(const char* code)
{
    int count = 0;
    for (; *code; ++code) if (!Letter(*code) || ++count > kCodeLength) return false;
    return count == kCodeLength;
}
// Four numbers from 0 to 255 with points between them.
inline bool AddressFits(const char* text)
{
    int parts = 0, digits = 0, value = 0;
    for (;; ++text)
    {
        if (*text >= '0' && *text <= '9') { value = value * 10 + (*text - '0'); if (++digits > 3 || value > 255) return false; continue; }
        if (!digits || (!parts && !value)) return false;
        ++parts;
        if (!*text) return parts == 4;
        if (*text != '.' || parts == 4) return false;
        digits = value = 0;
    }
}
inline void Spaced(const char* code, char (&text)[16])
{
    if (CodeFits(code)) sprintf(text, "%.3s %.3s", code, code + 3); else { strncpy(text, code, 15); text[15] = 0; }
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
    const SplitButtons::Hint how("CONTROLLER: D-PAD, {A} SELECT, {B} BACK      KEYBOARD: ARROWS, ENTER, ESC      MOUSE: CLICK");
    canvas.Label(400, 553, how, Fit(how, 15, 780, canvas.square), {0.6f, 0.65f, 0.62f}, 1, true);
}

// ---- Typing the code: a number pad, and a row of buttons below it. ADDRESS only once the search has found nothing.
// The first ten keys are the digits 1 to 9 and 0.
enum EKey { Key_Delete = 10, Key_Paste, Key_Join, Key_Back, Key_Address, Key_Count };
inline char KeyDigit(int key) { return key == 9 ? '0' : char('1' + key); }
inline void KeyPlace(int key, int& row, int& column)
{
    static const char rows[] = {0, 0, 0, 1, 1, 1, 2, 2, 2, 3, 3, 3, 4, 4, 4}, columns[] = {0, 1, 2, 0, 1, 2, 0, 1, 2, 1, 0, 2, 0, 2, 1};
    row = rows[key];
    column = columns[key];
}
inline Area KeyArea(int key)
{
    int row, column;
    KeyPlace(key, row, column);
    if (row == 4) return {400 - 239.0f + column * 163, 462, 152, 40};
    return {400 - 156.0f + column * 106, 228.0f + row * 54, 100, 48};
}
inline int KeyAt(float x, float y, bool address) { for (int i = 0; i < (address ? Key_Count : Key_Address); ++i) if (KeyArea(i).Has(x, y)) return i; return -1; }
// The next key in a direction.
inline int KeyMove(int key, int up, int side, bool address)
{
    int row, column;
    KeyPlace(key, row, column);
    for (int i = 0; i < 3; ++i)
    {
        if (up) row = (row + up + 5) % 5; else column = (column + side + 3) % 3;
        for (int next = 0; next < Key_Count; ++next)
        {
            int r, c;
            KeyPlace(next, r, c);
            if (r == row && c == column && (next != Key_Address || address)) return next;
        }
    }
    return key;
}

struct Typing
{
    const char* code = "";
    const char* address = "";         // typed by hand, for a network that cannot be searched
    bool offer = false, atAddress = false;   // the button is there; the address is being typed
    int selected = 0;
    float time = 0;
    const char* message = "";
};
inline void CodePage(Canvas& canvas, const Typing& t)
{
    Head(canvas, "ONLINE CO-OP  -  JOIN");
    const char* what = t.atAddress ? "TYPE IN THE ADDRESS BELOW THE CODE ON THE HOST'S SCREEN" : "TYPE IN THE CODE ON THE HOST'S SCREEN";
    canvas.Label(400, 78, what, Fit(what, 19, 760, canvas.square), {0.85f, 0.88f, 0.86f}, 1, true);
    const float blink = 0.4f + 0.6f * (0.5f + 0.5f * sinf(t.time * 5));
    if (t.atAddress)
    {
        canvas.Rect(230, 118, 340, 56, {0.08f, 0.1f, 0.1f}, 1);
        canvas.Rect(230, 171, 340, 3, kAccent, blink);
        canvas.Label(400, 128, *t.address ? t.address : " ", Fit(*t.address ? t.address : " ", 32, 320, canvas.square), {1, 1, 1}, 1, true);
    }
    else
    {
        const int length = int(strlen(t.code));
        const float w = 52, step = 58, gap = 26, left = 400 - (kCodeLength * step - (step - w) + gap) * 0.5f;
        for (int i = 0; i < kCodeLength; ++i)
        {
            const float x = left + i * step + i / 3 * gap;
            canvas.Rect(x, 112, w, 62, {0.08f, 0.1f, 0.1f}, 1);
            canvas.Rect(x, 171, w, 3, kAccent, i == length ? blink : i < length ? 1.0f : 0.25f);
            const char text[2] = {i < length ? t.code[i] : ' ', 0};
            if (i < length) canvas.Label(x + w * 0.5f, 122, text, 38, {1, 1, 1}, 1, true);
        }
    }
    if (*t.message)
    {
        canvas.Rect(120, 184, 560, 32, {0.25f, 0.05f, 0.03f}, 1);
        canvas.Label(400, 190, t.message, Fit(t.message, 19, 540, canvas.square), {1, 0.75f, 0.65f}, 1, true);
    }
    else if (!t.atAddress && *t.address)
    {
        char also[64];
        sprintf(also, "ALSO LOOKS AT %.15s", t.address);
        canvas.Label(400, 192, also, Fit(also, 16, 560, canvas.square), {0.6f, 0.65f, 0.62f}, 1, true);
    }
    for (int i = 0; i < Key_Delete; ++i) { const char text[2] = {KeyDigit(i), 0}; Button(canvas, KeyArea(i), text, i == t.selected, 26); }
    Button(canvas, KeyArea(Key_Delete), "DELETE", t.selected == Key_Delete);
    Button(canvas, KeyArea(Key_Paste), t.atAddress ? "." : "PASTE", t.selected == Key_Paste, t.atAddress ? 30.0f : 18.0f);
    Button(canvas, KeyArea(Key_Join), t.atAddress ? "OK" : "JOIN", t.selected == Key_Join);
    Button(canvas, KeyArea(Key_Back), "BACK", t.selected == Key_Back);
    if (t.offer && !t.atAddress) Button(canvas, KeyArea(Key_Address), "HOST'S ADDRESS", t.selected == Key_Address);
    const SplitButtons::Hint pads(t.atAddress ? "CONTROLLER: {A} TYPES, {X} DELETES, {START} IS OK, {B} BACK" : "CONTROLLER: {A} TYPES, {X} DELETES, {START} JOINS, {B} BACK");
    const char* keys = t.atAddress ? "KEYBOARD: TYPE IT OR CTRL + V, ENTER IS OK, ESC BACK" : "KEYBOARD: TYPE IT OR CTRL + V, ENTER JOINS, ESC BACK";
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

// ---- The lobby in the main menu: who is in, and what the host has chosen. The launcher writes it (WriteLobby in
// Launcher.cs) a line at a time: "chapter 3", "p2 54 ALEX" (place, ping, name) and so on, with "end" at the end.
struct Lobby
{
    enum EState { Opening, Open, Begun };
    EState state = Opening;
    bool host = false;
    unsigned long launcher = 0;
    int chapter = 0, difficulty = 2, save = 1, quiet = 0;   // quiet: seconds without a word from the host
    unsigned here = 0;                                       // players on this PC, one bit each
    struct Player { bool in = false; int ping = -1; char name[13] = {}; } players[4];
    int Count() const { int n = 0; for (const Player& p : players) n += p.in ? 1 : 0; return n; }
};
inline int Within(int value, int least, int most) { return value < least ? least : value > most ? most : value; }
// False: not there yet, or only half of it.
inline bool ReadLobby(const char* text, Lobby& lobby)
{
    Lobby read;
    bool whole = false;
    for (const char* line = text; line && *line; )
    {
        const char* end = strchr(line, '\n');
        char one[64] = {}, word[16] = {};
        size_t length = end ? size_t(end - line) : strlen(line);
        if (length > sizeof(one) - 1) length = sizeof(one) - 1;
        memcpy(one, line, length);
        if (length && one[length - 1] == '\r') one[length - 1] = 0;
        line = end ? end + 1 : nullptr;
        unsigned long number = 0;
        int place = 0, ping = -1, from = 0, value = 0;
        if (!strcmp(one, "end")) { whole = true; break; }
        if (sscanf(one, "launcher %lu", &number) == 1) read.launcher = number;
        else if (sscanf(one, "state %15s", word) == 1) read.state = !strcmp(word, "open") ? Lobby::Open : !strcmp(word, "begin") ? Lobby::Begun : Lobby::Opening;
        else if (sscanf(one, "host %d", &value) == 1) read.host = value != 0;
        else if (sscanf(one, "here %d", &value) == 1) read.here = unsigned(value) & 15;
        else if (sscanf(one, "quiet %d", &value) == 1) read.quiet = value;
        else if (sscanf(one, "chapter %d", &value) == 1) read.chapter = Within(value, 0, 10);
        else if (sscanf(one, "difficulty %d", &value) == 1) read.difficulty = Within(value, 1, 4);
        else if (sscanf(one, "save %d", &value) == 1) read.save = Within(value, 1, 4);
        else if (sscanf(one, "p%d %d%n", &place, &ping, &from) == 2 && place >= 1 && place <= 4)
        {
            Lobby::Player& player = read.players[place - 1];
            player.in = true;
            player.ping = Within(ping, -1, 9999);
            while (one[from] == ' ') ++from;
            strncpy(player.name, one + from, sizeof(player.name) - 1);
        }
    }
    if (whole) lobby = read;
    return whole;
}

enum ELobbyRow { Lobby_Save, Lobby_Chapter, Lobby_Difficulty, Lobby_Start, Lobby_Leave, Lobby_Rows };
inline Area LobbyArea(int row)
{
    if (row == Lobby_Leave) return {420, 416, 340, 40};
    if (row == Lobby_Start) return {420, 340, 340, 58};
    return {420, 100.0f + row * 74, 340, 64};
}
inline int LobbyAt(float x, float y, bool host) { for (int i = host ? 0 : int(Lobby_Leave); i < Lobby_Rows; ++i) if (LobbyArea(i).Has(x, y)) return i; return -1; }

struct LobbyView
{
    Lobby lobby;
    int selected = Lobby_Start;
    bool sure = false;                    // the host wants to leave: asks once more
    const char* code = "";
    const char* networks[3] = {};
    const char* save = "";                // "NEW GAME" or the chapter it has reached, and who played it when
    const char* saveNote = "";
    const char* chapter = "";
    const char* chapterNote = "";
    const char* difficulty = "";
    const char* message = "";
    float time = 0;
};
inline void LobbyPage(Canvas& canvas, const LobbyView& v)
{
    const Color dim = {0.62f, 0.67f, 0.64f}, white = {1, 1, 1};
    const char* const dots[] = {"", ".", "..", "..."};
    const char* const wait = dots[int(v.time * 2) & 3];
    const Lobby& l = v.lobby;
    const bool host = l.host;
    char text[160];
    Head(canvas, "ONLINE CO-OP  -  LOBBY");
    if (l.state == Lobby::Opening)
    {
        sprintf(text, "%s%s", *v.message ? v.message : "ONE MOMENT", wait);
        canvas.Label(400, 270, text, Fit(text, 24, 760, canvas.square), white, 1, true);
        const SplitButtons::Hint back("{B}  BACK          ESC  BACK");
        canvas.Label(400, 553, back, Fit(back, 15, 780, canvas.square), dim, 1, true);
        return;
    }
    // Left: how to get in, and who is.
    if (host)
    {
        canvas.Label(210, 76, "THE OTHERS CHOOSE  ONLINE CO-OP, JOIN", Fit("THE OTHERS CHOOSE  ONLINE CO-OP, JOIN", 17, 340, canvas.square), dim, 1, true);
        char code[16];
        Spaced(v.code, code);
        canvas.Label(210, 98, code, 62, {1, 0.93f, 0.75f}, 1, true);
        if (v.networks[0]) canvas.Label(210, 172, "OR ALSO AN ADDRESS OF THIS PC:", Fit("OR ALSO AN ADDRESS OF THIS PC:", 14, 340, canvas.square), dim, 1, true);
        for (int i = 0; i < 3 && v.networks[i]; ++i) canvas.Label(210, 189.0f + i * 17, v.networks[i], Fit(v.networks[i], 14, 340, canvas.square), {0.75f, 0.78f, 0.76f}, 1, true);
    }
    else
    {
        const char* who = l.players[0].name;
        if (*who) sprintf(text, "%.12s'S LOBBY", who); else sprintf(text, "THE HOST'S LOBBY");
        canvas.Label(210, 100, text, Fit(text, 30, 340, canvas.square), {1, 0.93f, 0.75f}, 1, true);
        if (l.quiet) sprintf(text, "NO ANSWER FROM THE HOST, WAITING (%d)", l.quiet); else sprintf(text, "THE GAME BEGINS WHEN THE HOST STARTS IT%s", wait);
        canvas.Label(210, 158, text, Fit(text, 17, 340, canvas.square), l.quiet ? Color{1, 0.55f, 0.4f} : dim, 1, true);
    }
    for (int p = 0; p < 4; ++p)
    {
        const Lobby::Player& player = l.players[p];
        const float y = 250.0f + p * 52;
        const Color c = player.in ? kPlayers[p] : Color{0.35f, 0.38f, 0.36f};
        canvas.Rect(40, y, 340, 44, Mix({0, 0, 0}, c, player.in ? 0.25f : 0.12f), 0.8f);
        canvas.Rect(40, y, 5, 44, c, 1);
        const bool here = (l.here >> p & 1) != 0;
        if (*player.name) sprintf(text, "%s", player.name); else if (player.in) sprintf(text, "PLAYER %d", p + 1); else sprintf(text, "FREE");
        canvas.Label(58, y + 10, text, Fit(text, 22, 170, canvas.square), c, 1, false);
        if (!player.in) continue;
        if (here) sprintf(text, "THIS PC");
        else if (player.ping >= 0) sprintf(text, "%s%d MS", p ? "" : "HOST, ", player.ping);
        else sprintf(text, "%s", p ? "ANOTHER PC" : "HOST");
        canvas.Label(300, y + 14, text, Fit(text, 16, 140, canvas.square), {0.75f, 0.78f, 0.76f}, 1, true);
    }
    // Right: what is played.
    const char* const labels[] = {"SAVE", "CHAPTER", "DIFFICULTY"};
    const char* const values[] = {v.save, v.chapter, v.difficulty};
    const char* const notes[] = {v.saveNote, v.chapterNote, ""};
    for (int row = 0; row < Lobby_Start; ++row)
    {
        if (row == Lobby_Save && !host) continue;
        const Area b = LobbyArea(row);
        const bool on = host && row == v.selected;
        canvas.Rect(b.x, b.y, b.w, b.h, on ? Color{0.22f, 0.30f, 0.17f} : Color{0.08f, 0.1f, 0.1f}, 0.95f);
        if (on) canvas.Rect(b.x, b.y, 4, b.h, kAccent, 1);
        canvas.Label(b.x + 14, b.y + 5, labels[row], 14, dim, 1, false);
        if (host) sprintf(text, "<  %.80s  >", values[row]); else sprintf(text, "%.80s", values[row]);
        canvas.Label(b.CenterX(), b.y + (*notes[row] ? 17 : 24), text, Fit(text, 23, b.w - 24, canvas.square), white, 1, true);
        if (*notes[row]) canvas.Label(b.CenterX(), b.y + 45, notes[row], Fit(notes[row], 14, b.w - 20, canvas.square), dim, 1, true);
    }
    if (host)
    {
        sprintf(text, "START GAME  (%d PLAYER%s)", l.Count(), l.Count() == 1 ? "" : "S");
        Button(canvas, LobbyArea(Lobby_Start), text, v.selected == Lobby_Start, 24);
    }
    Button(canvas, LobbyArea(Lobby_Leave), host ? "CLOSE THE LOBBY" : "LEAVE", v.selected == Lobby_Leave || !host);
    if (v.sure)
    {
        const SplitButtons::Hint ask("THIS SENDS EVERYBODY AWAY.  {A} CLOSE IT      {B} STAY");
        canvas.Label(400, 484, ask, Fit(ask, 19, 780, canvas.square), {1, 0.55f, 0.4f}, 1, true);
    }
    else if (*v.message) canvas.Label(400, 484, v.message, Fit(v.message, 18, 780, canvas.square), {1, 0.93f, 0.75f}, 1, true);
    if (host)
    {
        const char* wall = "NOBODY CAN JOIN?  WINDOWS MAY ASK ABOUT THE NETWORK BEHIND THIS PICTURE: ALLOW ACCESS.   PLAYERS CAN ALSO JOIN LATER WITH THIS CODE";
        canvas.Label(400, 516, wall, Fit(wall, 14, 780, canvas.square), dim, 1, true);
    }
    const SplitButtons::Hint how(host ? "CONTROLLER: D-PAD, {A} SELECT, {Y} YOUR NAME, {B} BACK      KEYBOARD: ARROWS, ENTER, N = YOUR NAME, ESC      MOUSE: CLICK" : "{Y} YOUR NAME      {B} LEAVE            N YOUR NAME      ESC LEAVE");
    canvas.Label(400, 553, how, Fit(how, 15, 780, canvas.square), dim, 1, true);
}

// ---- Before the game: everybody gathers, and the host starts it
struct Gathering
{
    bool host = false, begun = false, keyboard = false;
    bool sure = false;                    // the host held B: ask once more
    int self = 1;                         // whose window this is
    const char* names[4] = {};            // of who is known already
    int pings[4] = {-1, -1, -1, -1};
    unsigned here = 0, away = 0;          // players on this PC and on others, one bit each
    const char* code = "";                // the host's, and its addresses with the network of each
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
        char code[16];
        Spaced(g.code, code);
        canvas.Label(400, 146, code, 84, {1, 0.93f, 0.75f}, 1, true);
        float y = 262;
        if (g.networks[0]) canvas.Label(400, y, "IF THEIR SEARCH FINDS NOTHING, THEY CAN ALSO TYPE IN AN ADDRESS OF THIS PC:", Fit("IF THEIR SEARCH FINDS NOTHING, THEY CAN ALSO TYPE IN AN ADDRESS OF THIS PC:", 15, 760, canvas.square), {0.6f, 0.65f, 0.62f}, 1, true);
        for (int i = 0; i < 3 && g.networks[i]; ++i) canvas.Label(400, y += 24, g.networks[i], Fit(g.networks[i], 17, 700, canvas.square), {0.75f, 0.78f, 0.76f}, 1, true);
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
        char name[16], where[32];
        snprintf(name, sizeof(name), "%s", g.names[p] ? g.names[p] : "");
        if (!*name) snprintf(name, sizeof(name), "PLAYER %d", p + 1);
        canvas.Label(left + p * step + w * 0.5f, 388, name, Fit(name, 20, w - 8, canvas.square), c, 1, true);
        snprintf(where, sizeof(where), "%s", p + 1 == g.self ? "YOU" : here ? "THIS PC" : away ? p ? "ANOTHER PC" : "HOST" : "FREE");
        if (away && g.pings[p] >= 0) snprintf(where, sizeof(where), "ANOTHER PC, %d MS", g.pings[p]);
        canvas.Label(left + p * step + w * 0.5f, 418, where, Fit(where, 15, w - 8, canvas.square), {0.75f, 0.78f, 0.76f}, 1, true);
    }
    const char* dots[] = {"", ".", "..", "..."};
    char text[96];
    if (g.begun) sprintf(text, "THE GAME BEGINS ONCE EVERYBODY HAS LOADED%s", dots[int(g.time * 2) & 3]);
    else if (g.host) sprintf(text, "%d OF 4 ARE HERE.  PRESS %s TO BEGIN", players, SplitButtons::Hint(g.keyboard ? "ENTER OR {START}" : "{START}").text);
    else sprintf(text, "WAITING FOR THE HOST TO BEGIN%s", dots[int(g.time * 2) & 3]);
    canvas.Label(400, 480, text, Fit(text, 22, 760, canvas.square), g.host && !g.begun ? Color{1, 0.93f, 0.75f} : Color{0.85f, 0.85f, 0.85f}, 1, true);
    if (g.host && !g.begun)
    {
        const char* late = "WHO COMES LATER CAN STILL JOIN WHILE YOU PLAY: THE CODE IS IN THE PAUSE MENU";
        canvas.Label(400, 510, late, Fit(late, 16, 780, canvas.square), {0.6f, 0.65f, 0.62f}, 1, true);
        // Windows' question can lie behind this picture.
        const char* wall = "NOBODY CAN JOIN?  WINDOWS MAY ASK ABOUT THE NETWORK BEHIND THIS PICTURE: ALLOW ACCESS";
        canvas.Label(400, 530, wall, Fit(wall, 14, 780, canvas.square), {0.6f, 0.65f, 0.62f}, 1, true);
    }
    if (g.sure)
    {
        const SplitButtons::Hint ask("THIS ENDS THE GAME FOR EVERYBODY.  HOLD {B} AGAIN TO END IT");
        canvas.Label(400, 550, ask, Fit(ask, 19, 780, canvas.square), {1, 0.55f, 0.4f}, 1, true);
        return;
    }
    const SplitButtons::Hint leave(g.keyboard ? "LEAVE: ALT + F4, OR HOLD {B}" : "HOLD {B} TO LEAVE");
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
