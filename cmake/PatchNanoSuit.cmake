# Adapt the pinned SDK without mutating its checkout or duplicating the source.
# All original Crytek notices remain in the generated translation unit.
file(READ "${crysis_sdk_SOURCE_DIR}/Code/Mod/NanoSuit.cpp" coop_nanosuit_source)
string(REPLACE "\r\n" "\n" coop_nanosuit_source "${coop_nanosuit_source}")

# A player's suit mode is chosen on the owning client, whose HUD gates it. The
# level FlowGraph removes and later repairs the first player's modes on the
# headless server, but ActivateMode only restores a mode for a client with a
# HUD, so the server copy kept rejecting every mode: AI, the other player and
# the server energy drain all saw that player stuck in armor. Accept the mode
# the owner already validated. AI suits are server-owned and replicate their
# mode on eEA_GameServerDynamic in CCoopGrunt, so skip client-aspect SetMode
# for non-player actors while keeping the stream layout intact.
set(coop_nanosuit_old "\t\t\tif(ser.IsReading() && (mode != m_currentMode))\n\t\t\t\tSetMode((ENanoMode)mode);")
set(coop_nanosuit_new "\t\t\tif(ser.IsReading() && m_pOwner && m_pOwner->IsPlayer() && (mode != m_currentMode))\n\t\t\t{\n\t\t\t\tif (mode < NANOMODE_LAST)\n\t\t\t\t\tm_featureMask |= 1<<mode;\n\t\t\t\tSetMode((ENanoMode)mode);\n\t\t\t}")
string(FIND "${coop_nanosuit_source}" "${coop_nanosuit_old}" found)
if(found LESS 0)
    message(FATAL_ERROR "The pinned NanoSuit patch no longer matches its source.")
endif()
string(REPLACE "${coop_nanosuit_old}" "${coop_nanosuit_new}" coop_nanosuit_source "${coop_nanosuit_source}")

# Powering down the suit must not reject cleanup of an already playing loop.
# Death, the opening's broken suit and level teardown can all stop an inactive suit.
set(coop_nanosuit_old "if(!gEnv->pSoundSystem || !m_pOwner || !m_active)")
set(coop_nanosuit_new "if(!gEnv->pSoundSystem || !m_pOwner || (!m_active && !stopSound))")
string(FIND "${coop_nanosuit_source}" "${coop_nanosuit_old}" found)
if(found LESS 0)
    message(FATAL_ERROR "The pinned NanoSuit sound cleanup patch no longer matches its source.")
endif()
string(REPLACE "${coop_nanosuit_old}" "${coop_nanosuit_new}" coop_nanosuit_source "${coop_nanosuit_source}")

# The campaign uses the single-player suit: energy recharge (and the armor
# mode rates), the delay after spending energy, health regeneration delay
# after a hit, the speed mode sprint multiplier and its energy consumption.
# Multiplayer's deathmatch values (20 s recharge, 0.35 sprint multiplier,
# 50/s consumption, 3 s delays) apply outside co-op. The running loop's sound
# resync stays multiplayer.
set(coop_nanosuit_sp_branches
    "\t\tif (gEnv->bMultiplayer)\n\t\t\trechargeTime=g_pGameCVars->g_playerSuitEnergyRechargeTimeMultiplayer"
    "\tif (!gEnv->bMultiplayer)\n\t{\n\t\tif (value < m_energy)"
    "if (gEnv->bMultiplayer && ((value/NANOSUIT_ENERGY)<=0.2f)"
    "\tif (gEnv->bMultiplayer)\n\t\tm_energyRechargeDelay = MAX(m_energyRechargeDelay, 3.0f)"
    "\t\tif (gEnv->bMultiplayer)\n\t\t{\n\t\t\tif(m_energy >= 1.0f)"
    "float consumption=gEnv->bMultiplayer?")
foreach(coop_nanosuit_old IN LISTS coop_nanosuit_sp_branches)
    string(FIND "${coop_nanosuit_source}" "${coop_nanosuit_old}" found)
    if(found LESS 0)
        message(FATAL_ERROR "The pinned NanoSuit single-player patch no longer matches: ${coop_nanosuit_old}")
    endif()
    string(REPLACE "!gEnv->bMultiplayer" "!(gEnv->bMultiplayer && !CoopCombat::Active())" coop_nanosuit_new "${coop_nanosuit_old}")
    if(coop_nanosuit_new STREQUAL coop_nanosuit_old)
        string(REPLACE "gEnv->bMultiplayer" "(gEnv->bMultiplayer && !CoopCombat::Active())" coop_nanosuit_new "${coop_nanosuit_old}")
    endif()
    string(REPLACE "${coop_nanosuit_old}" "${coop_nanosuit_new}" coop_nanosuit_source "${coop_nanosuit_source}")
