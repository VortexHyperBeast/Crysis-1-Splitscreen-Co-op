# A tornado's client copy holds the position of its POSITION_ASPECT, which never
# arrives for these level-placed objects: on every client the funnels stayed at
# their authored spots while the server's wandered (and its graphs steered them)
# along the player's route, so they were never seen. The client now follows the
# entity's transform, which the server sends (Coop:TrackTransform); a received
# aspect moves the entity too.
file(READ "${crysis_sdk_SOURCE_DIR}/Code/Mod/Environment/Tornado.cpp" coop_tornado_source)
string(REPLACE "\r\n" "\n" coop_tornado_source "${coop_tornado_source}")
set(coop_old_1 [=[#include "Tornado.h"
#include "../Game.h"
#include "../Actor.h"]=])
set(coop_new_1 [=[#include "Environment/Tornado.h"
#include "Game.h"
#include "Actor.h"]=])
set(coop_old_2 [=[		ser.Value("Pos", m_currentPos, 'wrld');
]=])
set(coop_new_2 [=[		ser.Value("Pos", m_currentPos, 'wrld');
		if (ser.IsReading() && !gEnv->bServer)
			GetEntity()->SetPos(m_currentPos);
]=])
set(coop_old_3 [=[	if(!gEnv->bServer)
		pos = m_currentPos;]=])
set(coop_new_3 [=[	if(!gEnv->bServer)
		pos = m_currentPos = GetEntity()->GetWorldPos();]=])
foreach(index 1 2 3)
    string(FIND "${coop_tornado_source}" "${coop_old_${index}}" coop_found)
    if(coop_found LESS 0)
        message(FATAL_ERROR "The pinned Tornado patch ${index} no longer matches its source.")
    endif()
    string(REPLACE "${coop_old_${index}}" "${coop_new_${index}}" coop_tornado_source "${coop_tornado_source}")
endforeach()
set(COOP_TORNADO "${CMAKE_BINARY_DIR}/generated/Tornado.cpp")
set(coop_tornado_previous "")
if(EXISTS "${COOP_TORNADO}")
    file(READ "${COOP_TORNADO}" coop_tornado_previous)
endif()
if(NOT coop_tornado_previous STREQUAL coop_tornado_source)
    file(WRITE "${COOP_TORNADO}" "${coop_tornado_source}")
endif()
