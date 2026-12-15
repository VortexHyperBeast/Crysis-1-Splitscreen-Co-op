#pragma once

// Co-op features chosen by the launch flags or, for a game started from the
// menu, by the level the server runs.
namespace CoopMode
{
bool MenuFlow();
void SetLevel(const char* level);
bool Ai();
bool Island();
bool Intro();
// Recovery, the Village mission.
bool Village();
// Relic, the Rescue mission.
bool Rescue();
// Assault, the Harbor mission.
bool Harbor();
// Onslaught, the Tank mission.
bool Tank();
// Awakening, the Mine mission.
bool Mine();
// Core, inside the alien ship.
bool Core();
// Paradise Lost, the frozen island.
bool Ice();
// Exodus, the Sphere mission.
bool Sphere();
// Ascension, each player pilots a VTOL.
bool Ascension();
// Reckoning, the carrier and the campaign's last level.
bool Fleet();
// A whole campaign level after Island: it runs from its own start.
bool LaterLevel();
// A level that runs the campaign's own mission.
bool Campaign();
bool QuietLog();
// The start index of a menu-hosted server, whose opening waits for a ready lobby.
const char* LobbyStart();
}