endforeach()
string(REPLACE "#include \"StdAfx.h\"" "#include \"StdAfx.h\"\n#include \"CoopCombat.h\"" coop_nanosuit_source "${coop_nanosuit_source}")

# A cinematic player stand-in has no CPlayer, but its fp3p upper skin uses the
# first-person arms UVs just like the local player's. Keep suit-mode materials aligned.
set(coop_nanosuit_old "if (isClient)\n\t\t\t\t\t\tpCharInstance->SetMaterial(pNanoMat->arms);")
set(coop_nanosuit_new "if (isClient || (!pActor && strstr(pCharInstance->GetFilePath(), \"_fp3p.\")))\n\t\t\t\t\t\tpCharInstance->SetMaterial(pNanoMat->arms);")
string(FIND "${coop_nanosuit_source}" "${coop_nanosuit_old}" found)
if(found LESS 0)
    message(FATAL_ERROR "The pinned NanoSuit fp3p material assignment no longer matches.")
endif()
string(REPLACE "${coop_nanosuit_old}" "${coop_nanosuit_new}" coop_nanosuit_source "${coop_nanosuit_source}")

# The cloak's sound mood (muffled, quieter world) is the listener's own: single
# player has one local suit wearer. Every client also runs SetCloak for remote
# players and nanosuit AI, so their cloaking muffled or unmuffled this player's
# audio. Restrict the cloak sound mood to the local client.
foreach(coop_cloak_mood IN ITEMS ENTER LEAVE)
    set(coop_nanosuit_old "\t\t\t\tSAFE_SOUNDMOODS_FUNC(AddSoundMood(SOUNDMOOD_${coop_cloak_mood}_CLOAK));")
    set(coop_nanosuit_new "\t\t\t\tif (m_pOwner->IsClient())\n\t\t\t\t\tSAFE_SOUNDMOODS_FUNC(AddSoundMood(SOUNDMOOD_${coop_cloak_mood}_CLOAK));")
    string(FIND "${coop_nanosuit_source}" "${coop_nanosuit_old}" found)
    if(found LESS 0)
        message(FATAL_ERROR "The pinned NanoSuit cloak sound mood no longer matches.")
    endif()
    string(REPLACE "${coop_nanosuit_old}" "${coop_nanosuit_new}" coop_nanosuit_source "${coop_nanosuit_source}")
endforeach()

# A player may change the suit during the game (SplitLook.cpp): the materials go by the model they wear now.
set(coop_nanosuit_old "\tint mode=m_currentMode;\n \tif (m_invulnerable)")
string(FIND "${coop_nanosuit_source}" "${coop_nanosuit_old}" found)
if(found LESS 0)
    message(FATAL_ERROR "The pinned NanoSuit player suit patch no longer matches its source.")
endif()
string(REPLACE "${coop_nanosuit_old}" "\tif (m_pOwner->IsPlayer())\n\t\tPrecache();\n\n${coop_nanosuit_old}" coop_nanosuit_source "${coop_nanosuit_source}")

# The bodies of the squad (SplitLook.cpp) wear the American suit, whatever folder they stand in.
set(coop_nanosuit_old "if (strstr(filePath, \"/us/\") == NULL)")
string(FIND "${coop_nanosuit_source}" "${coop_nanosuit_old}" found)
if(found LESS 0)
    message(FATAL_ERROR "The pinned NanoSuit squad patch no longer matches its source.")
endif()
string(REPLACE "${coop_nanosuit_old}" "if (strstr(filePath, \"/us/\") == NULL && !(m_pOwner->IsPlayer() && strstr(filePath, \"/story/\")))" coop_nanosuit_source "${coop_nanosuit_source}")

set(COOP_NANOSUIT "${CMAKE_BINARY_DIR}/generated/NanoSuit.cpp")
set(coop_previous_nanosuit_source "")
if(EXISTS "${COOP_NANOSUIT}")
    file(READ "${COOP_NANOSUIT}" coop_previous_nanosuit_source)
endif()
if(NOT coop_previous_nanosuit_source STREQUAL coop_nanosuit_source)
    file(WRITE "${COOP_NANOSUIT}" "${coop_nanosuit_source}")
endif()
