// Tests the players' own controls outside the game: g++ -std=c++17 -Wall -ICode scripts/controls-test.cpp -o controls-test && ./controls-test
// "./controls-test draw <width> <height> <what>" prints the page as drawing commands (scripts/controls-draw.py makes a picture of them).
#include "SplitControlsPage.h"
#include <cassert>
#include <string>
#include <vector>

using namespace SplitControlsPage;

static int g_failed = 0;
#define CHECK(what) do { if (!(what)) { printf("FAILED line %d: %s\n", __LINE__, #what); ++g_failed; } } while (0)

struct TestHost : Host
{
    int look = 40, changed = 0; bool invert = false;
    std::vector<std::string> keys = {"w", "s", "space"};
    int Look() override { return look; }
    void SetLook(int v) override { look = v; }
    bool Invert() override { return invert; }
    void SetInvert(bool on) override { invert = on; }
    bool AimHold() override { return false; }
    void SetNames(int style) override { Current() = style; }
    void Rumble() override {}
    void Changed() override { ++changed; }
    int Keys() override { return int(keys.size()); }
    const char* KeyLabel(int row) override { static const char* const l[] = {"FORWARD", "BACK", "JUMP"}; return l[row]; }
    const char* KeyText(int row) override { return keys[row].c_str(); }
    int KeyOwner(int, const char* key) override { for (size_t i = 0; i < keys.size(); ++i) if (keys[i] == key) return int(i); return -1; }
    void BindKey(int row, const char* key, bool swap) override { const std::string k = key; const int o = KeyOwner(row, key); if (swap && o >= 0) keys[o] = keys[row]; keys[row] = k; }
};
struct NoKeys : TestHost { int Keys() override { return 0; } };

static Raw Pad(std::initializer_list<int> buttons)
{
    Raw raw;
    for (int b : buttons) { if (b == LT) raw.lt = 255; else if (b == RT) raw.rt = 255; else raw.buttons |= Mask(b); }
    return raw;
}
static bool Same(const Raw& a, const Raw& b) { return !memcmp(&a, &b, sizeof(a)); }

struct Player
{
    Page page; Controls controls; NoKeys host; float now = 1; Input in;
    Player() { in.connected = true; page.Open(&controls, &host, 1, false, now); Frame(); }
    void Frame(int count = 1) { for (int i = 0; i < count; ++i) { now += 0.05f; page.Update(in, now); } }
    void Tap(int button, int frames = 2) { in.raw = Pad({button}); Frame(frames); in.raw = Raw(); Frame(2); }
    void Go(int function) { while (page.Function() != function) Tap(Down); }
};

