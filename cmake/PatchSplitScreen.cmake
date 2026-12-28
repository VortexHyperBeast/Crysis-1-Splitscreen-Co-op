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
# Split-screen pad layout (cmake/snippets): stick click = sprint, B = crouch / hold for prone,
# LB = binoculars, push-to-talk removed. Remapped in CPlayerInput by the pad's physical buttons.
file(READ "${CMAKE_CURRENT_LIST_DIR}/snippets/SplitPadActions.inc" pad_actions)
file(READ "${CMAKE_CURRENT_LIST_DIR}/snippets/SplitPadUpdate.inc" pad_update)
set(pad_action_anchor "\tbool canMove = CanMove();\n\n\t// disable movement while standing up\n\tif (!canMove)\n\t\tm_deltaMovement.zero();\n")
set(pad_update_anchor "\tif(m_fCrouchPressedTime>0.0f)\n")
foreach(fragment "${pad_action_anchor}" "${pad_update_anchor}")
    string(FIND "${source}" "${fragment}" found)
    if(found LESS 0)
        message(FATAL_ERROR "The pinned PlayerInput pad layout patch no longer matches: ${fragment}")
    endif()
endforeach()
string(REPLACE "${pad_action_anchor}" "${pad_action_anchor}\n${pad_actions}" source "${source}")
string(REPLACE "${pad_update_anchor}" "${pad_update}${pad_update_anchor}" source "${source}")
string(REPLACE "#include <IInteractor.h>\n" "#include <IInteractor.h>\n\nnamespace { float s_padStanceSince = -1.0f; int s_padStanceAtPress = 0; bool s_padStickDown = false; bool s_padSprinting = false; bool s_padBinocularsFromLB = false; }\n" source "${source}")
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

# HUDAirStrike: painting a target works with a pad in a small view (cmake/snippets).
file(READ "${crysis_sdk_SOURCE_DIR}/Code/Mod/HUD/HUDAirStrike.cpp" source)
string(REPLACE "\r\n" "\n" source "${source}")
file(READ "${CMAKE_CURRENT_LIST_DIR}/snippets/SplitAirstrikeAssist.inc" airstrike_assist)
set(old "\t\t}\n\t}\n\treturn false;\n}\n")
string(FIND "${source}" "${old}" found)
string(FIND "${source}" "#include \"StdAfx.h\"" found_include)
if(found LESS 0 OR found_include LESS 0)
    message(FATAL_ERROR "The pinned HUDAirStrike patch no longer matches.")
endif()
string(REPLACE "${old}" "\t\t}\n\t}\n${airstrike_assist}\treturn false;\n}\n" source "${source}")
string(REPLACE "#include \"StdAfx.h\"" "#include \"StdAfx.h\"\n#include \"SplitScreen.h\"" source "${source}")
set(COOP_HUD_AIRSTRIKE "${CMAKE_BINARY_DIR}/generated/HUD/HUDAirStrike.cpp")
set(previous "")
if(EXISTS "${COOP_HUD_AIRSTRIKE}")
    file(READ "${COOP_HUD_AIRSTRIKE}" previous)
endif()
if(NOT previous STREQUAL source)
    file(WRITE "${COOP_HUD_AIRSTRIKE}" "${source}")
endif()

# FlashAnimation: the HUD is made of 4:3 movies as high as the view. In a view narrower than that (side by
# side on 16:9 or 16:10) the ones in the middle ran off both sides. Text and vehicle panels are made smaller
# there until they fit; crosshair, scopes and markers keep their size, they must match the world behind them.
file(READ "${crysis_sdk_SOURCE_DIR}/Code/Mod/FlashAnimation.cpp" source)
string(REPLACE "\r\n" "\n" source "${source}")
file(READ "${CMAKE_CURRENT_LIST_DIR}/snippets/SplitNarrowHud.inc" narrow_hud)
foreach(fragment
        "CFlashAnimation::CFlashAnimation()\n"
        "\tSAFE_RELEASE(m_pFlashPlayer);\n}\n\nIFlashPlayer*"
        "\tm_pFlashPlayer = GetISystem()->CreateFlashPlayerInstance();\n"
        "\t\tm_pFlashPlayer->SetViewport(int(fXPos),0,int(fWidth),int(fHeight));")
    string(FIND "${source}" "${fragment}" found)
    if(found LESS 0)
        message(FATAL_ERROR "The pinned FlashAnimation patch no longer matches: ${fragment}")
    endif()
endforeach()
string(REPLACE "CFlashAnimation::CFlashAnimation()\n" "${narrow_hud}\nCFlashAnimation::CFlashAnimation()\n" source "${source}")
string(REPLACE "\tSAFE_RELEASE(m_pFlashPlayer);\n}\n\nIFlashPlayer*" "\tSAFE_RELEASE(m_pFlashPlayer);\n\tNarrowHud::Forget(this);\n}\n\nIFlashPlayer*" source "${source}")
string(REPLACE "\tm_pFlashPlayer = GetISystem()->CreateFlashPlayerInstance();\n" "\tm_pFlashPlayer = GetISystem()->CreateFlashPlayerInstance();\n\tNarrowHud::Remember(this, name);\n" source "${source}")
string(REPLACE "\t\tm_pFlashPlayer->SetViewport(int(fXPos),0,int(fWidth),int(fHeight));"
    "\t\tNarrowHud::Fit(this, fMovieRatio, fXPos, fYPos, fWidth, fHeight);\n\t\tm_pFlashPlayer->SetViewport(int(fXPos),int(fYPos),int(fWidth),int(fHeight));" source "${source}")
set(COOP_FLASH_ANIMATION "${CMAKE_BINARY_DIR}/generated/FlashAnimation.cpp")
set(previous "")
if(EXISTS "${COOP_FLASH_ANIMATION}")
    file(READ "${COOP_FLASH_ANIMATION}" previous)
endif()
if(NOT previous STREQUAL source)
    file(WRITE "${COOP_FLASH_ANIMATION}" "${source}")
endif()

# HUDCommon sets the place again for the interference effect and dropped the vertical one (always 0 before).
file(READ "${crysis_sdk_SOURCE_DIR}/Code/Mod/HUD/HUDCommon.cpp" source)
string(REPLACE "\r\n" "\n" source "${source}")
set(old "(int)(m_displacementY-m_distortionY*0.5)")
string(FIND "${source}" "${old}" found)
if(found LESS 0)
    message(FATAL_ERROR "The pinned HUDCommon patch no longer matches.")
endif()
string(REPLACE "${old}" "(int)(iY0+m_displacementY-m_distortionY*0.5)" source "${source}")
set(COOP_HUD_COMMON "${CMAKE_BINARY_DIR}/generated/HUD/HUDCommon.cpp")
set(previous "")
if(EXISTS "${COOP_HUD_COMMON}")
    file(READ "${COOP_HUD_COMMON}" previous)
endif()
if(NOT previous STREQUAL source)
    file(WRITE "${COOP_HUD_COMMON}" "${source}")
endif()
