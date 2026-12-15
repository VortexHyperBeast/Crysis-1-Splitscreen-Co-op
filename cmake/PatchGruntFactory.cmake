# Register the mod actor without changing the pinned SDK checkout.
file(READ "${crysis_sdk_SOURCE_DIR}/Code/Mod/GameFactory.cpp" coop_factory_source)
string(REPLACE "\r\n" "\n" coop_factory_source "${coop_factory_source}")
set(coop_grunt_registration "REGISTER_FACTORY(pFramework, \"Grunt\", CPlayer, true);")
string(FIND "${coop_factory_source}" "${coop_grunt_registration}" coop_grunt_found)
if(coop_grunt_found LESS 0)
    message(FATAL_ERROR "The pinned Grunt factory patch no longer matches its source.")
endif()
string(REPLACE "${coop_grunt_registration}" "REGISTER_FACTORY(pFramework, \"Grunt\", CCoopGrunt, true);"
    coop_factory_source "${coop_factory_source}")
string(REPLACE "#include \"Player.h\"" "#include \"Player.h\"\n#include \"CoopGrunt.h\""
    coop_factory_source "${coop_factory_source}")
# Civilians (Reckoning's officers, Morrison) are AI actors like grunts: the same
# server-owned stance, animation and aim reach every client.
set(coop_civilian_registration "REGISTER_FACTORY(pFramework, \"Civilian\", CPlayer, true);")
string(FIND "${coop_factory_source}" "${coop_civilian_registration}" coop_civilian_found)
if(coop_civilian_found LESS 0)
    message(FATAL_ERROR "The pinned Civilian factory patch no longer matches its source.")
endif()
string(REPLACE "${coop_civilian_registration}" "REGISTER_FACTORY(pFramework, \"Civilian\", CCoopGrunt, true);"
    coop_factory_source "${coop_factory_source}")
set(coop_player_registration "REGISTER_FACTORY(pFramework, \"Player\", CPlayer, false);")
string(FIND "${coop_factory_source}" "${coop_player_registration}" coop_player_found)
if(coop_player_found LESS 0)
    message(FATAL_ERROR "The pinned Player factory patch no longer matches its source.")
endif()
string(REPLACE "${coop_player_registration}" "REGISTER_FACTORY(pFramework, \"Player\", CCoopPlayer, false);"
    coop_factory_source "${coop_factory_source}")
string(REPLACE "#include \"Player.h\"" "#include \"Player.h\"\n#include \"CoopPlayer.h\""
    coop_factory_source "${coop_factory_source}")
set(coop_alien_registration "REGISTER_FACTORY(pFramework, \"Aliens/Alien\", CAlien, true);")
string(FIND "${coop_factory_source}" "${coop_alien_registration}" coop_alien_found)
if(coop_alien_found LESS 0)
    message(FATAL_ERROR "The pinned Alien factory patch no longer matches its source.")
endif()
string(REPLACE "${coop_alien_registration}" "REGISTER_FACTORY(pFramework, \"Aliens/Alien\", CCoopAlien, true);"
    coop_factory_source "${coop_factory_source}")
# Troopers, Scouts and Hunters take the server AI's movement and grabs the same way.
foreach(coop_alien_class Trooper Scout Hunter)
    set(coop_alien_class_registration "REGISTER_FACTORY(pFramework, \"Aliens/${coop_alien_class}\", C${coop_alien_class}, true);")
    string(FIND "${coop_factory_source}" "${coop_alien_class_registration}" coop_alien_class_found)
    if(coop_alien_class_found LESS 0)
        message(FATAL_ERROR "The pinned ${coop_alien_class} factory patch no longer matches its source.")
    endif()
    string(REPLACE "${coop_alien_class_registration}"
        "REGISTER_FACTORY(pFramework, \"Aliens/${coop_alien_class}\", CCoop${coop_alien_class}, true);"
        coop_factory_source "${coop_factory_source}")
endforeach()
string(REPLACE "#include \"Alien.h\"" "#include \"Alien.h\"
#include \"CoopAliens.h\""
    coop_factory_source "${coop_factory_source}")
set(COOP_GAME_FACTORY "${CMAKE_BINARY_DIR}/generated/GameFactory.cpp")
set(coop_rules_registration "REGISTER_FACTORY(pFramework, \"GameRules\", CGameRules, false);")
string(FIND "${coop_factory_source}" "${coop_rules_registration}" coop_rules_found)
if(coop_rules_found LESS 0)
    message(FATAL_ERROR "The pinned GameRules factory patch no longer matches its source.")
endif()
string(REPLACE "${coop_rules_registration}" "REGISTER_FACTORY(pFramework, \"GameRules\", CCoopRules, false);"
    coop_factory_source "${coop_factory_source}")
string(REPLACE "#include \"GameRules.h\"" "#include \"GameRules.h\"\n#include \"CoopRules.h\""
    coop_factory_source "${coop_factory_source}")
set(coop_previous_factory "")
if(EXISTS "${COOP_GAME_FACTORY}")
    file(READ "${COOP_GAME_FACTORY}" coop_previous_factory)
endif()
if(NOT coop_previous_factory STREQUAL coop_factory_source)
    file(WRITE "${COOP_GAME_FACTORY}" "${coop_factory_source}")
endif()