static void TestMapper()
{
    Controls c;
    CHECK(c.Plain());
    Mapper m;
    // The standard hands every button on as it is, on foot and in vehicles.
    for (int context : {Foot, Vehicle})
        for (int b = 0; b < Button_Count; ++b)
        {
            if (b == Right || (context == Vehicle && b == Left)) continue;   // free in the standard
            m.Reset();
            CHECK(Same(m.Update(Pad({b}), c, context, false, 1000).pad, Pad({b})));
            CHECK(Same(m.Update(Pad({b}), c, context, false, 2000).pad, Pad({b})));
            CHECK(Same(m.Update(Raw(), c, context, false, 2016).pad, Raw()));
        }
    // Every layout: no button twice, BACK and START untouched.
    for (int l = 0; l < Layout_Count; ++l)
    {
        Controls d; d.SetLayout(l);
        CHECK(d.HasLayout(l));
        for (int f = 0; f < F_Count; ++f) { CHECK(d.slots[f].button < 0 || Assignable(d.slots[f].button)); if (d.slots[f].button >= 0) CHECK(d.Find(Of(f).context, d.slots[f].button, d.slots[f].gesture) == f); }
        for (int f : {F_Fire, F_Aim, F_Use, F_Jump, F_Crouch, F_Sprint, F_Melee, F_Grenade, F_Binoculars, F_SuitMenu, F_FireMode, F_VFire, F_VAim, F_VExit, F_VSeat, F_VView, F_VBrake, F_VBoost, F_VSuitMenu}) if (d.slots[f].button < 0) { printf("%s: %s has no button\n", LayoutName(l), Of(f).id); ++g_failed; }
        m.Reset();
        CHECK(m.Update(Pad({Start}), d, Foot, false, 0).pad.buttons == Mask(Start));
        CHECK(m.Update(Pad({Back}), d, Vehicle, true, 0).pad.buttons == Mask(Back));
    }
    // Fire on A.
    c.Swap(F_Fire, A, Press);
    CHECK(c.slots[F_Jump].button == RT && !c.Plain());
    m.Reset();
    CHECK(m.Update(Pad({A}), c, Foot, false, 0).pad.rt == 255);
    CHECK(m.Update(Raw(), c, Foot, false, 10).pad.rt == 0);
    CHECK(m.Update(Pad({RT}), c, Foot, false, 20).pad.buttons == Mask(A));
    CHECK(m.Update(Pad({RT}), c, Vehicle, false, 30).pad.buttons == Mask(A));   // pressed on foot: stays until it is let go
    m.Update(Raw(), c, Vehicle, false, 40);
    CHECK(m.Update(Pad({RT}), c, Vehicle, false, 50).pad.rt == 255);
    m.Reset();
    CHECK(m.Update(Pad({A}), c, Foot, true, 60).pad.buttons == Mask(A));        // a menu of the game: A clicks
    // Tap and hold on one button.
    c = Controls();
    c.Set(F_Melee, X, Hold);
    m.Reset();
    CHECK(Same(m.Update(Pad({X}), c, Foot, false, 1000).pad, Raw()));
    CHECK(m.Update(Raw(), c, Foot, false, 1100).pad.buttons == Mask(X));        // the tap
    CHECK(m.Update(Raw(), c, Foot, false, 1150).pad.buttons == Mask(X));
    m.Update(Raw(), c, Foot, false, 1200);
    CHECK(Same(m.Update(Raw(), c, Foot, false, 1210).pad, Raw()));
    m.Update(Pad({X}), c, Foot, false, 2000);
    CHECK(m.Update(Pad({X}), c, Foot, false, 2400).pad.buttons == Mask(R3));
    CHECK(Same(m.Update(Raw(), c, Foot, false, 2500).pad, Raw()));
    // A slow game: a tap is still seen once, then let go.
    m.Update(Pad({X}), c, Foot, false, 3000);
    CHECK(m.Update(Raw(), c, Foot, false, 3250).pad.buttons == Mask(X));
    CHECK(m.Update(Raw(), c, Foot, false, 3600).pad.buttons == Mask(X));
    CHECK(Same(m.Update(Raw(), c, Foot, false, 3900).pad, Raw()));
    // Actions without a button of the game's pad.
    c.Set(F_LeanLeft, Right);
    CHECK(m.Update(Pad({Right}), c, Foot, false, 5000).down >> F_LeanLeft & 1);
    // Driving with the triggers.
    c.SetLayout(Layout_Drive);
    m.Reset();
    Raw half; half.rt = 128;
    CHECK(m.Update(half, c, Vehicle, false, 0).pad.ly > 16000 && m.Update(half, c, Vehicle, false, 0).pad.rt == 0);
    half.rt = 0; half.lt = 255;
    CHECK(m.Update(half, c, Vehicle, false, 10).pad.ly == -32767);
    // Sticks.
    c = Controls();
    c.swapSticks = true;
    Raw stick; stick.lx = 100; stick.ry = 30000;
    CHECK(m.Update(stick, c, Foot, false, 20).pad.ly == 30000 && m.Update(stick, c, Foot, false, 20).pad.rx == 100);
    c = Controls();
    c.deadLook = 30;
    stick = Raw(); stick.rx = 9000;
    CHECK(m.Update(stick, c, Foot, false, 30).pad.rx == 0);
    stick.rx = 32767;
    CHECK(m.Update(stick, c, Foot, false, 30).pad.rx > 32700);
    stick.rx = -32768; stick.ry = -32768;
    const Raw corner = m.Update(stick, c, Foot, false, 30).pad;
    CHECK(corner.rx < -20000 && corner.ry < -20000);
}

