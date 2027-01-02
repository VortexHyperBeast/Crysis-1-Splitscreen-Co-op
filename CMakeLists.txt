cmake_minimum_required(VERSION 3.24)
project(CrysisCoop VERSION 0.3.43.9 DESCRIPTION "Crysis cooperative mod" LANGUAGES C CXX RC)

if(NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "CrysisCoop currently requires the x64 MSVC toolchain.")
endif()

include(FetchContent)
set(CRYSIS_SDK_COMMIT af3cb7a01f651b12a70d1917f295000977109f11)
FetchContent_Declare(crysis_sdk
    GIT_REPOSITORY https://github.com/ccomrade/c1-mod-sdk.git
    GIT_TAG ${CRYSIS_SDK_COMMIT}
)

# Reuse the pinned SDK without copying or editing its sources.
FetchContent_MakeAvailable(crysis_sdk)
find_package(Git REQUIRED)
execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${crysis_sdk_SOURCE_DIR}" rev-parse HEAD
    RESULT_VARIABLE sdk_git_result OUTPUT_VARIABLE sdk_head OUTPUT_STRIP_TRAILING_WHITESPACE)
if(NOT sdk_git_result EQUAL 0 OR NOT sdk_head STREQUAL CRYSIS_SDK_COMMIT)
    message(FATAL_ERROR "The SDK checkout must be at ${CRYSIS_SDK_COMMIT}.")
endif()
execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${crysis_sdk_SOURCE_DIR}" status --porcelain --untracked-files=no
    RESULT_VARIABLE sdk_status_result OUTPUT_VARIABLE sdk_changes)
if(NOT sdk_status_result EQUAL 0 OR NOT sdk_changes STREQUAL "")
    message(FATAL_ERROR "The SDK checkout has local tracked changes; use an unmodified checkout.")
endif()

