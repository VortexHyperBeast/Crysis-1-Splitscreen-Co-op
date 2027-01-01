# Two players in a tank, an APC or the hovercraft: one drives, the other has the turret (Code/SplitTurret.cpp).
# Runs after the other patches: a unit that one of them wrote is read from there. The result goes to generated/SplitTurret,
# and CMakeLists.txt puts it in the place of the unit (coop_turret_from, coop_turret_to).
set(coop_turret_from "")
set(coop_turret_to "")
# unit, file to read, then pairs: text, replacement
function(coop_turret_patch unit from)
    file(READ "${from}" source)
    string(REPLACE "\r\n" "\n" source "${source}")
    set(rest ${ARGN})
    list(LENGTH ARGN count)
    math(EXPR last "${count} - 1")
    foreach(index RANGE 0 ${last} 2)
        math(EXPR next "${index} + 1")
        list(GET ARGN ${index} old)
        list(GET ARGN ${next} new)
        string(REPLACE "<semicolon>" ";" old "${old}")
        string(REPLACE "<semicolon>" ";" new "${new}")
        string(FIND "${source}" "${old}" found)
        if(found LESS 0)
            message(FATAL_ERROR "The turret patch of ${unit} no longer matches: ${old}")
        endif()
        string(REPLACE "${old}" "${new}" source "${source}")
    endforeach()
    string(PREPEND source "#include \"StdAfx.h\"\n#include \"SplitTurret.h\"\n")
    set(to "${CMAKE_BINARY_DIR}/generated/SplitTurret/${unit}.cpp")
    set(previous "")
    if(EXISTS "${to}")
        file(READ "${to}" previous)
    endif()
    if(NOT previous STREQUAL source)
        file(WRITE "${to}" "${source}")
    endif()
    set(coop_turret_from ${coop_turret_from} "${from}" PARENT_SCOPE)
    set(coop_turret_to ${coop_turret_to} "${to}" PARENT_SCOPE)
endfunction()

set(coop_mod "${crysis_sdk_SOURCE_DIR}/Code/Mod")
coop_turret_patch(VehicleClient "${coop_mod}/VehicleClient.cpp"
    "pVehicle->OnAction(" "SplitTurret::Action(pVehicle, ")
coop_turret_patch(PlayerView "${coop_mod}/PlayerView.cpp"
    "		m_in.pVehicle->UpdateView(viewParams, m_in.entityId)<semicolon>\n"
    "		m_in.pVehicle->UpdateView(viewParams, m_in.entityId)<semicolon>\n		if (CPlayer* coopPlayer = static_cast<CPlayer*>(g_pGame->GetIGameFramework()->GetIActorSystem()->GetActor(m_in.entityId)))\n			SplitTurret::View(viewParams, *coopPlayer)<semicolon>\n"
    "	ViewPreProcess(rPlayer,viewParams,m_viewStateIn_private)<semicolon>\n"
    "	ViewPreProcess(rPlayer,viewParams,m_viewStateIn_private)<semicolon>\n	SplitTurret::Apply()<semicolon>\n")
coop_turret_patch(PlayerMovementController "${coop_mod}/PlayerMovementController.cpp"
    "			pVehicleMovementController->GetMovementState(state)<semicolon>\n"
    "			pVehicleMovementController->GetMovementState(state)<semicolon>\n		SplitTurret::Movement(m_pPlayer->GetEntityId(), state)<semicolon>\n")
# A fixed gun holds whoever owns it beside itself. Not the guns of vehicles: their owner sits in it, or is just getting out.
coop_turret_patch(ItemView "${coop_mod}/ItemView.cpp"
    "if (pActor->GetLinkedVehicle()==0)" "if (pActor->GetLinkedVehicle()==0 && !m_hostId)")
coop_turret_patch(NetPlayerInput "${coop_mod}/NetPlayerInput.cpp"
    "m_curInput.lookDirection" "SplitTurret::AimReceived(m_pPlayer->GetEntityId(), m_curInput.lookDirection)")
coop_turret_patch(HUDVehicleInterface "${coop_mod}/HUD/HUDVehicleInterface.cpp"
    "m_pVehicle->GetCurrentWeaponId(" "SplitTurret::CurrentWeapon(m_pVehicle, "
    "if((seat && seat->IsDriver()) || m_bParachute)" "if((seat && SplitTurret::ShowsWeapons(seat, pPlayerActor->GetEntityId())) || m_bParachute)")
coop_turret_patch(HUDCrosshair "${CMAKE_BINARY_DIR}/generated/HUD/HUDCrosshair.cpp"
    "pVehicle->GetCurrentWeaponId(" "SplitTurret::CurrentWeapon(pVehicle, ")
coop_turret_patch(VehicleWeapon "${CMAKE_BINARY_DIR}/generated/VehicleWeapon.cpp"
    "m_pVehicle->GetCurrentWeaponId(" "SplitTurret::CurrentWeapon(m_pVehicle, ")
coop_turret_patch(Actor "${COOP_ACTOR}"
    "pVehicle->GetCurrentWeaponId(" "SplitTurret::CurrentWeapon(pVehicle, ")
coop_turret_patch(PlayerInput "${COOP_PLAYER_INPUT}"
    "	input.lookDirection = movementState.eyeDirection<semicolon>\n"
    "	input.lookDirection = SplitTurret::AimToSend(m_pPlayer->GetEntityId(), movementState.eyeDirection)<semicolon>\n")