static void TestFile()
{
    Controls c, d;
    c.SetLayout(Layout_Left);
    c.Set(F_Reload, Y, Hold); c.Set(F_VHorn, Button_None); c.lookAim = 60; c.deadMove = 15; c.vibration = 0;
    FILE* file = tmpfile();
    CHECK(Write(c, file));
    rewind(file);
    CHECK(Read(d, file));
    for (int f = 0; f < F_Count; ++f) CHECK(c.slots[f] == d.slots[f]);
    for (int s = 0; Settings()[s].name; ++s) CHECK(Get(c, s) == Get(d, s));
    fclose(file);
    file = tmpfile();
    fputs("controls 1\nfire START\njump RT\nnonsense 5\nlookx 9999\nmelee\n\x01\x02", file);
    rewind(file);
    CHECK(Read(d, file));
    CHECK(d.slots[F_Fire].button == Button_None && d.slots[F_Jump].button == RT && d.lookX == 200 && d.slots[F_Melee].button == R3);
    fclose(file);
}

static void TestPage()
{
    Player p;
    p.Go(F_Jump);
    p.Tap(A);
    CHECK(p.page.GetMode() == Page::Capture);
    p.Tap(Y);                                      // grenade is there
    CHECK(p.page.GetMode() == Page::Conflict);
    p.Tap(A);                                      // swap
    CHECK(p.controls.slots[F_Jump].button == Y && p.controls.slots[F_Grenade].button == A && p.host.changed == 1);
    p.Tap(A); p.Tap(A);                            // jump back on A
    CHECK(p.page.GetMode() == Page::Conflict);
    p.Tap(A);
    CHECK(p.controls.Plain());
    // Kept held: the button's hold, nothing is lost.
    p.Tap(A);
    p.Tap(X, 20);
    CHECK(p.page.GetMode() == Page::Browse && p.controls.slots[F_Jump].button == X && p.controls.slots[F_Jump].gesture == Hold && p.controls.slots[F_Use].button == X);
    p.Tap(X);
    CHECK(p.controls.slots[F_Jump].button == Button_None);
    // "Both" in the question.
    p.Tap(A); p.Tap(Y); p.Tap(Down); p.Tap(Down); p.Tap(A);
    CHECK(p.controls.slots[F_Jump].button == Y && p.controls.slots[F_Jump].gesture == Hold && p.controls.slots[F_Grenade].gesture == Press);
    // Cancelling changes nothing; BACK and START can't be taken.
    const int changed = p.host.changed;
    p.Tap(A); p.Tap(Back); CHECK(p.page.GetMode() == Page::Browse && p.page.IsOpen());
    p.Tap(A); p.Tap(Start); CHECK(p.page.GetMode() == Page::Browse && p.page.IsOpen());
    p.Tap(A); p.Frame(250); CHECK(p.page.GetMode() == Page::Browse && p.host.changed == changed);
    // Triggers, and every other button, can be chosen.
    for (int b = 0; b < Button_Count; ++b)
    {
        if (!Assignable(b)) continue;
        p.controls.Set(F_Jump, Button_None);
        p.Tap(A); p.Tap(b);
        if (p.page.GetMode() == Page::Conflict) { p.Tap(Down); p.Tap(A); }
        CHECK(p.controls.slots[F_Jump].button == b);
    }
    // A layout, then everything back.
    p.Tap(RB); p.Tap(RB); p.Tap(RB);
    CHECK(p.page.GetTab() == Tab_Layouts);
    p.Tap(Down); p.Tap(A); p.Tap(A);
    CHECK(p.controls.HasLayout(Layout_Modern));
    p.Tap(Up); p.Tap(Up); p.Tap(A); p.Tap(A);
    CHECK(p.controls.Plain());
    // Sticks: the values stay within their limits.
    p.Tap(LB);
    for (int row = 0; row < StickRow_Count; ++row) { for (int i = 0; i < 50; ++i) p.Tap(row % 2 ? Left : Right); p.Tap(Down); }
    for (int s = 0; Settings()[s].name; ++s) CHECK(Get(p.controls, s) >= Settings()[s].low && Get(p.controls, s) <= Settings()[s].high);
    Current() = Style_Xbox;
    p.Tap(B);
    CHECK(!p.page.IsOpen());

    // Keyboard: the page and the keys.
    TestHost host; Controls c; Page page; Input in; float now = 0;
    page.Open(&c, &host, 1, true, now);
    auto frame = [&](Input i) { now += 0.2f; page.Update(i, now); now += 0.2f; page.Update(Input(), now); };
    in = Input(); in.tab = -1; frame(in);
    CHECK(page.GetTab() == Tab_Keys);
    in = Input(); in.accept = true; frame(in); CHECK(page.WantsKey());
    in = Input(); in.key = "s"; frame(in); CHECK(page.GetMode() == Page::KeyConflict);
    in = Input(); in.accept = true; frame(in); CHECK(host.keys[0] == "s" && host.keys[1] == "w");
    in = Input(); in.back = true; frame(in); CHECK(!page.IsOpen());
}

