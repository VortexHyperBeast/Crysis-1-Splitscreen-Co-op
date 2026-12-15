# Adapt the pinned SDK without mutating its checkout or duplicating the source.
# All original Crytek notices remain in the generated translation unit.
file(READ "${crysis_sdk_SOURCE_DIR}/Code/Mod/ShotValidator.cpp" coop_shot_source)
string(REPLACE "\r\n" "\n" coop_shot_source "${coop_shot_source}")

function(coop_replace_shot_fragment old new)
    string(FIND "${coop_shot_source}" "${old}" found)
    if(found LESS 0)
        message(FATAL_ERROR "The pinned ShotValidator patch no longer matches its source.")
    endif()
    string(REPLACE "${old}" "${new}" patched "${coop_shot_source}")
    set(coop_shot_source "${patched}" PARENT_SCOPE)
endfunction()

# Local server NPC bullets have no client channel or client shot queue. Never
# grant this exemption to a hit received from a remote client.
coop_replace_shot_fragment(
    "bool CShotValidator::CanHit(const HitInfo &hit) const\n{"
    "bool CShotValidator::CanHit(const HitInfo &hit) const\n{\n\tif (!hit.remote)\n\t{\n\t\tIActor* shooter = m_pGameRules->GetActorByEntityId(hit.shooterId);\n\t\tif (shooter && !shooter->IsPlayer())\n\t\t\treturn true;\n\t}\n")

# Unknown/disconnected channels must not dereference end iterators in Release.
coop_replace_shot_fragment(
    "\tassert(chit!=m_pendinghits.end());\n\tTHits &hits=chit->second;\n\tTHits::iterator hit=hits.find(shot);"
    "\tif (chit==m_pendinghits.end())\n\t\treturn;\n\tTHits &hits=chit->second;\n\tTHits::iterator hit=hits.find(shot);")
coop_replace_shot_fragment(
    "\t\tassert(csit!=m_shots.end());\n\t\tTShots &shots=csit->second;"
    "\t\tif (csit==m_shots.end())\n\t\t\treturn;\n\t\tTShots &shots=csit->second;")
coop_replace_shot_fragment(
    "\tassert(chit!=m_pendinghits.end());\n\tTHits &hits=chit->second;\n\thits.insert"
    "\tif (chit==m_pendinghits.end())\n\t\treturn false;\n\tTHits &hits=chit->second;\n\thits.insert")

set(COOP_SHOT_VALIDATOR "${CMAKE_BINARY_DIR}/generated/ShotValidator.cpp")
set(coop_previous_shot_source "")
if(EXISTS "${COOP_SHOT_VALIDATOR}")
    file(READ "${COOP_SHOT_VALIDATOR}" coop_previous_shot_source)
endif()
if(NOT coop_previous_shot_source STREQUAL coop_shot_source)
    file(WRITE "${COOP_SHOT_VALIDATOR}" "${coop_shot_source}")
endif()
