# Split-screen adaptations of SDK units; the pinned SDK checkout stays untouched.
# PlayerInput: pad turning speed is scaled by the window's aspect ratio
# (hud_aspectCorrection). Split-screen windows are much wider or narrower than
# a monitor, so each player would turn at a different speed; split-screen uses
# the 16:9 ratio for every window instead.
file(READ "${crysis_sdk_SOURCE_DIR}/Code/Mod/PlayerInput.cpp" source)
string(REPLACE "\r\n" "\n" source "${source}")
set(old "GetISystem()->GetIRenderer()->GetViewport(&vx, &vy, &vw, &vh);")
string(FIND "${source}" "${old}" found)
if(found LESS 0)
    message(FATAL_ERROR "The pinned PlayerInput patch no longer matches.")
endif()
string(REPLACE "${old}" "${old}\n\t\t\tSplitScreen::AspectViewport(vw, vh);" source "${source}")
# The pad's left stick only switched pad movement on through its forward axis: a stick
# held exactly sideways (a dead zone gives exactly 0 forward) did not strafe. Either axis counts.
foreach(fragment
        "\t\tm_xi_deltaMovement.x = value;\n\t}"
        "if(fabsf(value)>0.001 && !m_bUseXIInput)"
        "else if(fabsf(value)<=0.001 && m_bUseXIInput)")
    string(FIND "${source}" "${fragment}" found)
    if(found LESS 0)
        message(FATAL_ERROR "The pinned PlayerInput stick patch no longer matches: ${fragment}")
    endif()
endforeach()
string(REPLACE "\t\tm_xi_deltaMovement.x = value;\n\t}"
    "\t\tm_xi_deltaMovement.x = value;\n\t\tif(fabsf(value)>0.001f && !m_bUseXIInput)\n\t\t\tm_bUseXIInput = true;\n\t\telse if(fabsf(value)<=0.001f && fabsf(m_xi_deltaMovement.y)<=0.001f && m_bUseXIInput)\n\t\t{\n\t\t\tm_bUseXIInput = false;\n\t\t\tif (!GetMoveButtonsState())\n\t\t\t\tm_actions &= ~ACTION_MOVE;\n\t\t\tm_deltaMovement.zero();\n\t\t}\n\t}"
    source "${source}")
string(REPLACE "if(fabsf(value)>0.001 && !m_bUseXIInput)" "if((fabsf(value)>0.001 || fabsf(m_xi_deltaMovement.x)>0.001) && !m_bUseXIInput)" source "${source}")
string(REPLACE "else if(fabsf(value)<=0.001 && m_bUseXIInput)" "else if(fabsf(value)<=0.001 && fabsf(m_xi_deltaMovement.x)<=0.001 && m_bUseXIInput)" source "${source}")
# Pads have no prone button. B is binoculars on a tap and push-to-talk when held over 0.5 s
# (online only); in split-screen that hold toggles prone instead. Clicking the left stick
# (crouch) while prone stands up rather than crouching and dropping back down on release.
foreach(fragment
        "\t\t\tm_binocularsTime = 0.0f;\n\t\t\tif(gEnv->bMultiplayer)"
        "\t\tif (activationMode == eAAM_OnPress)\n\t\t{\n\t\t\tm_pPlayer->GetNanoSuit()->Tap(eNA_Crouch);\n\t\t}\n\n\t\tif (g_pGameCVars->cl_crouchToggle)")
    string(FIND "${source}" "${fragment}" found)
    if(found LESS 0)
        message(FATAL_ERROR "The pinned PlayerInput prone patch no longer matches: ${fragment}")
    endif()
endforeach()
string(REPLACE "\t\t\tm_binocularsTime = 0.0f;\n\t\t\tif(gEnv->bMultiplayer)"
    "\t\t\tm_binocularsTime = 0.0f;\n\t\t\tif(SplitScreen::Enabled())\n\t\t\t{\n\t\t\t\tif(CanMove() && !m_pPlayer->GetLinkedVehicle() && !m_pPlayer->m_stats.mountedWeaponID)\n\t\t\t\t{\n\t\t\t\t\tm_actions &= ~ACTION_CROUCH;\n\t\t\t\t\tOnActionProne(0, g_pGame->Actions().prone, eAAM_OnPress, 1.0f);\n\t\t\t\t\tCryLogAlways(\"[SplitScreen] Hold B: prone=%d\", (m_actions & ACTION_PRONE) ? 1 : 0);\n\t\t\t\t}\n\t\t\t}\n\t\t\telse if(gEnv->bMultiplayer)"
    source "${source}")