struct Print : Canvas
{
    void Rect(float x, float y, float w, float h, const Color& c, float a) override { printf("R %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f\n", x, y, w, h, c.r, c.g, c.b, a); }
    void Label(float x, float y, const char* text, float size, const Color& c, float a, bool center) override { printf("L %.3f %.3f %.3f %.3f %.3f %.3f %.3f %d %s\n", x, y, size, c.r, c.g, c.b, a, center ? 1 : 0, text); }
    bool Picture(int style, float x, float y, float w, float h) override { printf("P %d %.3f %.3f %.3f %.3f\n", style, x, y, w, h); return true; }
};

int main(int count, char** values)
{
    if (count > 4 && !strcmp(values[1], "draw"))
    {
        const std::string what = values[4];
        Print canvas;
        canvas.square = float(atof(values[3]) * 800 / (atof(values[2]) * 600));
        Player p;
        TestHost keys;
        if (what == "keys" || what == "sticks") { p.page.Open(&p.controls, &keys, 1, true, p.now); p.Frame(); }
        if (what == "conflict") { p.Go(F_Jump); p.Tap(A); p.Tap(Y); }
        else if (what == "hold") { p.Go(F_Jump); p.Tap(A); p.in.raw = Pad({X}); p.Frame(8); }
        else if (what == "crouch") p.Go(F_Crouch);
        else if (what == "trigger") { p.Go(F_Fire); p.in.raw = Pad({LB}); p.in.raw.rt = 20; p.in.raw.rx = 20000; p.in.raw.buttons = 0; p.Frame(); }
        else if (what == "vehicle") { p.controls.SetLayout(Layout_Drive); p.Tap(RB); p.Go(F_VBrake); }
        else if (what == "sticks") { p.controls.deadLook = 25; p.Tap(RB); p.Tap(RB); for (int i = 0; i < 7; ++i) p.Tap(Down); p.in.raw.rx = 12000; p.Frame(); }
        else if (what == "layouts") { p.Tap(RB); p.Tap(RB); p.Tap(RB); }
        else if (what == "keys") p.Tap(LB);
        if (count > 5) Current() = atoi(values[5]);
        p.page.SetCanSwitch(what == "crouch");
        p.page.Draw(canvas, SplitArt::kPlayers[1]);
        return 0;
    }
    TestMapper();
    TestFile();
    TestPage();
    printf(g_failed ? "controls: %d FAILED\n" : "controls: all passed\n", g_failed);
    return g_failed ? 1 : 0;
}
