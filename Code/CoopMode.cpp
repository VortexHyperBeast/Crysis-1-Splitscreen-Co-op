#include "StdAfx.h"
#include "CoopMode.h"
#include <ICmdLine.h>

namespace
{
bool g_aiLevel = false;
bool g_islandLevel = false;
bool g_introLevel = false;
bool g_villageLevel = false;
bool g_rescueLevel = false;
bool g_harborLevel = false;
bool g_tankLevel = false;
bool g_mineLevel = false;
bool g_coreLevel = false;
bool g_iceLevel = false;
bool g_sphereLevel = false;
bool g_ascensionLevel = false;
bool g_fleetLevel = false;

bool Flag(const char* name)
{
    return gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, name) != nullptr;
}
}

bool CoopMode::MenuFlow()
{
    static const bool menu = !Flag("coop_ai") && !Flag("coop_aiprobe") && !Flag("coop_netprobe") && !Flag("coop_sessionprobe");
    return menu;
}

void CoopMode::SetLevel(const char* level)
{
    g_introLevel = level && stricmp(level, "CoopIntro") == 0;
    g_villageLevel = level && stricmp(level, "CoopVillage") == 0;
    g_rescueLevel = level && stricmp(level, "CoopRescue") == 0;
    g_harborLevel = level && stricmp(level, "CoopHarbor") == 0;
    g_tankLevel = level && stricmp(level, "CoopTank") == 0;
    g_mineLevel = level && stricmp(level, "CoopMine") == 0;
    g_coreLevel = level && stricmp(level, "CoopCore") == 0;
    g_iceLevel = level && stricmp(level, "CoopIce") == 0;
    g_sphereLevel = level && stricmp(level, "CoopSphere") == 0;
    g_ascensionLevel = level && stricmp(level, "CoopAscension") == 0;
    g_fleetLevel = level && stricmp(level, "CoopFleet") == 0;
    g_islandLevel = g_introLevel || (level && stricmp(level, "CoopIsland") == 0);
    g_aiLevel = g_islandLevel || LaterLevel() || (level && stricmp(level, "CoopAI") == 0);
}

// A server started for Island's opening (-coop_island -coop_intro) goes on to
// the next campaign level; there the level decides, not the start flags.
bool CoopMode::Ai() { static const bool flag = Flag("coop_ai"); return flag || (MenuFlow() && g_aiLevel); }
bool CoopMode::Island() { static const bool flag = Flag("coop_island"); return (flag && !LaterLevel()) || (MenuFlow() && g_islandLevel); }
bool CoopMode::Intro() { static const bool flag = Flag("coop_intro"); return (flag && !LaterLevel()) || (MenuFlow() && g_introLevel); }
bool CoopMode::Village() { return g_villageLevel; }
bool CoopMode::Rescue() { return g_rescueLevel; }
bool CoopMode::Harbor() { return g_harborLevel; }
bool CoopMode::Tank() { return g_tankLevel; }
bool CoopMode::Mine() { return g_mineLevel; }
bool CoopMode::Core() { return g_coreLevel; }
bool CoopMode::Ice() { return g_iceLevel; }
bool CoopMode::Sphere() { return g_sphereLevel; }
bool CoopMode::Ascension() { return g_ascensionLevel; }
bool CoopMode::Fleet() { return g_fleetLevel; }
bool CoopMode::LaterLevel() { return g_villageLevel || g_rescueLevel || g_harborLevel || g_tankLevel || g_mineLevel || g_coreLevel || g_iceLevel || g_sphereLevel || g_ascensionLevel || g_fleetLevel; }
bool CoopMode::Campaign() { return Intro() || LaterLevel(); }
bool CoopMode::QuietLog() { static const bool flag = Flag("coop_quietlog"); return flag || MenuFlow(); }

const char* CoopMode::LobbyStart()
{
    const ICmdLineArg* lobby = gEnv->pSystem->GetICmdLine()->FindArg(eCLAT_Pre, "coop_lobby");
    return lobby ? lobby->GetValue() : nullptr;
}