# The upstream target uses the top-level CMAKE_PROJECT_NAME. Generate checked
# adaptations of the required SDK units, retaining the unmodified checkout.
include(cmake/PatchShotValidator.cmake)
include(cmake/PatchNanoSuit.cmake)
include(cmake/PatchGruntFactory.cmake)
include(cmake/PatchMenus.cmake)
include(cmake/PatchCombat.cmake)
include(cmake/PatchActor.cmake)
include(cmake/PatchAliens.cmake)
include(cmake/PatchNavigation.cmake)
include(cmake/PatchObjectives.cmake)
include(cmake/PatchTornado.cmake)
include(cmake/PatchVehicleMovement.cmake)
include(cmake/PatchGunTurret.cmake)
include(cmake/PatchLam.cmake)
include(cmake/PatchSplitScreen.cmake)
include(cmake/PatchSplitTurret.cmake)
include(cmake/PatchHover.cmake)
get_target_property(sdk_sources CrysisCoop SOURCES)
set(mod_sources)
set(replaced_entries 0)
set(replaced_validators 0)
set(replaced_factories 0)
set(replaced_suits 0)
foreach(source IN LISTS sdk_sources)
    if(source STREQUAL "Code/Mod/GameDll.cpp")
        math(EXPR replaced_entries "${replaced_entries} + 1")
    elseif(source STREQUAL "Code/Mod/ShotValidator.cpp")
        list(APPEND mod_sources "${COOP_SHOT_VALIDATOR}")
        math(EXPR replaced_validators "${replaced_validators} + 1")
    elseif(source STREQUAL "Code/Mod/NanoSuit.cpp")
        list(APPEND mod_sources "${COOP_NANOSUIT}")
        math(EXPR replaced_suits "${replaced_suits} + 1")
    elseif(source STREQUAL "Code/Mod/GameFactory.cpp")
        list(APPEND mod_sources "${COOP_GAME_FACTORY}")
        math(EXPR replaced_factories "${replaced_factories} + 1")
    elseif(source STREQUAL "Code/Mod/Actor.cpp")
        list(APPEND mod_sources "${COOP_ACTOR}")
    elseif(source STREQUAL "Code/Mod/Environment/Tornado.cpp")
        list(APPEND mod_sources "${COOP_TORNADO}")
    elseif(source STREQUAL "Code/Mod/VehicleMovementBase.cpp")
        list(APPEND mod_sources "${COOP_VEHICLE_MOVEMENT}")
    elseif(source STREQUAL "Code/Mod/GunTurret.cpp")
        list(APPEND mod_sources "${COOP_GUNTURRET}")
    elseif(source STREQUAL "Code/Mod/Lam.cpp")
        list(APPEND mod_sources "${COOP_LAM}")
    elseif(source STREQUAL "Code/Mod/Trooper.cpp")
        list(APPEND mod_sources "${COOP_TROOPER}")
    elseif(source STREQUAL "Code/Mod/HUD/HUDInterfaceEffects.cpp")
        list(APPEND mod_sources "${COOP_HUD_EFFECTS}")
    elseif(source STREQUAL "Code/Mod/FlashAnimation.cpp")
        list(APPEND mod_sources "${COOP_FLASH_ANIMATION}")
    elseif(source STREQUAL "Code/Mod/HUD/HUDScopes.cpp")
        list(APPEND mod_sources "${COOP_HUD_SCOPES}")
    elseif(source STREQUAL "Code/Mod/HUD/HUDCommon.cpp")
        list(APPEND mod_sources "${COOP_HUD_COMMON}")
    elseif(source STREQUAL "Code/Mod/HUD/HUDAirStrike.cpp")
        list(APPEND mod_sources "${COOP_HUD_AIRSTRIKE}")
    elseif(source STREQUAL "Code/Mod/PlayerInput.cpp")
        list(APPEND mod_sources "${COOP_PLAYER_INPUT}")
    elseif(source STREQUAL "Code/Mod/ScriptBind_GameRules.cpp")
        list(APPEND mod_sources "${COOP_SCRIPTBIND_GAMERULES}")
    elseif(source STREQUAL "Code/Mod/PlayerMovement.cpp")
        list(APPEND mod_sources "${COOP_PLAYER_MOVEMENT}")
    elseif(source STREQUAL "Code/Mod/Menus/MPHub.cpp")
        list(APPEND mod_sources "${COOP_MPHUB}")
    elseif(source STREQUAL "Code/Mod/Menus/CreateGame.cpp")
        list(APPEND mod_sources "${COOP_CREATEGAME}")
    elseif(source STREQUAL "Code/Mod/Menus/MultiplayerMenu.cpp")
        list(APPEND mod_sources "${COOP_MULTIPLAYERMENU}")
    elseif(source STREQUAL "Code/Mod/Menus/FlashMenuObject.cpp")
        list(APPEND mod_sources "${COOP_FLASHMENUOBJECT}")
    elseif(source MATCHES "^Code/Mod/(Item|ItemResource|Weapon|WeaponClientServer|WeaponEvent|Single|Rapid|Shotgun|Bullet|HUD/HUDCrosshair|Melee|OffHand|VehicleWeapon|GameRulesClientServer|AmmoPickup|Rocket|FreezingBeam)\\.cpp$")
        string(REPLACE "Code/Mod/" "${CMAKE_BINARY_DIR}/generated/" combat_source "${source}")
        list(APPEND mod_sources "${combat_source}")
    elseif(source MATCHES "^Code/Mod/(HUD/(HUD|HUDRadar|HUDMissionObjectiveSystem|HUDTextEvents|HUDTagNames|ScriptBind_HUD)|Nodes/HUDNodes)\\.cpp$")
        string(REPLACE "Code/Mod/" "${CMAKE_BINARY_DIR}/generated/" objective_source "${source}")
        list(APPEND mod_sources "${objective_source}")
    else()
        list(APPEND mod_sources "${crysis_sdk_SOURCE_DIR}/${source}")
    endif()
