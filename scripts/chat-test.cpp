// Tests the chat outside the game: g++ -std=c++17 -Wall -ICode scripts/chat-test.cpp -o chat-test && ./chat-test
// "./chat-test draw <width> <height> <what>" prints a picture as drawing commands for scripts/controls-draw.py; what: chat, typing, page, pagepad, 0-3 (corner).
#include "SplitChat.h"
#include <cstdlib>
#include <string>
#include <vector>

using namespace SplitChat;
static int g_failed = 0;
#define CHECK(what) do { if (!(what)) { printf("FAILED line %d: %s\n", __LINE__, #what); ++g_failed; } } while (0)

static std::string Cleaned(const std::string& text) { return Clean(text.c_str()).text; }
static std::string Trip(const std::string& text) { char coded[kCoded]; Encode(Clean(text.c_str()), coded); for (const char* c = coded; *c; ++c) CHECK(*c >= 32 && *c < 127); return Decode(coded).text; }

struct TestHost : Host
{
    bool keyboard = true; int changed = 0; std::string key = "Y";
    bool Keyboard() override { return keyboard; }
    const char* KeyText() override { return key.c_str(); }
    bool SetKey(const char* k, char* text, size_t size) override { if (!strcmp(k, "w")) { snprintf(text, size, "W IS TAKEN"); return false; } key = k; snprintf(text, size, "OK"); ++changed; return true; }
    void Changed() override { ++changed; }
};
struct Recorder : Canvas
{
    struct R { float x, y, w, h; }; std::vector<R> rects; std::vector<std::string> texts; float right = 0; bool print = false;
    void Rect(float x, float y, float w, float h, const Color& c, float a) override { rects.push_back({x, y, w, h}); if (print) printf("R %f %f %f %f %f %f %f %f\n", x, y, w, h, c.r, c.g, c.b, a); }
    void Label(float x, float y, const char* t, float size, const Color& c, float a, bool center) override
    {
        texts.push_back(t); const float w = TextWidth(t, size, square); const float end = center ? x + w / 2 : x + w; if (end > right) right = end;
        if (print) { printf("L %f %f %f %f %f %f %f %d ", x, y, size, c.r, c.g, c.b, a, center ? 1 : 0); for (; *t; ++t) { const unsigned char u = *t; if (u < 128) putchar(u); else { putchar(0xC0 | u >> 6); putchar(0x80 | (u & 63)); } } putchar('\n'); }
    }
    bool Picture(int which, float x, float y, float w, float h) override { if (print) printf("P %d %f %f %f %f\n", which, x, y, w, h); return true; }
};

