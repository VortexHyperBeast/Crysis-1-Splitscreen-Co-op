#pragma once

#include "SplitArt.h"

// The players' names and the list of who is in the game: the rules for a name, what the server sends to the windows,
// the list on the right of the pause menu and the page on which a name is typed. Like SplitArt.h: no engine types,
// so all of it can be drawn and tested outside the game.
//
// A name is only for the eyes. Inside the game a player stays "PlayerN": rejoining, weapons and votes go by that.
namespace SplitPlayers
{
using namespace SplitArt;

const int kNameLength = 12;
struct Name { char text[kNameLength + 1] = {}; };

// A typed character as a name can have it, or 0. Nothing that the game's text drawing, its flash screens, the console
// or our own files take for something else.
inline char Letter(int c)
{
    if (c >= 'a' && c <= 'z') return char(c - 'a' + 'A');
    return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' ' || c == '-' || c == '.' ? char(c) : 0;
}

// Whatever came from a file or another PC, as a name: "" = none of their own, they are shown as PLAYER N.
inline Name Clean(const char* text)
{
    Name name;
    int length = 0;
    for (; text && *text && length < kNameLength; ++text)
    {
        const char c = Letter(static_cast<unsigned char>(*text));
        if (!c || (c == ' ' && (!length || name.text[length - 1] == ' '))) continue;
        name.text[length++] = c;
    }
    while (length && name.text[length - 1] == ' ') --length;
    name.text[length] = 0;
    // PLAYER 2 is what somebody else may be called.
    if (!strncmp(name.text, "PLAYER", 6))
    {
        const char* rest = name.text + 6;
        while (*rest == ' ') ++rest;
        if (!*rest || (*rest >= '0' && *rest <= '9' && !rest[1])) name.text[0] = 0;
    }
    return name;
}

struct Entry
{
    bool in = false;
    Name name;          // "" = PLAYER N
    int ping = -1;      // to the host, in ms; -1 = not known
    bool quiet = false; // nothing has been heard from their window for a moment
    int suit = 0;       // SplitLook::ESuit
    bool known = false; // their window has told the server their name (an empty one too)
};
struct List { Entry players[4]; };

// Two players with the same name: the later one gets a number behind it.
inline void Distinct(List& list)
{
    for (int p = 1; p < 4; ++p)
    {
        Entry& entry = list.players[p];
        if (!entry.in || !entry.name.text[0]) continue;
        const Name wish = entry.name;
        for (int number = 2; number < 6; ++number)
        {
            bool taken = false;
            for (int other = 0; other < p; ++other) taken = taken || (list.players[other].in && !strcmp(list.players[other].name.text, entry.name.text));
            if (!taken) break;
            int length = int(strlen(wish.text));
            if (length > kNameLength - 2) length = kNameLength - 2;
            while (length && wish.text[length - 1] == ' ') --length;
            memcpy(entry.name.text, wish.text, length);
            entry.name.text[length] = ' ';
            entry.name.text[length + 1] = char('0' + number);
            entry.name.text[length + 2] = 0;
        }
    }
}

// From the server to the windows: "1,-1,2,ALEX;2,54,2,;" = number, ping, flags, name.
inline void Write(const List& list, char (&text)[160])
{
    int length = 0;
    text[0] = 0;
    for (int p = 0; p < 4; ++p)
        if (list.players[p].in)
        {
            const Entry& entry = list.players[p];
            length += snprintf(text + length, sizeof(text) - length, "%d,%d,%d,%s;", p + 1, entry.ping < 0 ? -1 : entry.ping > 9999 ? 9999 : entry.ping, (entry.quiet ? 1 : 0) | (entry.known ? 2 : 0) | (entry.suit & 7) << 2, entry.name.text);
        }
}
inline List Read(const char* text)
{
    List list;
    while (text && *text)
    {
        int number = 0, ping = -1, flags = 0, used = 0;
        if (sscanf(text, "%d,%d,%d,%n", &number, &ping, &flags, &used) != 3 || !used || number < 1 || number > 4) break;
        Entry& entry = list.players[number - 1];
        entry.in = true;
        entry.ping = ping;
        entry.quiet = (flags & 1) != 0;
        entry.known = (flags & 2) != 0;
        entry.suit = flags >> 2 & 7;
        text += used;
        const char* end = strchr(text, ';');
        char name[32] = {};
        const size_t length = end ? size_t(end - text) : strlen(text);
        memcpy(name, text, length < sizeof(name) - 1 ? length : sizeof(name) - 1);
        entry.name = Clean(name);
        text = end ? end + 1 : nullptr;
    }
    return list;
}

// ---- The list
struct Row
{
    int number = 0;               // 1-4, 0 = not used
    const char* name = "";
    const char* where = "";       // YOU, THIS PC, HOST ...
    const char* state = "";       // DOWN, JOINING ...: instead of where they are
    bool alert = false;           // the state is a bad one
    int ping = -1;
};
struct Panel
{
    Row rows[4];
    const char* code = "";        // online co-op, host: for somebody who joins later
    int Count() const { int n = 0; for (const Row& row : rows) n += row.number ? 1 : 0; return n; }
};
const float kListHead = 32, kListRow = 46, kListCode = 30;
inline float ListHeight(const Panel& panel, int columns)
{
    return kListHead + (panel.Count() + columns - 1) / columns * kListRow + (*panel.code ? kListCode : 0) + 6;
}
// How fast the connection is: green, yellow, red.
inline Color PingColor(int ping) { return ping < 90 ? kAccent : ping < 180 ? Color{1.0f, 0.82f, 0.35f} : Color{1.0f, 0.45f, 0.35f}; }

inline void DrawList(Canvas& canvas, const Panel& panel, float x, float y, float w, int columns)
{
    const float s = canvas.square, h = ListHeight(panel, columns);
    const Color white = {1, 1, 1}, soft = {0.72f, 0.77f, 0.74f}, bad = {1.0f, 0.5f, 0.38f};
    canvas.Rect(x, y, w, h, {0.02f, 0.03f, 0.03f}, 0.55f);
    canvas.Rect(x, y, w, 2, kAccent, 0.8f);
    char text[48];
    snprintf(text, sizeof(text), "%d OF 4", panel.Count());
    const float countW = TextWidth(text, 15, s);
    canvas.Label(x + 12 * s, y + 7, "PLAYERS", Fit("PLAYERS", 18, w - countW - 34 * s, s), kAccent, 1, false);
    canvas.Label(x + w - 12 * s - countW, y + 9, text, 15, soft, 1, false);
    const float cell = w / columns;
    int index = 0;
    for (const Row& row : panel.rows)
    {
        if (!row.number) continue;
        const float left = x + (index % columns) * cell + 8 * s, top = y + kListHead + (index / columns) * kListRow, wide = cell - 16 * s;
        ++index;
        const Color& c = kPlayers[row.number - 1];
        canvas.Rect(left, top, wide, kListRow - 5, Mix({0.03f, 0.04f, 0.04f}, c, 0.18f), 0.6f);
        canvas.Rect(left, top, 4 * s, kListRow - 5, c, 1);
        float right = left + wide - 8 * s;
        if (row.ping >= 0)
        {
            snprintf(text, sizeof(text), "%d MS", row.ping);
            const float pingW = TextWidth(text, 16, s);
            // Three bars, like a phone's.
            for (int bar = 0; bar < 3; ++bar)
            {
                const bool lit = bar == 0 || (bar == 1 && row.ping < 180) || (bar == 2 && row.ping < 90);
                const float high = 5.0f + bar * 4;
                canvas.Rect(right - (15 - bar * 5) * s, top + 30 - high, 4 * s, high, lit ? PingColor(row.ping) : Color{0.35f, 0.38f, 0.36f}, 1);
            }
            canvas.Label(right - 21 * s - pingW, top + 13, text, 16, PingColor(row.ping), 1, false);
            right -= 28 * s + pingW;
        }
        const float room = right - left - 14 * s;
        canvas.Label(left + 12 * s, top + 3, row.name, Fit(row.name, 20, room, s), Mix(c, white, 0.35f), 1, false);
        const char* below = *row.state ? row.state : row.where;
        canvas.Label(left + 12 * s, top + 24, below, Fit(below, 14, room, s), !*row.state ? soft : row.alert ? bad : white, 1, false);
    }
    if (*panel.code)
    {
        snprintf(text, sizeof(text), "CODE  %s", panel.code);
        const float size = Fit(text, 22, w - 24 * s, s);
        canvas.Label(x + w * 0.5f, y + h - kListCode + 1, text, size, {1, 0.93f, 0.75f}, 1, true);
    }
}

// ---- Where the pause menu and the list stand: side by side, or one above the other in a tall narrow view.
struct Places { float x, y, w, h, step, top; float listX, listY, listW; int columns; };   // step, top: its rows
inline Places Place(float square, int rows)
{
    Places p;
    const float gap = 10 * square, listW = 300 * square;
    p.w = Lesser(760.0f, 440 * square);
    p.top = 56;
    p.columns = 1;
    if (p.w + gap + listW <= 784)
    {
        p.step = Lesser(46.0f, 376.0f / rows);   // ends above the bottom edge
        p.y = 108;
        p.x = Lesser(400 - p.w * 0.5f, 792 - p.w - gap - listW);
        p.listX = p.x + p.w + gap;
        p.listY = p.y;
        p.listW = listW;
    }
    else
    {
        p.step = Lesser(33.0f, 280.0f / rows);   // the list with four players and the code has to fit below
        p.y = 36;
        p.x = 400 - p.w * 0.5f;
        p.listX = p.x;
        p.listW = p.w;
        p.columns = 2;
    }
    p.h = p.top + rows * p.step + 44;
    if (p.columns == 2) p.listY = p.y + p.h + 8;
    return p;
}

// ---- Typing a name: four rows of keys, and two buttons below them.
enum { Key_Delete = 39, Key_Ok, Key_Cancel, Key_Count };
inline char KeyLetter(int key) { return key >= 0 && key < Key_Delete ? "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-. "[key] : 0; }
inline Area KeyArea(const Area& box, int key, float square)
{
    const float side = 14 * square, w = box.w - 2 * side, step = w / 10;
    const float top = box.y + 122, high = (box.h - 122 - 86) / 4;
    if (key >= Key_Ok) return {box.x + side + (key - Key_Ok) * w * 0.5f + square, box.y + box.h - 80, w * 0.5f - 2 * square, 36};
    return {box.x + side + key % 10 * step + square, top + key / 10 * high + 1, step - 2 * square, high - 3};
}
inline int KeyAt(const Area& box, float square, float x, float y)
{
    for (int key = 0; key < Key_Count; ++key) if (KeyArea(box, key, square).Has(x, y)) return key;
    return -1;
}
// The next key in a direction; from column 0-4 down to OK, from 5-9 to CANCEL.
inline int KeyMove(int key, int up, int side)
{
    if (key >= Key_Ok)
    {
        if (side) return key == Key_Ok ? int(Key_Cancel) : int(Key_Ok);
        const int column = key == Key_Ok ? 2 : 7;
        return up < 0 ? 30 + column : up > 0 ? column : key;
    }
    int row = key / 10, column = key % 10;
    if (up) row += up; else column = (column + side + 10) % 10;
    if (row < 0 || row > 3) return column < 5 ? int(Key_Ok) : int(Key_Cancel);
    return row * 10 + column;
}

struct Typing
{
    bool on = false;
    int number = 0;       // whose name
    char text[kNameLength + 1] = {};
    int key = 0;
    void Begin(int player, const char* name)
    {
        *this = Typing();
        on = true;
        number = player;
        strncpy(text, name, kNameLength);
        text[kNameLength] = 0;
    }
    void Add(int c)
    {
        const char letter = Letter(c);
        const size_t length = strlen(text);
        if (!letter || length >= size_t(kNameLength) || (letter == ' ' && (!length || text[length - 1] == ' '))) return;
        text[length] = letter;
        text[length + 1] = 0;
    }
    void Delete() { const size_t length = strlen(text); if (length) text[length - 1] = 0; }
};

inline void TypingBox(Canvas& canvas, const Area& box, const Typing& typing, const char* hint, float time)
{
    const float s = canvas.square, middle = box.CenterX();
    const Color white = {1, 1, 1}, soft = {0.62f, 0.67f, 0.64f}, &c = kPlayers[typing.number >= 1 && typing.number <= 4 ? typing.number - 1 : 0];
    canvas.Rect(box.x, box.y, box.w, box.h, {0.02f, 0.03f, 0.03f}, 0.95f);
    canvas.Rect(box.x, box.y, box.w, 3, c, 1);
    canvas.Label(middle, box.y + 12, "YOUR NAME", Fit("YOUR NAME", 24, box.w - 20 * s, s), c, 1, true);
    const float cell = (box.w - 28 * s) / kNameLength;
    const int length = int(strlen(typing.text));
    const float blink = 0.35f + 0.65f * (0.5f + 0.5f * sinf(time * 5));
    for (int i = 0; i < kNameLength; ++i)
    {
        const float x = box.x + 14 * s + i * cell;
        canvas.Rect(x + s, box.y + 48, cell - 2 * s, 38, {0.09f, 0.11f, 0.11f}, 1);
        canvas.Rect(x + s, box.y + 84, cell - 2 * s, 2.5f, c, i == length ? blink : i < length ? 1.0f : 0.25f);
        const char letter[2] = {i < length ? typing.text[i] : ' ', 0};
        if (letter[0] != ' ') canvas.Label(x + cell * 0.5f, box.y + 53, letter, 26, white, 1, true);
    }
    char text[48];
    if (length) snprintf(text, sizeof(text), "FOR ALL PLAYERS TO SEE"); else snprintf(text, sizeof(text), "EMPTY: YOU ARE PLAYER %d", typing.number);
    canvas.Label(middle, box.y + 96, text, Fit(text, 16, box.w - 28 * s, s), soft, 1, true);
    for (int key = 0; key < Key_Count; ++key)
    {
        const Area a = KeyArea(box, key, s);
        const bool lit = key == typing.key;
        canvas.Rect(a.x, a.y, a.w, a.h, lit ? Color{0.31f, 0.43f, 0.24f} : Color{0.1f, 0.12f, 0.12f}, 1);
        if (lit) canvas.Rect(a.x, a.y + a.h - 2.5f, a.w, 2.5f, kAccent, 1);
        const char letter[2] = {KeyLetter(key), 0};
        const char* label = key == Key_Ok ? "OK" : key == Key_Cancel ? "CANCEL" : key == Key_Delete ? "DEL" : letter[0] == ' ' ? "SPC" : letter;
        const float size = Fit(label, key >= Key_Ok ? 20.0f : 22.0f, a.w - 2 * s, s);
        canvas.Label(a.CenterX(), a.CenterY() - size * 0.55f, label, size, white, 1, true);
    }
    canvas.Label(middle, box.y + box.h - 32, hint, Fit(hint, 18, box.w - 16 * s, s), soft, 1, true);
}
}
