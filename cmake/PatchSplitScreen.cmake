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
