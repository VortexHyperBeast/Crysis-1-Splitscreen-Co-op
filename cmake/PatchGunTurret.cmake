# CGunTurret::ServerUpdate caches the entity's properties in multiplayer, so the
# Warrior's script toggling its turrets (bEnabled, bVulnerable) did nothing. The
# campaign's scripts change them while the level runs: read them on every update.
file(READ "${crysis_sdk_SOURCE_DIR}/Code/Mod/GunTurret.cpp" coop_turret_source)
string(REPLACE "\r\n" "\n" coop_turret_source "${coop_turret_source}")
set(coop_turret_old "\t//update parameters. SNH: cache these in MP since they never change.\n\tif(!gEnv->bMultiplayer)\n\t{\n\t\tUpdateEntityProperties();\n\t}")
string(FIND "${coop_turret_source}" "${coop_turret_old}" coop_turret_found)
if(coop_turret_found LESS 0)
    message(FATAL_ERROR "The pinned GunTurret patch no longer matches its source.")
endif()
string(REPLACE "${coop_turret_old}" "\t// Co-op: scripts toggle the turrets' properties at run time.\n\tUpdateEntityProperties();"
    coop_turret_source "${coop_turret_source}")
set(COOP_GUNTURRET "${CMAKE_BINARY_DIR}/generated/GunTurret.cpp")
set(coop_turret_previous "")
if(EXISTS "${COOP_GUNTURRET}")
    file(READ "${COOP_GUNTURRET}" coop_turret_previous)
endif()
if(NOT coop_turret_previous STREQUAL coop_turret_source)
    file(WRITE "${COOP_GUNTURRET}" "${coop_turret_source}")
endif()
