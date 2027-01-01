#pragma once

#include "SplitArt.h"

// The text chat of online co-op: what a message may hold, the line in which one is typed, who may write how often, the
// messages on the screen, the player's settings and their page. No engine types, so all of it can be drawn and tested
// outside the game (scripts/chat-test.cpp). SplitChat.cpp puts it into the game.
//
// A message is made of Latin letters, one byte each (ISO 8859-1): the game's font has no others. Between PCs and in files
// it travels as plain ASCII, everything else as ~XX. Whatever arrives is cleaned again, whoever sent it.
namespace SplitChat
{
using SplitArt::Area;
using SplitArt::Canvas;
using SplitArt::Color;
using SplitArt::Fit;
using SplitArt::TextWidth;

const int kLength = 96;              // characters of a message
const int kMany = 4;                 // messages in kWhile seconds, each player
const float kWhile = 5;
const float kHideAfter = 6, kFade = 0.6f;
const int kCoded = kLength * 3 + 1;  // room for a message as it travels

struct Text { char text[kLength + 1] = {}; int Length() const { return int(strlen(text)); } };

// A character as a message can have it, or 0. Control characters end or break lines, and $ begins a colour in the game's texts.
inline char Letter(unsigned c)
{
    if (c == '$' || c < 32 || (c > 126 && c < 161) || c == 173 || c > 255) return 0;
    return char(static_cast<unsigned char>(c));
}
inline int Hex(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }

// Single spaces, none at the ends, 96 characters, no character that is not allowed.
inline Text Clean(const char* text, size_t most = 1024)
{
    Text clean;
    int length = 0;
    for (size_t i = 0; text && i < most && text[i] && length < kLength; ++i)
    {
        const char c = Letter(static_cast<unsigned char>(text[i]));
        if (!c || (c == ' ' && (!length || clean.text[length - 1] == ' '))) continue;
        clean.text[length++] = c;
    }
    while (length && clean.text[length - 1] == ' ') --length;
    clean.text[length] = 0;
    return clean;
}
inline void Encode(const Text& text, char (&coded)[kCoded])
{
    int length = 0;
    for (const char* c = text.text; *c; ++c)
    {
        const unsigned char u = static_cast<unsigned char>(*c);
        if (u > 32 && u < 127 && u != '~') coded[length++] = *c;
        else if (u == ' ') coded[length++] = ' ';
        else { coded[length++] = '~'; coded[length++] = "0123456789ABCDEF"[u >> 4]; coded[length++] = "0123456789ABCDEF"[u & 15]; }
    }
    coded[length] = 0;
}
inline Text Decode(const char* coded)
{
    char plain[1025];
    size_t length = 0;
    for (size_t i = 0; coded && i < 1024 && coded[i]; ++i)
    {
        if (coded[i] != '~') { plain[length++] = coded[i]; continue; }
        const int high = Hex(coded[i + 1]), low = high < 0 ? -1 : Hex(coded[i + 2]);
        if (low < 0) continue;
        // A zero would end the text here: left out like every other control character.
        if (high * 16 + low) plain[length++] = char(static_cast<unsigned char>(high * 16 + low));
        i += 2;
    }
    plain[length] = 0;
    return Clean(plain, length);
}

// Four messages in five seconds.
struct Limit
{
    float at[kMany];
    Limit() { for (float& a : at) a = -1000; }
    bool Free(float now) const { return now - at[0] >= kWhile || now < at[0]; }
    bool Take(float now)
    {
        if (!Free(now)) return false;
        for (int i = 1; i < kMany; ++i) at[i - 1] = at[i];
        at[kMany - 1] = now;
        return true;
    }
};

// ---- The line that is typed
struct Line
{
    Text text;
    int cursor = 0;
    bool Add(unsigned c)
    {
        const char letter = Letter(c);
        const int length = text.Length();
        if (!letter || length >= kLength) return false;
        memmove(text.text + cursor + 1, text.text + cursor, length - cursor + 1);
        text.text[cursor++] = letter;
        return true;
    }
    void Delete()
    {
        const int length = text.Length();
        if (cursor < length) memmove(text.text + cursor, text.text + cursor + 1, length - cursor);
    }
    void Backspace() { if (cursor > 0) { --cursor; Delete(); } }
    void Move(int by) { const int to = cursor + by, length = text.Length(); cursor = to < 0 ? 0 : to > length ? length : to; }
};

// ---- The messages
struct Message { int number = 0; char name[16] = {}; Text text; };   // number: the player, 1-4
struct Log
{
    enum { Kept = 6 };
    Message messages[Kept];
    int count = 0;
    float last = -1000;              // when the newest one came
    void Add(int number, const char* name, const Text& text, float now)
    {
        if (number < 1 || number > 4 || !text.text[0]) return;
        if (count == Kept) { for (int i = 1; i < Kept; ++i) messages[i - 1] = messages[i]; --count; }
        Message& message = messages[count++];
        message.number = number;
        snprintf(message.name, sizeof(message.name), "%s", name);
        message.text = text;
        last = now;
    }
};

// ---- The settings of a player
enum Corner { BottomLeft, BottomRight, TopLeft, TopRight, CornerCount };
inline const char* CornerName(int corner) { static const char* const names[] = {"BOTTOM LEFT", "BOTTOM RIGHT", "TOP LEFT", "TOP RIGHT"}; return names[corner & 3]; }
struct Settings
{
    char key[24] = "";               // by the game's name; "" = the game's own chat key, "none" = no key
    int corner = BottomLeft;
    int opacity = 80;                // 20-100 %
    bool hide = true;
};
inline int Within(int value, int least, int most) { return value < least ? least : value > most ? most : value; }
inline void Write(const Settings& s, char (&text)[128]) { snprintf(text, sizeof(text), "key %s\ncorner %d\nopacity %d\nhide %d\n", s.key[0] ? s.key : "standard", s.corner, s.opacity, s.hide ? 1 : 0); }
inline Settings Read(const char* text)
{
    Settings s;
    for (const char* line = text; line && *line; )
    {
        char word[24] = "";
        int value = 0;
        if (sscanf(line, "key %23s", word) == 1) snprintf(s.key, sizeof(s.key), "%s", strcmp(word, "standard") ? word : "");
        else if (sscanf(line, "corner %d", &value) == 1) s.corner = Within(value, 0, CornerCount - 1);
        else if (sscanf(line, "opacity %d", &value) == 1) s.opacity = Within(value, 20, 100);
        else if (sscanf(line, "hide %d", &value) == 1) s.hide = value != 0;
        line = strchr(line, '\n');
        if (line) ++line;
    }
    return s;
}

// How visible the messages are, 0..1: by their age, not by the opacity.
inline float Visible(const Log& log, const Settings& s, bool typing, float now)
{
    if (typing) return 1;
    if (!log.count) return 0;
    if (!s.hide || now < log.last) return 1;
    const float over = now - log.last - kHideAfter;
    return over <= 0 ? 1 : over >= kFade ? 0 : 1 - over / kFade;
}

// ---- Drawing
// Splits a message into rows of whole words. first: letters that fit beside the name, other: in the rows below.
struct Rows { int from[8], length[8], count = 0; };
inline Rows Wrap(const char* text, int first, int other)
{
    Rows rows;
    const int length = int(strlen(text));
    int at = 0;
    while (at < length && rows.count < 8)
    {
        const int room = rows.count ? other : first;
        int take = length - at;
        if (take > room)
        {
            take = room;
            while (take > 0 && text[at + take] != ' ') --take;
            if (take <= 0)
            {
                // A word that is too long: broken, unless it fits into the next row.
                int word = 0;
                while (at + word < length && text[at + word] != ' ') ++word;
                take = !rows.count && word <= other ? 0 : room;
            }
        }
        rows.from[rows.count] = at;
        rows.length[rows.count++] = take;
        at += take;
        while (at < length && text[at] == ' ') ++at;
    }
    return rows;
}

// Where it may be: above the radar, above the weapon and energy, and away from the top edge. raised: something of ours
// (the DOWN panel, the respawn line) has the middle of the view. All in units of 600 from the top.
struct Frame { bool raised = false, vote = false; };   // vote: the line of the skip vote stands above the radar
const float kWide = 330, kText = 15, kRow = 18;
inline float Width(float square) { const float w = kWide * square; return w > 560 ? 560 : w; }
inline float Edge(float square) { return 14 * square; }
inline float Bottom(int corner, const Frame& frame) { return frame.raised ? 366.0f : frame.vote ? 418.0f : corner == BottomRight ? 470.0f : 444.0f; }
const float kTop = 40, kMostHigh = 210;

struct View
{
    const Log* log = nullptr;
    const Line* line = nullptr;      // it is being typed
    int number = 1;                  // of the player who types
    const char* note = "";           // instead of the help below the line
    float visible = 1;               // Visible()
    float time = 0;
    Frame frame;
};
// Draws into one of the corners, or into an area (the lobby, the waiting screen). Returns what it took.
inline Area Draw(Canvas& canvas, const View& view, const Settings& s, const Area* fixed = nullptr)
{
    const float sq = canvas.square, w = fixed ? fixed->w : Width(sq), letter = kText * 0.5f * sq, pad = 8 * sq;
    const int across = int((w - 2 * pad) / letter);
    const float alpha = view.visible * s.opacity / 100.0f;
    Area area;
    if (alpha <= 0 || (!view.line && (!view.log || !view.log->count)) || across < 20) return area;

    // The typed line: two or more rows when it is long, the cursor always among them.
    const int rowsTyped = view.line ? (view.line->text.Length() + across - 2) / (across - 2) + (view.line->text.Length() ? 0 : 1) : 0;
    const float typed = view.line ? rowsTyped * kRow + 24 : 0;
    const float most = fixed ? fixed->h : kMostHigh;
    // The newest messages that have room.
    Rows rows[Log::Kept];
    int from = view.log ? view.log->count : 0;
    float high = 0;
    while (from > 0)
    {
        const Message& message = view.log->messages[from - 1];
        rows[from - 1] = Wrap(message.text.text, across - int(strlen(message.name)) - 2, across - 2);
        const float more = rows[from - 1].count * kRow;
        if (high + more + typed + 10 > most && high + typed > 0) break;
        high += more;
        --from;
    }
    const float h = high + (high > 0 ? 8 : 0) + typed;
    const int corner = s.corner;
    area.w = w;
    area.h = h;
    if (fixed) { area.x = fixed->x; area.y = fixed->y + fixed->h - h; }
    else
    {
        area.x = corner == BottomRight || corner == TopRight ? 800 - Edge(sq) - w : Edge(sq);
        area.y = corner == TopLeft || corner == TopRight ? kTop : Bottom(corner, view.frame) - h;
    }
    const float ink = view.visible * (0.45f + 0.55f * s.opacity / 100.0f);   // the letters stay readable on a faint box
    const Color dark = {0.02f, 0.03f, 0.03f}, white = {0.93f, 0.95f, 0.93f}, black = {0, 0, 0};
    canvas.Rect(area.x, area.y, w, h, dark, fixed ? 1 : 0.62f * alpha);
    canvas.Rect(area.x, area.y, w, 1.5f, SplitArt::kAccent, 0.55f * alpha);
    const float shadow = 1;
    auto write = [&](float x, float y, const char* text, float size, const Color& c)
    {
        canvas.Latin(x + shadow * sq, y + shadow, text, size, black, 0.75f * ink);
        canvas.Latin(x, y, text, size, c, ink);
    };
    float y = area.y + 4;
    char part[kLength + 2];
    for (int m = from; view.log && m < view.log->count; ++m)
    {
        const Message& message = view.log->messages[m];
        const Color& c = SplitArt::kPlayers[(message.number - 1) & 3];
        // The bar in the player's colour runs beside all rows of a message: nobody can write a line that looks like another's.
        canvas.Rect(area.x, y, 3 * sq, rows[m].count * kRow - 2, c, ink);
        snprintf(part, sizeof(part), "%s:", message.name);
        write(area.x + pad, y, part, kText, SplitArt::Mix(c, {1, 1, 1}, 0.2f));
        for (int r = 0; r < rows[m].count; ++r, y += kRow)
        {
            memcpy(part, message.text.text + rows[m].from[r], rows[m].length[r]);
            part[rows[m].length[r]] = 0;
            if (part[0]) write(area.x + pad + (r ? 2 : strlen(message.name) + 2) * letter, y, part, kText, white);
        }
    }
    if (!view.line) return area;
    y = area.y + h - typed;
    const Color& c = SplitArt::kPlayers[(view.number - 1) & 3];
    canvas.Rect(area.x, y, w, typed, {0.05f, 0.07f, 0.06f}, 0.9f);   // what one types is always readable
    canvas.Rect(area.x, y, w, 1.5f, c, 1);
    const int a = across - 2, length = view.line->text.Length(), cursor = view.line->cursor;
    canvas.Latin(area.x + pad, y + 3, ">", kText, c, 1);
    for (int r = 0; r < rowsTyped; ++r)
    {
        const int start = r * a, take = Within(length - start, 0, a);
        memcpy(part, view.line->text.text + start, take);
        part[take] = 0;
        if (take) canvas.Latin(area.x + pad + 2 * letter, y + 3 + r * kRow, part, kText, {1, 1, 1}, 1);
    }
    // At the end of a full row the cursor stands behind its last letter.
    int at = cursor / a, column = cursor % a;
    if (at >= rowsTyped) { at = rowsTyped - 1; column = a; }
    if (fmodf(view.time, 1.0f) < 0.6f) canvas.Rect(area.x + pad + (2 + column) * letter - 0.5f * sq, y + 3 + at * kRow, 1.5f * sq, 15, c, 1);
    char count[16];
    snprintf(count, sizeof(count), "%d/%d", length, kLength);
    const float below = y + rowsTyped * kRow + 6, countW = TextWidth(count, 12, sq);
    const char* help = *view.note ? view.note : "ENTER  SEND     ESC  CANCEL";
    canvas.Latin(area.x + pad, below, help, Fit(help, 12, w - 3 * pad - countW, sq), *view.note ? Color{1, 0.75f, 0.45f} : Color{0.68f, 0.73f, 0.7f}, 1);
    canvas.Latin(area.x + w - pad - countW, below, count, 12, length >= kLength ? Color{1, 0.55f, 0.4f} : Color{0.68f, 0.73f, 0.7f}, 1);
    return area;
}

// ---- The page CHAT of the pause menu
struct Host
{
    virtual ~Host() {}
    virtual bool Keyboard() = 0;                        // this player has one: the row CHAT KEY is there
    virtual const char* KeyText() = 0;                  // the key as the player reads it
    // Takes a key by the game's name. False: why not, in text.
    virtual bool SetKey(const char* key, char* text, size_t size) = 0;
    virtual void Changed() = 0;                         // to be kept
};
struct Input
{
    int up = 0, side = 0;
    bool accept = false, back = false, click = false;
    float x = 0, y = 0;
    const char* key = nullptr;                          // while a key is awaited
};
enum Row { Row_Key, Row_Corner, Row_Opacity, Row_Hide, Row_Reset, Row_Back, Row_Count };

// The picture is a view of 16:9 in small.
struct Small : Canvas
{
    Canvas& on;
    Area area;
    Small(Canvas& canvas, const Area& a) : on(canvas), area(a) { square = 0.75f; }
    void Rect(float x, float y, float w, float h, const Color& c, float a) override { on.Rect(area.x + x * area.w / 800, area.y + y * area.h / 600, w * area.w / 800, h * area.h / 600, c, a); }
    void Label(float x, float y, const char* text, float size, const Color& c, float a, bool center) override { on.Label(area.x + x * area.w / 800, area.y + y * area.h / 600, text, size * area.h / 600, c, a, center); }
    void Latin(float x, float y, const char* text, float size, const Color& c, float a) override { on.Latin(area.x + x * area.w / 800, area.y + y * area.h / 600, text, size * area.h / 600, c, a); }
};

class Page
{
public:
    void Open(Settings* settings, Host* host, int player, const char* name, float now)
    {
        *this = Page();
        m_open = true;
        m_settings = settings;
        m_host = host;
        m_player = player;
        snprintf(m_name, sizeof(m_name), "%s", name);
        m_row = host->Keyboard() ? Row_Key : Row_Corner;
        m_shownAt = m_now = now;
    }
    void Close() { m_open = false; }
    bool IsOpen() const { return m_open; }
    bool WantsKey() const { return m_open && m_waits; }
    int Selected() const { return m_row; }
    bool Has(int row) const { return row != Row_Key || m_host->Keyboard(); }

