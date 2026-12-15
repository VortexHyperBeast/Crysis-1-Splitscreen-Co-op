# A replicated Trooper has no AI on a client. Its landing notification must
# stay on the server; CryAISystem dereferences a null sender otherwise.
file(READ "${crysis_sdk_SOURCE_DIR}/Code/Mod/Trooper.cpp" coop_trooper_source)
string(REPLACE "\r\n" "\n" coop_trooper_source "${coop_trooper_source}")
set(coop_land_old "if (m_stats.inAir == 0 && m_jumpParams.prevInAir > 0.3f)")
string(FIND "${coop_trooper_source}" "${coop_land_old}" coop_land_found)
if(coop_land_found LESS 0)
    message(FATAL_ERROR "The pinned Trooper landing patch no longer matches its source.")
endif()
string(REPLACE "${coop_land_old}" "if (m_stats.inAir == 0 && m_jumpParams.prevInAir > 0.3f && gEnv->bServer && GetEntity()->GetAI())"
    coop_trooper_source "${coop_trooper_source}")
set(COOP_TROOPER "${CMAKE_BINARY_DIR}/generated/Trooper.cpp")
set(coop_trooper_previous "")
if(EXISTS "${COOP_TROOPER}")
    file(READ "${COOP_TROOPER}" coop_trooper_previous)
endif()
if(NOT coop_trooper_previous STREQUAL coop_trooper_source)
    file(WRITE "${COOP_TROOPER}" "${coop_trooper_source}")
endif()