string(REPLACE "\t\tif (activationMode == eAAM_OnPress)\n\t\t{\n\t\t\tm_pPlayer->GetNanoSuit()->Tap(eNA_Crouch);\n\t\t}\n\n\t\tif (g_pGameCVars->cl_crouchToggle)"
    "\t\tif (activationMode == eAAM_OnPress)\n\t\t{\n\t\t\tm_pPlayer->GetNanoSuit()->Tap(eNA_Crouch);\n\t\t}\n\n\t\tif (SplitScreen::Enabled() && value > 0.0f && (m_actions & ACTION_PRONE) && SplitScreen::PadButtonDown(0x0040))\n\t\t{\n\t\t\tm_actions &= ~(ACTION_PRONE | ACTION_CROUCH);\n\t\t\treturn false;\n\t\t}\n\n\t\tif (g_pGameCVars->cl_crouchToggle)"
    source "${source}")
string(REPLACE "#include \"StdAfx.h\"" "#include \"StdAfx.h\"\n#include \"SplitScreen.h\"" source "${source}")
set(COOP_PLAYER_INPUT "${CMAKE_BINARY_DIR}/generated/PlayerInput.cpp")
set(previous "")
if(EXISTS "${COOP_PLAYER_INPUT}")
    file(READ "${COOP_PLAYER_INPUT}" previous)
endif()
if(NOT previous STREQUAL source)
    file(WRITE "${COOP_PLAYER_INPUT}" "${source}")
endif()

# HUDInterfaceEffects: no cutscene bars in split-screen views. The bar movie is
# 16:9 and only covers the middle of a wider view.
file(READ "${crysis_sdk_SOURCE_DIR}/Code/Mod/HUD/HUDInterfaceEffects.cpp" source)
string(REPLACE "\r\n" "\n" source "${source}")
set(old "\t\tFadeCinematicBars(g_pGameCVars->hud_panoramicHeight);")
string(FIND "${source}" "${old}" found)
if(found LESS 0)
    message(FATAL_ERROR "The pinned HUDInterfaceEffects patch no longer matches.")
endif()
string(REPLACE "${old}" "\t\tif (!SplitScreen::Enabled()) FadeCinematicBars(g_pGameCVars->hud_panoramicHeight);" source "${source}")
# Also the bars' fade-out at the end of a scene: in split-screen the bar movie is never shown.
string(REPLACE "void CHUD::FadeCinematicBars(int targetVal)\n{\n" "void CHUD::FadeCinematicBars(int targetVal)\n{\n\tif (SplitScreen::Enabled())\n\t{\n\t\tm_animCinematicBar.Unload();\n\t\tm_cineState = eHCS_None;\n\t\treturn;\n\t}\n" source "${source}")
string(REPLACE "#include \"StdAfx.h\"" "#include \"StdAfx.h\"\n#include \"SplitScreen.h\"" source "${source}")
set(COOP_HUD_EFFECTS "${CMAKE_BINARY_DIR}/generated/HUD/HUDInterfaceEffects.cpp")
set(previous "")
if(EXISTS "${COOP_HUD_EFFECTS}")
    file(READ "${COOP_HUD_EFFECTS}" previous)
endif()
if(NOT previous STREQUAL source)
    file(WRITE "${COOP_HUD_EFFECTS}" "${source}")
endif()

# ScriptBind_GameRules: a split window whose server went away (a teammate closed theirs)
# still runs game rules scripts for a frame; GetSynchedEntityValue then read the freed
# synched storage and crashed (Core, test26). No storage: no value.
file(READ "${crysis_sdk_SOURCE_DIR}/Code/Mod/ScriptBind_GameRules.cpp" source)
string(REPLACE "\r\n" "\n" source "${source}")
set(old "int CScriptBind_GameRules::GetSynchedEntityValue(IFunctionHandler *pH, ScriptHandle entityId, int key)\n{\n\tCGameRules *pGameRules=GetGameRules(pH);\n")
string(FIND "${source}" "${old}" found)
if(found LESS 0)
    message(FATAL_ERROR "The pinned ScriptBind_GameRules patch no longer matches.")
endif()
string(REPLACE "${old}" "${old}\tif (!pGameRules || !g_pGame->GetSynchedStorage())\n\t\treturn pH->EndFunction();\n" source "${source}")
set(COOP_SCRIPTBIND_GAMERULES "${CMAKE_BINARY_DIR}/generated/ScriptBind_GameRules.cpp")
set(previous "")
if(EXISTS "${COOP_SCRIPTBIND_GAMERULES}")
    file(READ "${COOP_SCRIPTBIND_GAMERULES}" previous)
endif()
if(NOT previous STREQUAL source)
    file(WRITE "${COOP_SCRIPTBIND_GAMERULES}" "${source}")
endif()