    void Update(const Input& in, float now)
    {
        if (!m_open) return;
        m_now = now;
        if (m_waits)
        {
            if (in.back || now - m_waitsFrom > 10) { m_waits = false; return; }
            if (!in.key || now - m_waitsFrom < 0.1f) return;
            char text[96] = "";
            m_bad = !m_host->SetKey(in.key, text, sizeof(text));
            snprintf(m_message, sizeof(m_message), "%s", text);
            m_waits = m_bad;                            // the next key can be tried at once
            m_waitsFrom = now;
            return;
        }
        if (in.back) { m_open = false; return; }
        if (in.up) do m_row = (m_row + in.up + Row_Count) % Row_Count; while (!Has(m_row));
        int side = in.side;
        bool accept = in.accept;
        if (in.click)
        {
            bool on = false;
            for (int row = 0; row < Row_Count && !on; ++row)
            {
                const Area area = RowArea(row);
                if (!Has(row) || !area.Has(in.x, in.y)) continue;
                on = true;
                m_row = row;
                if (row == Row_Corner || row == Row_Opacity || row == Row_Hide) side = in.x < area.CenterX() ? -1 : 1; else accept = true;
            }
            // A click into the picture: that corner.
            const Area picture = PictureArea();
            if (!on && picture.Has(in.x, in.y))
            {
                m_row = Row_Corner;
                Set(m_settings->corner, (in.y < picture.CenterY() ? TopLeft : BottomLeft) + (in.x < picture.CenterX() ? 0 : 1));
            }
        }
        if (!side && !accept) return;
        m_message[0] = 0;
        switch (m_row)
        {
        case Row_Key: if (accept) { m_waits = true; m_waitsFrom = now; m_bad = false; } break;
        case Row_Corner: Set(m_settings->corner, (m_settings->corner + (side ? side : 1) + CornerCount) % CornerCount); break;
        case Row_Opacity: Set(m_settings->opacity, accept && !side && m_settings->opacity == 100 ? 20 : Within(m_settings->opacity + (side < 0 ? -10 : 10), 20, 100)); break;
        case Row_Hide: m_settings->hide = !m_settings->hide; Set(m_hides, m_hides + 1); break;
        case Row_Reset:
            if (!accept) break;
            *m_settings = Settings();
            snprintf(m_message, sizeof(m_message), "%s", "ALL CHAT SETTINGS ARE STANDARD AGAIN");
            m_bad = false;
            Set(m_hides, m_hides + 1);
            break;
        case Row_Back: if (accept) m_open = false; break;
        }
    }
    // For the next frame's clicks the places of the last one count.
    void Draw(Canvas& canvas)
    {
        const float sq = canvas.square;
        m_square = sq;
        const Color& c = SplitArt::kPlayers[(m_player - 1) & 3];
        const Color white = {1, 1, 1}, dim = {0.62f, 0.67f, 0.64f};
        canvas.Rect(0, 0, 800, 600, {0.02f, 0.03f, 0.03f}, 0.94f);
        canvas.Rect(0, 0, 800, 3, c, 1);
        canvas.Label(400, 10, "CHAT", 24, SplitArt::kAccent, 1, true);
        // The picture, and in it the chat exactly as the view will have it.
        const Area p = PictureArea();
        canvas.Rect(p.x - 2 * sq, p.y - 2, p.w + 4 * sq, p.h + 4, SplitArt::Mix({0, 0, 0}, SplitArt::kAccent, 0.5f), 1);
        if (!canvas.Picture(2, p.x, p.y, p.w, p.h)) canvas.Rect(p.x, p.y, p.w, p.h, {0.16f, 0.24f, 0.15f}, 1);
        Log log;
        log.Add(m_player, m_name, Clean("I take the left side of the beach"), 0);
        log.Add(m_player % 4 + 1, "ALEX", Clean("Ok, I drive. Get in!"), 0);
        log.Add((m_player + 1) % 4 + 1, "SAM", Clean("Wait for me"), 0);
        View view;
        view.log = &log;
        // With AUTO-HIDE the sample fades out after its six seconds too, and a new one comes a moment later.
        const float age = m_settings->hide ? fmodf(m_now - m_shownAt < 0 ? 0 : m_now - m_shownAt, kHideAfter + kFade + 1.4f) : 0;
        view.visible = Visible(log, *m_settings, false, age);
        Small small(canvas, p);
        SplitChat::Draw(small, view, *m_settings);
        for (int row = 0; row < Row_Count; ++row)
        {
            if (!Has(row)) continue;
            const Area a = RowArea(row);
            const bool on = row == m_row;
            canvas.Rect(a.x, a.y, a.w, a.h, on ? Color{0.22f, 0.30f, 0.17f} : Color{0.08f, 0.1f, 0.1f}, 0.95f);
            if (on) canvas.Rect(a.x, a.y, 4 * sq, a.h, SplitArt::kAccent, 1);
            char text[64];
            RowText(row, text, sizeof(text));
            const float size = Fit(text, 19, a.w - 20 * sq, sq);
            canvas.Label(a.CenterX(), a.CenterY() - size * 0.55f, text, size, white, 1, true);
        }
        const char* hint = m_waits && !m_message[0] ? "PRESS THE NEW KEY      ESC  CANCEL" : m_message[0] ? m_message :
            m_host->Keyboard() ? "ARROWS + ENTER, OR CLICK      ESC  BACK" : nullptr;
        const SplitButtons::Hint pad("UP / DOWN  CHOOSE      LEFT / RIGHT  CHANGE      {B}  BACK");
        if (!hint) hint = pad;
        canvas.Label(400, 572, hint, Fit(hint, 17, 780, sq), m_message[0] ? m_bad ? Color{1, 0.6f, 0.45f} : Color{1, 0.93f, 0.75f} : m_waits ? white : dim, 1, true);
    }
    void RowText(int row, char* text, size_t size) const
    {
        switch (row)
        {
        case Row_Key: snprintf(text, size, "CHAT KEY   %s", m_waits ? "..." : m_host->KeyText()); break;
        case Row_Corner: snprintf(text, size, "PLACE   <  %s  >", CornerName(m_settings->corner)); break;
        case Row_Opacity: snprintf(text, size, "OPACITY   <  %d %%  >", m_settings->opacity); break;
        case Row_Hide: snprintf(text, size, "AUTO-HIDE   <  %s  >", m_settings->hide ? "ON" : "OFF"); break;
        case Row_Reset: snprintf(text, size, "STANDARD SETTINGS"); break;
        default: snprintf(text, size, "BACK"); break;
        }
    }
    // Beside each other in a wide view, else the picture above and the rows below it in two columns.
    Area PictureArea() const
    {
        const bool beside = m_square < 0.55f;
        float w = beside ? 500.0f : 772.0f, h = w * 0.5625f / m_square;
        const float most = beside ? 510.0f : 408.0f;
        if (h > most) { h = most; w = h * m_square / 0.5625f; }
        return beside ? Area{786 - w, 44, w, h} : Area{400 - w * 0.5f, 42, w, h};
    }
    Area RowArea(int row) const
    {
        const Area p = PictureArea();
        const int first = m_host->Keyboard() ? 0 : 1, at = row - first;
        if (m_square < 0.55f) return {14, 44 + at * 46.0f, p.x - 28, 40};
        if (m_square > 1.1f) return {14, p.y + p.h + 14 + at * 36.0f, 772, 31};
        return {14 + at % 2 * 389.0f, p.y + p.h + 10 + at / 2 * 35.0f, 383, 31};
    }
    void Describe(char* text, size_t size) const
    {
        char item[64] = "";
        if (m_open) RowText(m_row, item, sizeof(item));
        snprintf(text, size, "open=%d row=%d waits=%d corner=%d opacity=%d hide=%d item=%s message=%s", m_open ? 1 : 0, m_row, m_waits ? 1 : 0, m_open ? m_settings->corner : 0, m_open ? m_settings->opacity : 0,
            m_open && m_settings->hide ? 1 : 0, item, m_message);
    }

private:
    void Set(int& what, int value)
    {
        const bool changed = what != value;
        what = value;
        if (!changed) return;
        m_shownAt = m_now;                              // the sample is there again at every change
        m_host->Changed();
    }
    Settings* m_settings = nullptr;
    Host* m_host = nullptr;
    int m_player = 1, m_row = 0, m_hides = 0;
    char m_name[16] = {};
    char m_message[96] = {};
    bool m_open = false, m_waits = false, m_bad = false;
    float m_waitsFrom = 0, m_now = 0, m_shownAt = 0, m_square = 0.75f;
};

// ---- The lobby's messages, between the menu and the launcher: "<number> <place> <text>" a line, with "end" at the end.
struct LobbyLine { unsigned id = 0; int place = 0; Text text; };
inline int ReadLines(const char* file, LobbyLine (&lines)[8])
{
    int count = 0;
    for (const char* line = file; line && *line; )
    {
        if (!strncmp(line, "end", 3)) return count;
        unsigned id = 0;
        int place = 0, from = 0;
        const char* end = strchr(line, '\n');
        if (count < 8 && end && sscanf(line, "%u %d %n", &id, &place, &from) == 2 && from && line + from < end && place >= 1 && place <= 4)
        {
            char coded[kCoded + 2] = {};
            size_t length = size_t(end - line) - from;
            if (length > sizeof(coded) - 1) length = sizeof(coded) - 1;
            memcpy(coded, line + from, length);
            lines[count].id = id;
            lines[count].place = place;
            lines[count].text = Decode(coded);
            if (lines[count].text.text[0]) ++count;
        }
        line = end ? end + 1 : nullptr;
    }
    return 0;   // only half written
}
}