endforeach()
# The units that share out driving and turret, in the place of the SDK's or of an earlier patch's.
foreach(from to IN ZIP_LISTS coop_turret_from coop_turret_to)
    list(FIND mod_sources "${from}" place)
    if(place LESS 0)
        message(FATAL_ERROR "The turret patch has no place for ${from}.")
    endif()
    list(REMOVE_AT mod_sources ${place})
    list(APPEND mod_sources "${to}")
endforeach()
if(NOT replaced_entries EQUAL 1 OR NOT replaced_validators EQUAL 1 OR NOT replaced_factories EQUAL 1 OR NOT replaced_suits EQUAL 1)
    message(FATAL_ERROR "Unexpected SDK entry-point layout.")
endif()
set_property(TARGET CrysisCoop PROPERTY SOURCES "${mod_sources}")
target_sources(CrysisCoop PRIVATE Code/GameDll.cpp Code/CoopGame.cpp Code/NetworkProbe.cpp Code/AIProbe.cpp Code/CoopGrunt.cpp Code/CoopRules.cpp Code/CoopPlayer.cpp Code/CoopSleep.cpp Code/CoopIntro.cpp Code/CoopFlow.cpp Code/CoopMode.cpp Code/CoopMenu.cpp Code/CoopText.cpp Code/CoopLobby.cpp Code/CoopVisibility.cpp Code/CoopReadability.cpp Code/CoopMaster.cpp Code/CoopNat.cpp)
target_sources(CrysisCoop PRIVATE Code/CoopCombat.cpp Code/CoopAliens.cpp Code/CoopWarrior.cpp Code/CoopAIActivation.cpp Code/CoopEntityUpdate.cpp Code/CombatProbe.cpp)
target_sources(CrysisCoop PRIVATE Code/VehicleProbe.cpp Code/TacProbe.cpp)
target_sources(CrysisCoop PRIVATE Code/CoopSceneSounds.cpp Code/EffectsProbe.cpp Code/TerrainSprites.cpp)
target_sources(CrysisCoop PRIVATE Code/CoopObjectives.cpp Code/CoopRadar.cpp Code/CoopRevive.cpp)
target_sources(CrysisCoop PRIVATE Code/CoopNavigation.cpp Code/CoopSpawnTemplates.cpp)
target_sources(CrysisCoop PRIVATE Code/NavigationProbe.cpp Code/CoopVTOL.cpp)
target_sources(CrysisCoop PRIVATE Code/SplitScreen.cpp Code/SplitControls.cpp Code/SplitMenu.cpp Code/SplitLook.cpp Code/SplitTurret.cpp Code/SplitChat.cpp Code/SplitTest.cpp Code/SplitMemory.cpp)
# Menu text is Turkish UTF-8, which is what Flash expects.
set_source_files_properties(Code/CoopMenu.cpp Code/CoopText.cpp Code/CoopLobby.cpp PROPERTIES COMPILE_OPTIONS /utf-8)
target_link_libraries(CrysisCoop PRIVATE ws2_32 winhttp bcrypt shell32)
target_include_directories(CrysisCoop PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/Code" "${CMAKE_BINARY_DIR}/generated" "${crysis_sdk_SOURCE_DIR}/Code/Mod/Menus")
target_include_directories(CrysisCoop PRIVATE "${crysis_sdk_SOURCE_DIR}/Code/Mod/HUD")
# Keep a local symbol/address map for diagnosing launcher crash logs.
target_link_options(CrysisCoop PRIVATE "/MAP:${CMAKE_BINARY_DIR}/CrysisCoop.map")
configure_file(Code/BuildInfo.h.in generated/BuildInfo.h @ONLY)

set(mod_package "${CMAKE_BINARY_DIR}/package/CrysisCoop")
set_target_properties(CrysisCoop PROPERTIES
    OUTPUT_NAME CrysisCoop
    LIBRARY_OUTPUT_DIRECTORY "${mod_package}/Bin64"
    RUNTIME_OUTPUT_DIRECTORY "${mod_package}/Bin64"
)
configure_file(Mod/info.xml.in "${mod_package}/info.xml" @ONLY)
# The two controllers on the CONTROLS page and the view of the game on the page CHAT (from a test run of ours): plain files,
# so that anybody can put other pictures there.
foreach(picture controller-xbox controller-playstation chat-preview)
    configure_file(Mod/Game/Textures/SplitScreen/${picture}.dds "${mod_package}/Game/Textures/SplitScreen/${picture}.dds" COPYONLY)
endforeach()
configure_file(Mod/Game/Scripts/Entities/Triggers/AreaTrigger.lua "${mod_package}/Game/Scripts/Entities/Triggers/AreaTrigger.lua" COPYONLY)
configure_file(Mod/Game/Scripts/AI/Behaviors/Personalities/FollowerNPC/FollowerNPCIdle.lua "${mod_package}/Game/Scripts/AI/Behaviors/Personalities/FollowerNPC/FollowerNPCIdle.lua" COPYONLY)
configure_file("${crysis_sdk_SOURCE_DIR}/LICENSE.txt" "${mod_package}/LICENSE-CryENGINE2-SDK.txt" COPYONLY)
configure_file(LICENSE "${mod_package}/LICENSE.txt" COPYONLY)

# Debug symbols (the test builds ship the PDB). The launcher is built by scripts/build-start.ps1.
target_compile_options(CrysisCoop PRIVATE /Zi /FS)
target_link_options(CrysisCoop PRIVATE /DEBUG /OPT:REF /OPT:ICF)
set_target_properties(CrysisCoop PROPERTIES PDB_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/symbols")
configure_file(THIRD_PARTY.md "${mod_package}/THIRD_PARTY.md" COPYONLY)

# The levels are built on the player's computer from their own Island files;
# the mod runs this program at start (Code/Levels/CoopLevels.cpp).
FetchContent_Declare(pugixml
    URL https://github.com/zeux/pugixml/releases/download/v1.14/pugixml-1.14.tar.gz
    URL_HASH SHA256=2f10e276870c64b1db6809050a75e11a897a8d7456c4be5c6b2e35a11168a015
    SOURCE_SUBDIR none
)
FetchContent_Declare(miniz
    URL https://github.com/richgel999/miniz/releases/download/3.0.2/miniz-3.0.2.zip
    URL_HASH SHA256=ada38db0b703a56d3dd6d57bf84a9c5d664921d870d8fea4db153979fb5332c5
    SOURCE_SUBDIR none
)
# A missing SOURCE_SUBDIR only downloads; the sources join the target below.
FetchContent_MakeAvailable(pugixml miniz)
configure_file(Code/Levels/CoopLevels.rc.in generated/CoopLevels.rc @ONLY)
add_executable(CrysisCoopLevels
    Code/Levels/CoopLevels.cpp
    "${CMAKE_BINARY_DIR}/generated/CoopLevels.rc"
    Code/Levels/CoopLevels.manifest
    "${pugixml_SOURCE_DIR}/src/pugixml.cpp"
    "${miniz_SOURCE_DIR}/miniz.c"
)
target_include_directories(CrysisCoopLevels PRIVATE "${pugixml_SOURCE_DIR}/src" "${miniz_SOURCE_DIR}")
target_compile_definitions(CrysisCoopLevels PRIVATE UNICODE _UNICODE _CRT_SECURE_NO_WARNINGS)
target_compile_options(CrysisCoopLevels PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/utf-8>)
target_link_libraries(CrysisCoopLevels PRIVATE bcrypt shell32)
set_target_properties(CrysisCoopLevels PROPERTIES
    CXX_STANDARD 20
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
    RUNTIME_OUTPUT_DIRECTORY "${mod_package}/Bin64"
)
add_dependencies(CrysisCoop CrysisCoopLevels)
configure_file("${pugixml_SOURCE_DIR}/LICENSE.md" "${mod_package}/LICENSE-pugixml.txt" COPYONLY)
configure_file("${miniz_SOURCE_DIR}/LICENSE" "${mod_package}/LICENSE-miniz.txt" COPYONLY)
