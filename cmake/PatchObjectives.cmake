# Keep the pinned SDK untouched; adapt its campaign HUD entry points for co-op.
function(coop_objective_replace variable old new)
    string(FIND "${${variable}}" "${old}" found)
    if(found LESS 0)
        message(FATAL_ERROR "The pinned objective patch no longer matches: ${old}")
    endif()
    string(REPLACE "${old}" "${new}" patched "${${variable}}")
    set(${variable} "${patched}" PARENT_SCOPE)
endfunction()

foreach(unit HUD/HUD HUD/HUDRadar HUD/HUDMissionObjectiveSystem HUD/HUDTextEvents HUD/HUDTagNames HUD/ScriptBind_HUD Nodes/HUDNodes)
    file(READ "${crysis_sdk_SOURCE_DIR}/Code/Mod/${unit}.cpp" source)
    string(REPLACE "\r\n" "\n" source "${source}")
    coop_objective_replace(source "#include \"StdAfx.h\"" "#include \"StdAfx.h\"\n#include \"CoopObjectives.h\"")
    if(unit STREQUAL "HUD/ScriptBind_HUD")
        foreach(method SetObjectiveStatus GetObjectiveStatus SetObjectiveEntity SetMainObjective GetMainObjective)
            if(method STREQUAL "SetObjectiveStatus")
                set(signature "IFunctionHandler *pH,const char* pObjectiveID, int status, bool silent")
                set(hook "if (CoopObjectives::SetStatus(pObjectiveID, status, silent)) return pH->EndFunction();")
            elseif(method STREQUAL "GetObjectiveStatus")
                set(signature "IFunctionHandler* pH, const char* pObjectiveID")
                set(hook "if (CoopObjectives::Active()) return pH->EndFunction(CoopObjectives::GetStatus(pObjectiveID));")
            elseif(method STREQUAL "SetObjectiveEntity")
                set(signature "IFunctionHandler *pH,const char* pObjectiveID, ScriptHandle entityID")
                set(hook "if (CoopObjectives::SetEntity(pObjectiveID, (EntityId)entityID.n)) return pH->EndFunction();")
            elseif(method STREQUAL "SetMainObjective")
                set(signature "IFunctionHandler* pH, const char* pObjectiveID")
                set(hook "if (CoopObjectives::SetMain(pObjectiveID, true)) return pH->EndFunction();")
            else()
                set(signature "IFunctionHandler* pH")
                set(hook "if (CoopObjectives::Active()) return pH->EndFunction(CoopObjectives::GetMain());")
            endif()
            coop_objective_replace(source
                "int CScriptBind_HUD::${method}(${signature})\n{"
                "int CScriptBind_HUD::${method}(${signature})\n{\n\t${hook}")
        endforeach()
    elseif(unit STREQUAL "Nodes/HUDNodes")
        coop_objective_replace(source "SAFE_HUD_FUNC(SetMainObjective(v.c_str(), false));"
            "if (!CoopObjectives::SetMain(v.c_str(), false)) { SAFE_HUD_FUNC(SetMainObjective(v.c_str(), false)); }")
        coop_objective_replace(source "SAFE_HUD_FUNC(SetMainObjective(v.c_str(), true));"
            "if (!CoopObjectives::SetMain(v.c_str(), true)) { SAFE_HUD_FUNC(SetMainObjective(v.c_str(), true)); }")
    elseif(unit STREQUAL "HUD/HUDMissionObjectiveSystem")
        coop_objective_replace(source "if(gEnv->bMultiplayer)\n\t\t\tfilename = \"Libs/UI/MP_Objectives.xml\";"
            "if(gEnv->bMultiplayer && !CoopObjectives::Active())\n\t\t\tfilename = \"Libs/UI/MP_Objectives.xml\";")
        # The SDK's 32-character buffer truncates Mods/.../Levels/.../objectives.xml.
        coop_objective_replace(source "CryFixedStringT<32> filename;" "string filename;")
    elseif(unit STREQUAL "HUD/HUDRadar")
        coop_objective_replace(source "//.. and mission objectives\n\tif(!gEnv->bMultiplayer)"
            "//.. and mission objectives\n\tif(!gEnv->bMultiplayer || CoopObjectives::Active())")
        # A co-op client has no AI: the server's states stand in for the
        # radar's AI queries (Code/CoopRadar.cpp), with the campaign's rules.
        coop_objective_replace(source "#include \"CoopObjectives.h\"" "#include \"CoopObjectives.h\"\n#include \"CoopRadar.h\"\nnamespace SplitScreen { const char* EntityName(const char* name); }")
        coop_objective_replace(source "textOnMap[id] = pTempActor->GetEntity()->GetName();" "textOnMap[id] = SplitScreen::EntityName(pTempActor->GetEntity()->GetName());")
        coop_objective_replace(source
            "\t\t\t\t\tunknownEnemyObject = true;\n\t\t\t\t}\n\t\t\t\telse if(tempActor && gEnv->bMultiplayer)"
            "\t\t\t\t\tunknownEnemyObject = true;\n\t\t\t\t}\n\t\t\t\telse if(CoopRadar::UnknownEnemy(id))\n\t\t\t\t{\n\t\t\t\t\tisOnRadar = true;\n\t\t\t\t\tunknownEnemyObject = true;\n\t\t\t\t}\n\t\t\t\telse if(tempActor && gEnv->bMultiplayer)")
        coop_objective_replace(source "\t\t\tbool checkDriver = false;\n\t\t\tif(pAIObject)\n\t\t\t{"
            "\t\t\tbool checkDriver = false;
\t\t\tint coopState = 0;
\t\t\tif(!pAIObject && CoopRadar::State(id, coopState))
\t\t\t{
\t\t\t\tconst int coopAlert = (coopState >> CCoopRadar::AlertShift) & 3;
\t\t\t\tif(coopState & CCoopRadar::Hostile)
\t\t\t\t{
\t\t\t\t\tfriendly = EEnemy;
\t\t\t\t\tif(unknownEnemyObject)
\t\t\t\t\t{
\t\t\t\t\t\tif(coopAlert < 1)
\t\t\t\t\t\t\tcontinue;
\t\t\t\t\t\tif(distSq > 225.0f)
\t\t\t\t\t\t\tcontinue;
\t\t\t\t\t\telse if(distSq > 25.0f)
\t\t\t\t\t\t\tfAlpha -= 0.5f - ((225.0f - distSq) * 0.0025f);
\t\t\t\t\t\tif(tempActor && CoopRadar::KeepsAggressors())
\t\t\t\t\t\t\tAddToRadar(id);
\t\t\t\t\t}
\t\t\t\t\tif(1 == coopAlert)
\t\t\t\t\t{
\t\t\t\t\t\tfAlpha = 0.65f + fCos * 0.35f;
\t\t\t\t\t\tfriendly = EAggressor;
\t\t\t\t\t}
\t\t\t\t\telse if(2 == coopAlert)
\t\t\t\t\t{
\t\t\t\t\t\tfAlpha = 0.65f + fCos * 0.35f;
\t\t\t\t\t\tfriendly = ESelf;
\t\t\t\t\t}
\t\t\t\t}
\t\t\t\telse
\t\t\t\t\tfriendly = ((coopState & CCoopRadar::Driven) || mate) ? EFriend : ENeutral;
\t\t\t}
\t\t\telse if(pAIObject)
\t\t\t{")
        coop_objective_replace(source
            "\tif(!gEnv->bMultiplayer)\n\t{\n\t\tSAIDetectionLevels levels;\n\t\tgEnv->pAISystem->GetDetectionLevels(0, levels);"
            "\tif(!gEnv->bMultiplayer || CoopRadar::Remote())\n\t{\n\t\tSAIDetectionLevels levels;\n\t\tif(CoopRadar::Remote())\n\t\t\tCoopRadar::DetectionLevels(levels);\n\t\telse\n\t\t\tgEnv->pAISystem->GetDetectionLevels(0, levels);")
        coop_objective_replace(source "if(m_fLastStealthValueStatic != fStealthValueStatic && !gEnv->bMultiplayer)"
            "if(m_fLastStealthValueStatic != fStealthValueStatic && (!gEnv->bMultiplayer || CoopRadar::Remote()))")
    elseif(unit STREQUAL "HUD/HUDTextEvents")
        # Plain co-op messages are UTF-8. The SDK sign-extends each byte into a
        # wchar_t, producing missing glyphs for Turkish characters in the HUD.
        coop_objective_replace(source "#include \"Menus/FlashMenuObject.h\""
            "#include \"Menus/FlashMenuObject.h\"\n#include \"CoopCombat.h\"\n#include \"CoopMode.h\"\n#include <windows.h>\n#undef min\n#undef max\n#undef DrawText")
        coop_objective_replace(source
            "NSKeyTranslation::ExpandToWChar(label, finalLocalizedString);"
            "wchar_t decoded[512];\n\t\tif (CoopObjectives::Active() && MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, label, -1, decoded, 512) > 0)\n\t\t\tfinalLocalizedString.assign(decoded);\n\t\telse\n\t\t\tNSKeyTranslation::ExpandToWChar(label, finalLocalizedString);")
        # Our pause menu covers the view: subtitles would run through its text. They go on once it closes.
        coop_objective_replace(source
            "\t\t\tm_animSubtitles.GetFlashPlayer()->Render();"
            "\t\t\tif (!SplitScreen::PadPaused()) m_animSubtitles.GetFlashPlayer()->Render();")
        coop_objective_replace(source "#include \"CoopCombat.h\"" "#include \"CoopCombat.h\"\n#include \"SplitButtons.h\"\nnamespace SplitControls { const char* HintWord(const char* action, const char* key, bool pad); }\nnamespace SplitScreen { bool PadPaused(); bool PadPlayer(); }")
        # The buttons in the game's own hints: named as this player has chosen, and by what they do in our pad layout.
        coop_objective_replace(source
            "const bool bPreferXI = g_pGame && g_pGame->GetMenu() && g_pGame->GetMenu()->IsControllerConnected() ? true : false;"
            "const bool bPreferXI = SplitScreen::PadPlayer() || (g_pGame && g_pGame->GetMenu() && g_pGame->GetMenu()->IsControllerConnected() ? true : false);")
        coop_objective_replace(source
            "bool bFound = LookupBindInfo(actionMapName, actionName, bPreferXI, gBindInfo);"
            "bool bFound = LookupBindInfo(actionMapName, actionName, bPreferXI, gBindInfo);\n\t\t\t\t\tCryFixedStringT<64> splitAction;\n\t\t\t\t\tTruncateToChar(actionName, splitAction);")
        coop_objective_replace(source
            "bFound = pLocMgr->LocalizeLabel(fullKeyName.c_str(), realKeyName);"
            "const char* splitWord = SplitControls::HintWord(splitAction.c_str(), keyName, SplitScreen::PadPlayer());\n\t\t\t\t\t\tif (*splitWord)\n\t\t\t\t\t\t{\n\t\t\t\t\t\t\tInsertString(inString, pos, splitWord);\n\t\t\t\t\t\t\tpos = inString.find(actionPrefix, pos+1);\n\t\t\t\t\t\t\tcontinue;\n\t\t\t\t\t\t}\n\t\t\t\t\t\tbFound = pLocMgr->LocalizeLabel(fullKeyName.c_str(), realKeyName);")
        # "split_test subtitle": a line that no sound and no text file belongs to.
        coop_objective_replace(source
            "\t\t\tconst bool bFound = pLocMgr->GetSubtitle(subtitleLabel, localizedString);"
            "\t\t\tbool bFound = pLocMgr->GetSubtitle(subtitleLabel, localizedString);\n\t\t\tif (!bFound && !strcmp(subtitleLabel, \"split_test\"))\n\t\t\t{\n\t\t\t\tlocalizedString = L\"TEST SUBTITLE: this line stays until it is switched off and is long enough for a second row of text.\";\n\t\t\t\tbFound = true;\n\t\t\t}")
        # The campaign has no kill log; multiplayer lists every NPC and player death.
        # The host's "Show kills" option keeps it, naming NPCs by their kind.
        coop_objective_replace(source
            "void CHUD::ObituaryMessage(EntityId targetId, EntityId shooterId, const char *weaponClassName, int material, int hit_type)\n{"
            "void CHUD::ObituaryMessage(EntityId targetId, EntityId shooterId, const char *weaponClassName, int material, int hit_type)\n{\n\tif (CoopCombat::Active() && !CoopCombat::ShowKills())\n\t\treturn;")
        coop_objective_replace(source
            "\tSUIWideString shooter(shooterName);\n\tSUIWideString target(targetName);\n"
            "\tSUIWideString shooter(shooterName);\n\tSUIWideString target(targetName);\n\tif (CoopCombat::Active())\n\t{\n\t\tshooter.m_string = CoopCombat::KillName(shooterId).c_str();\n\t\ttarget.m_string = CoopCombat::KillName(targetId).c_str();\n\t\tif (!CoopMode::QuietLog())\n\t\t\tCryLogAlways(\"[CrysisCoop] KILLFEED target=%u shooter=%u weapon=%s\", targetId, shooterId, weaponClassName ? weaponClassName : \"\");\n\t}\n")
        # A plain battle log line (a co-op revive notice) is UTF-8 as well.
        coop_objective_replace(source
            "\tpLocalizationMan->LocalizeString(msg, localizedString);"
            "\twchar_t decodedMsg[512];\n\tif (CoopObjectives::Active() && msg && msg[0] != '@' && MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, msg, -1, decodedMsg, 512) > 0)\n\t\tlocalizedString = decodedMsg;\n\telse\n\t\tpLocalizationMan->LocalizeString(msg, localizedString);")
    elseif(unit STREQUAL "HUD/HUDTagNames")
        # The campaign shows no names over characters. Only co-op players keep
        # their tags; NPCs get none when hit, from a spectator or in a vehicle.
        coop_objective_replace(source "#include \"GameRules.h\"" "#include \"GameRules.h\"\n#include \"CoopCombat.h\"")
        # Split-screen windows draw their own teammate tags (SplitMenu): the engine's small labels stay off.
        coop_objective_replace(source "#include \"CoopCombat.h\"" "#include \"CoopCombat.h\"\n#include \"SplitScreen.h\"")
        coop_objective_replace(source "void CHUDTagNames::Update()\n{" "void CHUDTagNames::Update()\n{\n\tif (SplitScreen::Enabled())\n\t\treturn;")
        coop_objective_replace(source "void CHUDTagNames::AddEnemyTagName(EntityId uiEntityId)\n{"
            "void CHUDTagNames::AddEnemyTagName(EntityId uiEntityId)\n{\n\tif (CoopCombat::Active())\n\t\treturn;")
        coop_objective_replace(source "\tCRY_ASSERT(pActor);\n\tif(!pActor)\n\t\treturn;"
            "\tCRY_ASSERT(pActor);\n\tif(!pActor || (CoopCombat::Active() && !pActor->IsPlayer()))\n\t\treturn;")
        coop_objective_replace(source "\t\tif(!pActor)\n\t\t\tcontinue;\n\n\t\tconst char *szRank"
            "\t\tif(!pActor || (CoopCombat::Active() && !pActor->IsPlayer()))\n\t\t\tcontinue;\n\n\t\tconst char *szRank")
    elseif(unit STREQUAL "HUD/HUD")
        # Co-op has a text chat of its own (Code/SplitChat.h), with the same key: the game's Flash window stays closed.
        coop_objective_replace(source
            "else if(action == rGameActions.hud_openchat || action == rGameActions.hud_openteamchat)\n\t{"
            "else if(action == rGameActions.hud_openchat || action == rGameActions.hud_openteamchat)\n\t{\n\t\tif (CoopObjectives::Active()) return true;")
        coop_objective_replace(source
            "if(!gEnv->bMultiplayer || m_currentGameRules == EHUD_POWERSTRUGGLE) //in multiplayer the objectives are set in the miniMap only"
            "if(!gEnv->bMultiplayer || CoopObjectives::Active() || m_currentGameRules == EHUD_POWERSTRUGGLE)")
        # The campaign HUD's hexagon under the threat bar shows the player's
        # exposure (SetStealthExposure); multiplayer loads Power Struggle's icons there.
        coop_objective_replace(source "void CHUD::LoadGameRulesHUD(bool load)\n{"
            "void CHUD::LoadGameRulesHUD(bool load)\n{\n  if (load && CoopObjectives::Active() && !m_animObjectivesTab.IsLoaded())\n  {\n    m_animObjectivesTab.Load(\"Libs/UI/HUD_MissionObjectives.gfx\", eFD_Left, eFAF_Visible);\n    m_animObjectivesTab.Invoke(\"showObjectives\", \"noAnim\");\n    m_animObjectivesTab.SetVisible(false);\n    m_animHexIcons.Unload();\n    m_animHexIcons.Load(\"Libs/UI/HUD_SP_HexIcons.gfx\", eFD_Left, eFAF_Visible);\n  }")
        coop_objective_replace(source "if(!gEnv->bMultiplayer)\n\t\tShowPDA(bShow, false);"
            "if(!gEnv->bMultiplayer || CoopObjectives::Active())\n\t\tShowPDA(bShow, false);")
        coop_objective_replace(source "m_animPDA.SetVisible(false);\n\t\t\tm_pHUDRadar->SetRenderMapOverlay(false);"
            "m_animPDA.SetVisible(false);\n\t\t\tif (CoopObjectives::Active()) m_animObjectivesTab.SetVisible(false);\n\t\t\tm_pHUDRadar->SetRenderMapOverlay(false);")
        coop_objective_replace(source "anim->Invoke(\"showPDA\", gEnv->bMultiplayer);"
            "anim->Invoke(\"showPDA\", gEnv->bMultiplayer && !CoopObjectives::Active());")
        # Campaign players are US; the co-op team has no MP faction selection.
        coop_objective_replace(source
            "if(pGameRules->GetTeamId(\"black\") == pGameRules->GetTeam(pActor->GetEntityId()))"
            "if(CoopObjectives::Active() || pGameRules->GetTeamId(\"black\") == pGameRules->GetTeam(pActor->GetEntityId()))")
        coop_objective_replace(source
            "else if(action == rGameActions.hud_show_multiplayer_scoreboard && activationMode == eIS_Pressed)"
            "else if(CoopObjectives::Active() && action == rGameActions.hud_show_multiplayer_scoreboard)\n\t{\n\t\tif (activationMode == eIS_Pressed && (m_pModalHUD == NULL || m_pModalHUD == &m_animPDA))\n\t\t{\n\t\t\tCryLogAlways(\"[SplitScreen] Map %s\", m_animObjectivesTab.GetVisible() ? \"closed\" : \"opened\");\n\t\t\tShowObjectives(!m_animObjectivesTab.GetVisible());\n\t\t}\n\t\tfilterOut = false;\n\t}\n\telse if(action == rGameActions.hud_show_multiplayer_scoreboard && activationMode == eIS_Pressed)")
        # Split-screen: Back also votes to skip cutscenes; a tap on it during or
        # just after a skip vote must not open the menu.
        coop_objective_replace(source "if(m_fBackPressedTime && (now-m_fBackPressedTime)<0.2f)"
            "if(m_fBackPressedTime && (now-m_fBackPressedTime)<0.3f && !SplitScreen::BackReserved())")
        # 0.3 s instead of 0.2 s for a tap: at 30 fps a normal press could already count as held.
        coop_objective_replace(source "if((now.GetSeconds()-m_fBackPressedTime)>0.2f)" "if((now.GetSeconds()-m_fBackPressedTime)>0.3f)")
        # Nor may a hold that began with the vote open the objectives once the scene is over.
        coop_objective_replace(source "\t\t\tm_fBackPressedTime = 0.0f;\n\t\t\tOnAction(g_pGame->Actions().hud_show_multiplayer_scoreboard, eIS_Pressed, 1);"
            "\t\t\tm_fBackPressedTime = 0.0f;\n\t\t\tif(!SplitScreen::BackReserved())\n\t\t\t\tOnAction(g_pGame->Actions().hud_show_multiplayer_scoreboard, eIS_Pressed, 1);")
        coop_objective_replace(source "#include \"CoopObjectives.h\"" "#include \"CoopObjectives.h\"\n#include \"SplitScreen.h\"")
    endif()
    set(output "${CMAKE_BINARY_DIR}/generated/${unit}.cpp")
    get_filename_component(directory "${output}" DIRECTORY)
    file(MAKE_DIRECTORY "${directory}")
    set(previous "")
    if(EXISTS "${output}")
        file(READ "${output}" previous)
    endif()
    if(NOT previous STREQUAL source)
        file(WRITE "${output}" "${source}")
    endif()
endforeach()
