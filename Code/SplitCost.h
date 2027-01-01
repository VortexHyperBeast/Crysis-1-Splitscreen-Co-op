#pragma once

// What the mod's own work takes of every frame, only with -split_test (CrysisCoopLauncher.exe -TestHelpers). Every 30 s a line
// "[SplitTest] COST" follows FRAMES: how long the frames were, and the milliseconds a frame spends in each part (mean/worst).
// PAUSE = one frame longer than 250 ms, with what our parts took in it.
// "game" holds the test commands too, "rules" holds seen, views, vehicles and test in it; "test" is what only the test helpers cost and no player pays.
namespace SplitCost
{
enum Part { P_Game, P_Rules, P_Seen, P_Views, P_Vehicles, P_Test, P_Draw, P_Pad, P_Count };
long long Clock();   // 0 without -split_test
void Add(Part part, long long since);
struct Scope
{
    const Part part;
    const long long since;
    explicit Scope(Part p) : part(p), since(Clock()) {}
    ~Scope() { if (since) Add(part, since); }
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;
};
}