static void TestText()
{
    CHECK(Cleaned("hello  world ") == "hello world");
    CHECK(Cleaned("a\nPLAYER 1: b\r\t\x1b[31m\x7f") == "aPLAYER 1: b[31m");
    CHECK(Cleaned("$1red $$11x $") == "1red 11x");          // no colour can come out of what is left
    CHECK(Cleaned(std::string(300, 'x')).size() == 96);
    CHECK(Cleaned("\x80\x9f\xa0\xadz") == "z");
    CHECK(Cleaned("   ").empty() && Clean(nullptr).Length() == 0);
    CHECK(Trip("Gr\xfc\xdf" "e ~41 100% \xe9") == "Gr\xfc\xdf" "e ~41 100% \xe9");
    CHECK(Trip(std::string(96, '\xff')) == std::string(96, '\xff'));
    CHECK(std::string(Decode("~0A~24~00~1Bx~").text) == "x");   // what is forbidden is forbidden in this form too
    CHECK(std::string(Decode("~~41 ~4").text) == "A 4" || std::string(Decode("~~41 ~4").text).find('$') == std::string::npos);
    CHECK(Decode(std::string(5000, '~').c_str()).Length() == 0);
    for (int i = 0; i < 20000; ++i)
    {
        std::string junk; for (int n = rand() % 200; n > 0; --n) junk += char(rand() % 256);
        for (const Text& t : {Clean(junk.c_str()), Decode(junk.c_str())}) { CHECK(t.Length() <= 96); for (const char* c = t.text; *c; ++c) CHECK(Letter(static_cast<unsigned char>(*c)) == *c); }
    }
}
static void TestLimit()
{
    Limit l; int sent = 0;
    for (int i = 0; i < 100; ++i) sent += l.Take(10 + i * 0.01f);
    CHECK(sent == 4); CHECK(!l.Free(14.9f)); CHECK(l.Take(15.0f)); CHECK(!l.Take(15.0f)); CHECK(l.Take(15.011f));
    Limit early; CHECK(early.Take(0) && early.Take(0) && early.Take(0) && early.Take(0) && !early.Take(0));
}
static void TestLine()
{
    Line l; for (char c : std::string("helo")) l.Add(c);
    l.Move(-1); l.Add('l'); CHECK(std::string(l.text.text) == "hello" && l.cursor == 4);
    l.Backspace(); l.Delete(); CHECK(std::string(l.text.text) == "hel"); l.Delete(); l.Move(-99); l.Backspace(); l.Delete(); CHECK(std::string(l.text.text) == "el" && l.cursor == 0);
    CHECK(!l.Add('$') && !l.Add(27) && !l.Add('\n') && !l.Add(0x416) && l.Add(0xe4));
    l.Move(99); for (int i = 0; i < 200; ++i) l.Add('x'); CHECK(l.text.Length() == 96 && l.cursor == 96 && !l.Add('y'));
}
static void TestLogAndSettings()
{
    Log log; Settings s;
    CHECK(Visible(log, s, false, 5) == 0 && Visible(log, s, true, 5) == 1);
    for (int i = 0; i < 9; ++i) log.Add(i % 4 + 1, "A", Clean(std::to_string(i).c_str()), 100);
    log.Add(5, "A", Clean("no"), 200); log.Add(1, "A", Clean("$"), 200);
    CHECK(log.count == 6 && std::string(log.messages[5].text.text) == "8" && std::string(log.messages[0].text.text) == "3" && log.last == 100);
    CHECK(Visible(log, s, false, 105.9f) == 1 && Visible(log, s, false, 106.3f) < 1 && Visible(log, s, false, 107) == 0);
    log.Add(1, "A", Clean("new"), 200); CHECK(Visible(log, s, false, 201) == 1);
    s.hide = false; CHECK(Visible(log, s, false, 9999) == 1);
    s.corner = TopRight; s.opacity = 30; strcpy(s.key, "u");
    char text[128]; Write(s, text); Settings r = Read(text); CHECK(r.corner == TopRight && r.opacity == 30 && !r.hide && !strcmp(r.key, "u"));
    r = Read("key\ncorner 99\nopacity -5\nhide 7\nrubbish"); CHECK(r.corner == 3 && r.opacity == 20 && r.hide); r = Read(""); CHECK(r.opacity == 80 && !r.key[0]);
}
static const int kSizes[][2] = {{1920, 1080}, {960, 540}, {1920, 540}, {960, 1080}, {1280, 400}, {1080, 640}, {3440, 1440}, {1720, 720}};
static void TestPlaces()
{
    for (const auto& size : kSizes) for (int corner = 0; corner < 4; ++corner) for (int typing = 0; typing < 2; ++typing) for (int raised = 0; raised < 2; ++raised)
    {
        Recorder c; c.square = size[1] * 800.0f / (size[0] * 600.0f);
        Log log; for (int i = 0; i < 6; ++i) log.Add(i % 4 + 1, "ABCDEFGHIJKL", Clean(i % 2 ? "short" : std::string(96, 'W').c_str()), 0);
        Line line; for (int i = 0; i < 96; ++i) line.Add('x');
        Settings s; s.corner = corner; View v; v.log = &log; v.line = typing ? &line : nullptr; v.frame.raised = raised != 0;
        const Area a = Draw(c, v, s);
        CHECK(a.h > 0 && a.h <= kMostHigh + 1);
        CHECK(a.x >= 0 && a.x + a.w <= 800 && a.y >= 30);
        if (corner == BottomLeft) CHECK(a.y + a.h <= 450);        // the radar begins at 453
        if (corner == BottomRight) CHECK(a.y + a.h <= 484);       // the ammunition at 489
        if (raised) CHECK(a.y + a.h <= 370);                      // the DOWN panel at 376
        for (const auto& r : c.rects) CHECK(r.x >= a.x - 0.1f && r.x + r.w <= a.x + a.w + 0.1f && r.y >= a.y - 0.1f && r.y + r.h <= a.y + a.h + 0.1f);
        CHECK(c.right <= a.x + a.w + 1);
    }
    Recorder c; Log log; View v; v.log = &log; CHECK(Draw(c, v, Settings()).h == 0 && c.rects.empty());
    const Rows r = Wrap("one two three four", 7, 9); CHECK(r.count == 3 && r.length[0] == 7 && r.from[1] == 8 && r.length[1] == 5);
    const Rows w = Wrap(std::string(96, 'x').c_str(), 20, 40); int all = 0; for (int i = 0; i < w.count; ++i) all += w.length[i]; CHECK(all == 96);
}
static void TestPage()
{
    for (const auto& size : kSizes) for (int keyboard = 0; keyboard < 2; ++keyboard)
    {
        Settings s; TestHost h; h.keyboard = keyboard != 0; Page p; float now = 1; Recorder c; c.square = size[1] * 800.0f / (size[0] * 600.0f);
        auto go = [&](Input in) { p.Update(in, now += 0.2f); };
        p.Open(&s, &h, 2, "BO", now); p.Draw(c);
        const Area pic = p.PictureArea(); CHECK(pic.x >= 0 && pic.x + pic.w <= 800);
        CHECK(fabsf(pic.w * 0.5625f / c.square - pic.h) < 1);     // 16:9 on the screen
        for (int i = keyboard ? 0 : 1; i < Row_Count; ++i) { const Area a = p.RowArea(i); CHECK(a.w > 100 && a.y + a.h <= 568 && a.x + a.w <= 800); CHECK(a.y >= pic.y + pic.h || a.x + a.w <= pic.x); }
        CHECK(p.Selected() == (keyboard ? Row_Key : Row_Corner));
        Input down; down.up = 1; Input right; right.side = 1; Input left; left.side = -1; Input ok; ok.accept = true; Input esc; esc.back = true;
        if (keyboard)
        {
            go(ok); CHECK(p.WantsKey()); Input k; k.key = "w"; go(k); CHECK(p.WantsKey() && h.key == "Y"); k.key = "u"; go(k); CHECK(!p.WantsKey() && h.key == "u");
            go(ok); go(esc); CHECK(!p.WantsKey() && p.IsOpen()); go(down);
        }
        go(left); CHECK(s.corner == TopRight); go(right); CHECK(s.corner == BottomLeft);
        go(down); for (int i = 0; i < 20; ++i) go(left); CHECK(s.opacity == 20); for (int i = 0; i < 20; ++i) go(right); CHECK(s.opacity == 100); go(ok); CHECK(s.opacity == 20);
        go(down); go(right); CHECK(!s.hide); go(ok); CHECK(s.hide);
        Input click; click.click = true; click.x = pic.x + pic.w * 0.9f; click.y = pic.y + 5; go(click); CHECK(s.corner == TopRight);
        const Area o = p.RowArea(Row_Opacity); click.x = o.x + o.w * 0.9f; click.y = o.CenterY(); go(click); CHECK(s.opacity == 30);
        const Area r = p.RowArea(Row_Reset); click.x = r.CenterX(); click.y = r.CenterY(); go(click); CHECK(s.opacity == 80 && s.corner == 0);
        CHECK(h.changed > 10); go(down); CHECK(p.Selected() == Row_Back); go(ok); CHECK(!p.IsOpen());
    }
}
static void TestLobby()
{
    LobbyLine l[8];
    CHECK(ReadLines("3 1 hi there\n4 2 ~E4~0A$\n5 9 no\nend\n", l) == 2 && l[0].id == 3 && l[1].place == 2 && std::string(l[1].text.text) == "\xe4");
    CHECK(ReadLines("3 1 hi\n", l) == 0 && ReadLines("", l) == 0 && ReadLines("x\n1 1\nend", l) == 0);
}
int main(int count, char** args)
{
    if (count > 4 && !strcmp(args[1], "draw"))
    {
        Recorder c; c.print = true; const float w = float(atof(args[2])), h = float(atof(args[3])); c.square = h * 800 / (w * 600); const std::string what = args[4];
        Settings s; TestHost host; host.keyboard = what != "pagepad";
        if (what.substr(0, 4) == "page") { s.corner = count > 5 ? atoi(args[5]) : 0; Page p; p.Open(&s, &host, 1, "VORTEX", 1); p.Draw(c); p.Draw(c); return 0; }
        c.Picture(2, 0, 0, 800, 600);
        Log log; log.Add(1, "VORTEX", Clean("Tank on the hill, who has rockets?"), 0); log.Add(3, "SAM", Clean("Me. Give me ten seconds, I come around from the river side and then we go in together"), 0); log.Add(2, "J\xf6RG", Clean("ok"), 0);
        Line line; for (char ch : std::string("Gr\xfc\xdf" "e, wait for the car")) line.Add(static_cast<unsigned char>(ch));
        View v; v.log = &log; v.number = 1; if (what == "typing") v.line = &line; else if (what != "chat") s.corner = atoi(what.c_str());
        Draw(c, v, s); return 0;
    }
    TestText(); TestLimit(); TestLine(); TestLogAndSettings(); TestPlaces(); TestPage(); TestLobby();
    printf(g_failed ? "chat-test: %d FAILED\n" : "chat-test: all OK\n", g_failed);
    return g_failed ? 1 : 0;
}
