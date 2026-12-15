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
