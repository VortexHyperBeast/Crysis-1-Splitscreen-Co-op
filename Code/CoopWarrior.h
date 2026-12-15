#pragma once
#include "CoopAliens.h"
#include "CoopWarriorMap.h"

class CCoopRules;

// RECKONING's Warrior (Scripts/Entities/AI/Aliens/Warrior.lua): a plain Lua
// entity that only the server's graph drives. It is not networked, so the clients'
// copy of it would stand still without its cannons and hatch. Scripts/CoopWarrior
// makes the server's script mirror what a client has to show - the hover, the body
// and cannon animations, its sounds, the cannons' and the hatch's destruction - and
// each client's script performs it on the objects it spawns for itself. The TAC
// gun's lock targets (game tokens) reach the clients by the same means.
class CCoopWarrior
{
public:
    void Init(CCoopRules& rules);
    void Update(CCoopRules& rules, float frameTime);
    // The mirror's current state, for a client that joined after it began.
    void SendJoinState(CCoopRules& rules, int channel);
    void Receive(const CCoopAliens::Params& params);
private:
    void UpdateTokens(CCoopRules& rules);
    void SendTokens(CCoopRules& rules, int channel);
    float m_nextScan = 0, m_nextTokens = 0;
    int m_warriors = 0;
    EntityId m_tokens[4] = {};
};
