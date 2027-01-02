// A VTOL's height outside the game: g++ -std=c++17 -Wall -ICode scripts/hover-test.cpp -o hover-test && ./hover-test
// Only the vertical forces, with guessed numbers for the aircraft; the game itself is flown by the test driver's group "hover".
#include "SplitHover.h"
#include <cstdio>
#include <algorithm>

static int g_failed = 0;
#define CHECK(what) do { if (!(what)) { printf("FAILED line %d: %s\n", __LINE__, #what); ++g_failed; } } while (0)

struct Vtol
{
    float height = 0, lastZ = 0, climb = 0, mode = 0; bool known = false, settled = false;
    SplitHover::State State() { return SplitHover::State{height, lastZ, climb, mode, known, settled}; }
    float z = 100, v = 0, damage = 0, off = 0, limit = 1000, low = 0, step = 0.02f;   // off = seconds without hovering after a hit
    Vtol() { SplitHover::Forget(State()); }
    // lift -1..1, nose = the upward acceleration of the forward thrust. The steps are those of CVehicleMovementVTOL.
    void Fly(float seconds, float lift, float nose = 0, bool old = false)
    {
        for (float t = 0; t < seconds; t += step)
        {
            const float g = 9.8f, power = 1.5f, mult = 0.25f + 0.75f * (1 - std::min(1.0f, damage)), zone = limit * 0.9f;
            const float ceiling = z >= limit ? 0 : z > zone ? (limit - z) / (limit - zone) : 1;
            float up = lift, impulse = 0;
            SplitHover::State s = State();
            const bool flies = !old && damage < 1;
            SplitHover::Watch(s, z, v, step);
            if (!flies) up *= ceiling;
            else if (up > 0 && ceiling < 1) { s.climb = SplitHover::CeilingClimb * ceiling * up; up = 0; off = 0; }
            if (up) s.known = false;
            if (flies && up > 0) s.mode = SplitHover::Rise;
            if (up) { up = std::max(up, -0.2f); off = 0; }
            else if (off > 0) off -= step;
            else if (flies) s.mode = SplitHover::Hold;
            else impulse += g * mult - v;
            const float scale = off > 0 ? off : 1;
            impulse += up * power * g + nose;
            if (s.mode != SplitHover::Off) impulse = SplitHover::Impulse(s, impulse, z, v, up, g, scale, 0.25f, 0);
            v += ((impulse - 0.25f * v) * scale - g) * step;
            z += v * step;
            low = std::min(low, z);
        }
    }
};

int main()
{
    for (float step : {0.01f, 0.02f, 0.05f})
    {
        Vtol a; a.step = step;
        a.Fly(3, 1); a.Fly(2, 0);
        float at = a.z;
        CHECK(at > 110);
        a.Fly(10, 0); CHECK(std::fabs(a.z - at) < 0.3f);          // hovering
        a.Fly(10, 0, -8); CHECK(std::fabs(a.z - at) < 0.3f);      // forward, nose down
        a.Fly(10, 0, 8); CHECK(std::fabs(a.z - at) < 0.3f);       // forward, nose up
        a.damage = 0.5f;
        a.Fly(10, 0); CHECK(std::fabs(a.z - at) < 0.3f);          // engine hit
        a.off = 1; a.low = at;
        a.Fly(1, 0); CHECK(a.low < at - 0.5f);                    // the jolt of a hit is still there
        a.Fly(8, 0); CHECK(std::fabs(a.z - at) < 0.3f);           // and the height comes back
        a.Fly(2, 1, -20); CHECK(a.z > at + 4);                    // UP climbs, whatever the nose does
        a.Fly(3, 0); at = a.z;
        a.Fly(1, -1); CHECK(a.z < at - 3);                        // DOWN
        a.Fly(4, 0); at = a.z; a.Fly(10, 0); CHECK(std::fabs(a.z - at) < 0.3f);
        a.z += 50; a.Fly(0.1f, 0); CHECK(std::fabs(a.height - a.z) < 1);   // put somewhere else: stays there
        a.Fly(2, 0); a.damage = 1; at = a.z; a.Fly(5, 0); CHECK(a.z < at - 10);   // a dead engine falls as before

        Vtol top; top.step = step; top.z = 85; top.limit = 100; top.low = 85;
        top.Fly(60, 1); CHECK(top.z > 96 && top.z < 100.5f && top.low > 84.9f);    // UP at the ceiling
        top.Fly(5, 0); at = top.z; top.Fly(10, 0); CHECK(std::fabs(top.z - at) < 0.3f);
        top.Fly(1, -1); CHECK(top.z < at - 3);                    // and DOWN leads away from it
    }
    // The same in the original, for comparison.
    Vtol hit; hit.damage = 0.5f; hit.Fly(10, 0, 0, true);
    Vtol nose; nose.Fly(10, 0, -5, true);
    Vtol top; top.z = 99; top.limit = 100; top.Fly(10, 1, 0, true);
    printf("original after 10 s: engine half broken %.0f m, nose down %.0f m, UP held 1 m below the ceiling %.0f m\n", hit.z - 100, nose.z - 100, top.z - 99);
    printf(g_failed ? "%d checks FAILED\n" : "hover: all checks passed\n", g_failed);
    return g_failed ? 1 : 0;
}
