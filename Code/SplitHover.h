// The height of a VTOL flown by a player: it stays where the pilot lets go of UP or DOWN. No engine types: scripts/hover-test.cpp
// flies it on the desk. cmake/PatchHover.cmake puts it into the game's CVehicleMovementVTOL.
//
// Why VTOLs fell (0.8.0, all of it in the original flight model): nothing knew a height, the engine only held against gravity, and
//  - forward with the nose down took that force away, and turned it downwards below about 15 degrees;
//  - every damage of the engine took away a part of it for good: a VTOL hit once sank all the time;
//  - a hit switched it off for up to a second, and the metres lost stayed lost;
//  - near v_altitudeLimit holding UP replaced it by a lift that goes to nothing there.
// The pilot's own window flies the VTOL, the server and the others follow it. So only that window holds a height; the others just
// don't pull the VTOL down between two messages.
#pragma once
#include <cmath>

namespace SplitHover
{
enum Mode { Off, Hold, Follow, Rise };

// Lives in members of the game's class that the game itself never uses, so that its size and header stay as they are.
struct State
{
    float& height;    // the height to keep
    float& lastZ;
    float& climb;     // m/s wanted by the pilot near the ceiling, 0 = keep the height
    float& mode;
    bool& known;      // there is a height to keep
    bool& settled;    // the VTOL came to rest after the last climb; until then the height follows it
};

const float CeilingClimb = 6.0f;   // m/s where the zone below the altitude limit begins; nothing at the limit
const float LeastClimb = 4.0f;     // UP climbs at least this fast, whatever the nose does
const float LeastPower = 0.4f;     // an engine weaker than this (starting, badly hit) doesn't hold: as in the original

inline float Clamp(float v, float low, float high) { return v < low ? low : v > high ? high : v; }

inline void Forget(State s) { s.height = s.lastZ = s.climb = 0; s.mode = Off; s.known = s.settled = false; }

// Every step, before anything else. A VTOL that was put somewhere else stays there.
inline void Watch(State s, float z, float speed, float seconds)
{
    if (std::fabs(z - s.lastZ) > 3 + 2 * std::fabs(speed) * seconds) s.known = false;
    s.lastZ = z;
    s.climb = 0;
    s.mode = Off;
}

// The upward acceleration that is wanted, gravity not counted.
inline float Wanted(State s, float z, float speed, float lift)
{
    if (s.mode == Follow) return -speed;
    if (s.mode == Rise) return Clamp((LeastClimb * lift - speed) * 2, 0, 12);
    if (s.climb > 0)
    {
        s.known = false;
        return Clamp((s.climb - speed) * 2, -12, 12);
    }
    if (!s.known) { s.known = true; s.settled = false; }
    if (!s.settled)
    {
        s.height = z;
        s.settled = std::fabs(speed) < 0.5f;
        return Clamp(-speed * 3, -12, 20);
    }
    return Clamp((Clamp(s.height - z, -4, 4) - speed) * 3, -12, 20);
}

// What the vertical impulse has to be. The game multiplies it by the engine's power and takes damping * speed off it;
// other = what it adds itself.
inline float Impulse(State s, float impulse, float z, float speed, float lift, float gravity, float power, float damping, float other)
{
    const float needed = (gravity + Wanted(s, z, speed, lift)) / (power > LeastPower ? power : LeastPower) + damping * speed - other;
    return s.mode == Rise && impulse > needed ? impulse : needed;
}
}
