# Who breaks an engine: every large step of its damage is told to SplitTest (Code/SplitTestCars.inc), which writes it down
# with -split_test only. On test171 and test172 an engine was at 1.00 that no other watcher had seen being damaged.
file(READ "${crysis_sdk_SOURCE_DIR}/Code/Mod/VehicleMovementBase.cpp" coop_movement_source)
string(REPLACE "\r\n" "\n" coop_movement_source "${coop_movement_source}")
set(coop_old_1 "#include \"GameUtils.h\"\n")
set(coop_new_1 "#include \"GameUtils.h\"\nvoid CoopEngineDamage(IVehicle* vehicle, float before, float after, bool fatal);\n")
set(coop_old_2 "  m_damage = min(1.f, max(m_damage, damage));\n")
set(coop_new_2 "  CoopEngineDamage(m_pVehicle, m_damage, damage, fatal);\n  m_damage = min(1.f, max(m_damage, damage));\n")
# The engine gave every passenger's pad up to half of its quick motor, every frame, for as long as it ran (IsPlayerPassenger is this
# window's player). Onslaught seats the whole team in running tanks: four pads hummed from the first second (owner, 0.8.0). A running
# engine no longer vibrates; starting it, hits, shots, explosions and landings still do.
set(coop_old_3 "			if(m_pVehicle->IsPlayerPassenger())\n				if (gEnv->pInput) gEnv->pInput->ForceFeedbackEvent( SFFOutputEvent(eDI_XI, eFF_Rumble_Basic, 0.15f, 0.01f, clamp_tpl(m_rpmScale, 0.0f, 0.5f)))<semicolon>\n")
string(REPLACE "<semicolon>" ";" coop_old_3 "${coop_old_3}")
set(coop_new_3 "")
foreach(index 1 2 3)
    string(FIND "${coop_movement_source}" "${coop_old_${index}}" coop_found)
    if(coop_found LESS 0)
        message(FATAL_ERROR "The pinned VehicleMovementBase patch ${index} no longer matches its source.")
    endif()
    string(REPLACE "${coop_old_${index}}" "${coop_new_${index}}" coop_movement_source "${coop_movement_source}")
endforeach()
set(COOP_VEHICLE_MOVEMENT "${CMAKE_BINARY_DIR}/generated/VehicleMovementBase.cpp")
set(coop_movement_previous "")
if(EXISTS "${COOP_VEHICLE_MOVEMENT}")
    file(READ "${COOP_VEHICLE_MOVEMENT}" coop_movement_previous)
endif()
if(NOT coop_movement_previous STREQUAL coop_movement_source)
    file(WRITE "${COOP_VEHICLE_MOVEMENT}" "${coop_movement_source}")
endif()
