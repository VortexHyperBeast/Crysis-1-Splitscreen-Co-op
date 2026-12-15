# Validate the final world-space NPC velocity, after player movement has applied
# inertia and stance speed, before AnimatedCharacter submits it to physics.
file(READ "${crysis_sdk_SOURCE_DIR}/Code/Mod/PlayerMovement.cpp" coop_movement_source)
string(REPLACE "\r\n" "\n" coop_movement_source "${coop_movement_source}")
set(coop_movement_old "\t\tplayer.m_pAnimatedCharacter->AddMovement( m_request );")
string(FIND "${coop_movement_source}" "${coop_movement_old}" found)
if(found LESS 0)
    message(FATAL_ERROR "The pinned NPC navigation patch no longer matches its source.")
endif()
string(REPLACE "#include \"PlayerMovement.h\"" "#include \"PlayerMovement.h\"\n#include \"CoopNavigation.h\"" coop_movement_source "${coop_movement_source}")
string(REPLACE "${coop_movement_old}" "\t\tCoopNavigation::ConstrainMovement(player, m_request, m_frameTime);\n${coop_movement_old}" coop_movement_source "${coop_movement_source}")

# The campaign's players move as the single-player player: the speed mode's
# sprint and walk multipliers and the local player's 0.75 stance speed scale.
# Multiplayer applies the scale to no one; co-op applies it to every human
# player on every peer so the server and the owning client predict alike.
foreach(coop_movement_pair
        "\t\tif (gEnv->bMultiplayer)\n\t\t{\n\t\t\tif ((m_actions & ACTION_SPRINT)@@\t\tif (gEnv->bMultiplayer && !CoopCombat::Active())\n\t\t{\n\t\t\tif ((m_actions & ACTION_SPRINT)"
        "\tif (m_player.IsClient() && !gEnv->bMultiplayer)\n\t\tmove *= scale*0.75f@@\tif ((m_player.IsClient() && !gEnv->bMultiplayer) || (CoopCombat::Active() && m_player.IsPlayer()))\n\t\tmove *= scale*0.75f"
        "\t\tif (gEnv->bMultiplayer)\n\t\t{\n\t\t\tif(pSuit->GetMode() == NANOMODE_SPEED)@@\t\tif (gEnv->bMultiplayer && !CoopCombat::Active())\n\t\t{\n\t\t\tif(pSuit->GetMode() == NANOMODE_SPEED)")
    string(REPLACE "@@" ";" coop_movement_pair "${coop_movement_pair}")
    list(GET coop_movement_pair 0 coop_movement_from)
    list(GET coop_movement_pair 1 coop_movement_to)
    string(FIND "${coop_movement_source}" "${coop_movement_from}" found)
    if(found LESS 0)
        message(FATAL_ERROR "The pinned single-player movement patch no longer matches: ${coop_movement_from}")
    endif()
    string(REPLACE "${coop_movement_from}" "${coop_movement_to}" coop_movement_source "${coop_movement_source}")
endforeach()
string(REPLACE "#include \"CoopNavigation.h\"" "#include \"CoopNavigation.h\"\n#include \"CoopCombat.h\"" coop_movement_source "${coop_movement_source}")

set(COOP_PLAYER_MOVEMENT "${CMAKE_BINARY_DIR}/generated/PlayerMovement.cpp")
set(coop_previous_movement "")
if(EXISTS "${COOP_PLAYER_MOVEMENT}")
    file(READ "${COOP_PLAYER_MOVEMENT}" coop_previous_movement)
endif()
if(NOT coop_previous_movement STREQUAL coop_movement_source)
    file(WRITE "${COOP_PLAYER_MOVEMENT}" "${coop_movement_source}")
endif()
