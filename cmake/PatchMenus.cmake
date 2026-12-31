# Open the original LAN menu without GameSpy and host co-op starts from it,
# without changing the pinned SDK checkout.
function(coop_write_menu source text output)
    set(path "${CMAKE_BINARY_DIR}/generated/${source}")
    set(previous "")
    if(EXISTS "${path}")
        file(READ "${path}" previous)
    endif()
    if(NOT previous STREQUAL text)
        file(WRITE "${path}" "${text}")
    endif()
    set(${output} "${path}" PARENT_SCOPE)
endfunction()

function(coop_replace_menu_fragment variable old new)
    string(FIND "${${variable}}" "${old}" found)
    if(found LESS 0)
        message(FATAL_ERROR "The pinned menu patch no longer matches: ${old}")
    endif()
    string(REPLACE "${old}" "${new}" patched "${${variable}}")
    set(${variable} "${patched}" PARENT_SCOPE)
endfunction()

file(READ "${crysis_sdk_SOURCE_DIR}/Code/Mod/Menus/MPHub.cpp" coop_hub_source)
string(REPLACE "\r\n" "\n" coop_hub_source "${coop_hub_source}")
coop_replace_menu_fragment(coop_hub_source
    "  case eGUC_enterLANlobby:\n    {\n      INetworkService *serv = gEnv->pNetwork->GetService(\"GameSpy\");\n      if(!serv || serv->GetState()!= eNSS_Ok)\n        break;\n    }\n"
    "  case eGUC_enterLANlobby:\n")
# Cancel GameSpy login screen and open server list directly for Internet game.
coop_replace_menu_fragment(coop_hub_source
    "case eGUC_internetGame:\n    {\n      INetworkService *serv = gEnv->pNetwork->GetService(\"GameSpy\");\n      if(!serv || serv->GetState() == eNSS_Initializing)\n        break;\n\t\t\tif(serv->GetState() == eNSS_Failed)\n\t\t\t{\n\t\t\t\tShowError(\"Online support for Crysis is no longer available.\");\n\t\t\t\tbreak;\n\t\t\t}\n\t\t\tCheckTSPIPs();\n\t\t\tIPatchCheck* pc = serv->GetPatchCheck();\n\t\t\tif(pc->IsUpdateAvailable())\n\t\t\t{\n\t\t\t\tShowYesNoDialog(\"@ui_patch_warning\",\"patch\");\n\t\t\t\tbreak;\n\t\t\t}\n    }\n\t\tif(!m_profile || !m_profile->IsLoggedIn())\n    {\n      TryLogin(true);\n    }\n    else\n      SwitchToLobby();\n    break;\n  "
    "case eGUC_internetGame:\n    SwitchToLobby();\n    break;\n  ")
coop_replace_menu_fragment(coop_hub_source
    "\t\tif(gs->GetState() == eNSS_Initializing)\n\t\t\tg_pGame->BlockingProcess(&GameSpyCheck);\n"
    "")
# A failed join should say what to check.
coop_replace_menu_fragment(coop_hub_source
    "#include \"MPHub.h\"\n"
    "#include \"MPHub.h\"\n#include \"CoopMenu.h\"\n")
foreach(cause Timeout ResolveFailed ICMPError CantConnect)
    string(REGEX REPLACE "\\{eDC_${cause},\"@ui_menu_disconnect_[A-Za-z]+\"\\}" "{eDC_${cause},CCoopMenu::UnreachableText}"
        coop_patched_hub "${coop_hub_source}")
    if(coop_patched_hub STREQUAL coop_hub_source)
        message(FATAL_ERROR "The pinned menu patch no longer matches: eDC_${cause}")
    endif()
    set(coop_hub_source "${coop_patched_hub}")
endforeach()
# In multiplayer the Esc menu always opens on MULTIPLAYER (server browser), of no use in a split-screen
# game: start on its first page, where the SPLITSCREEN CO-OP button is.
coop_replace_menu_fragment(coop_hub_source
    "#include \"CoopMenu.h\"\n"
    "#include \"CoopMenu.h\"\nnamespace SplitScreen { bool Enabled(); }\n")
coop_replace_menu_fragment(coop_hub_source
    "  m_currentScreen->SetVariable(\"MainWindow\",2);\n"
    "  if(SplitScreen::Enabled())\n  {\n    m_currentScreen->SetVariable(\"MainWindow\",-1);\n    return;\n  }\n  m_currentScreen->SetVariable(\"MainWindow\",2);\n")
coop_write_menu(MPHub.cpp "${coop_hub_source}" COOP_MPHUB)

file(READ "${crysis_sdk_SOURCE_DIR}/Code/Mod/Menus/MultiplayerMenu.cpp" coop_mpmenu_source)
string(REPLACE "\r\n" "\n" coop_mpmenu_source "${coop_mpmenu_source}")
coop_replace_menu_fragment(coop_mpmenu_source
    "#include \"MultiplayerMenu.h\"\n"
    "#include \"MultiplayerMenu.h\"\n#undef GetCommandLine\n#undef GetUserName\n#include <winsock2.h>\n#include <ws2tcpip.h>\n#include \"CoopMaster.h\"\n#include \"CoopNat.h\"\n")
coop_replace_menu_fragment(coop_mpmenu_source
    "    if(m_browser->IsAvailable())\n    {\n        m_browser->SetListener(m_serverlist.get());\n        m_browser->Start(m_lan);\n        m_browser->Update();\n    }\n    m_serverlist->SetMenu(this);\n    if(!lan)\n    {\n      m_chat = serv->GetNetworkChat();\n      m_chatlist = std::make_unique<SChat>(this);\n      m_chat->SetListener(m_chatlist.get());\n      m_chat->Join();\n\t\t\tif(m_hub->GetProfile())\n\t\t\t\tm_hub->GetProfile()->InitUI(m_buddylist.get());\n    }\n"
    "    if(m_browser && m_browser->IsAvailable())\n    {\n        m_browser->SetListener(m_serverlist.get());\n        m_browser->Start(m_lan);\n        m_browser->Update();\n    }\n    m_serverlist->SetMenu(this);\n    if(!lan)\n    {\n      CCoopMaster::RequestRefresh();\n      m_chat = serv->GetNetworkChat();\n      if(m_chat)\n      {\n        m_chatlist = std::make_unique<SChat>(this);\n        m_chat->SetListener(m_chatlist.get());\n        m_chat->Join();\n      }\n\t\t\tif(m_hub->GetProfile())\n\t\t\t\tm_hub->GetProfile()->InitUI(m_buddylist.get());\n    }\n")
coop_replace_menu_fragment(coop_mpmenu_source
    "bool CMultiPlayerMenu::HandleFSCommand(EGsUiCommand cmd, const char* pArgs)\n{\n\tif(!m_browser)\n\t\treturn false;\n"
    "bool CMultiPlayerMenu::HandleFSCommand(EGsUiCommand cmd, const char* pArgs)\n{\n\tif(!m_browser && m_lan)\n\t\treturn false;\n")
coop_replace_menu_fragment(coop_mpmenu_source
    "  case 0:\n    m_ui->ClearServerList();\n    m_ui->StartUpdate();\n    m_ui->SetUpdateProgress(0,-1);\n    m_browser->Update();\n    break;\n"
    "  case 0:\n    m_ui->ClearServerList();\n    m_ui->StartUpdate();\n    m_ui->SetUpdateProgress(0,-1);\n    if(m_lan && m_browser) m_browser->Update();\n    else if(!m_lan) CCoopMaster::RequestRefresh();\n    break;\n")
coop_replace_menu_fragment(coop_mpmenu_source
    "  case 1:\n    for(int i=0;i<m_favouriteServers.size();++i)\n      m_browser->BrowseForServer(m_favouriteServers[i].ip,m_favouriteServers[i].port);\n    break;\n  case 2:\n    for(int i=0;i<m_recentServers.size();++i)\n      m_browser->BrowseForServer(m_recentServers[i].ip,m_recentServers[i].port);\n    break;\n"
    "  case 1:\n    if(m_browser) for(int i=0;i<m_favouriteServers.size();++i)\n      m_browser->BrowseForServer(m_favouriteServers[i].ip,m_favouriteServers[i].port);\n    break;\n  case 2:\n    if(m_browser) for(int i=0;i<m_recentServers.size();++i)\n      m_browser->BrowseForServer(m_recentServers[i].ip,m_recentServers[i].port);\n    break;\n")
coop_replace_menu_fragment(coop_mpmenu_source
    "void    CMultiPlayerMenu::StopServerListUpdate()\n{\n    m_browser->Stop();\n    m_ui->FinishUpdate();\n}\n"
    "void    CMultiPlayerMenu::StopServerListUpdate()\n{\n    if(m_browser) m_browser->Stop();\n    m_ui->FinishUpdate();\n}\n")
coop_replace_menu_fragment(coop_mpmenu_source
    "void CMultiPlayerMenu::SelectServer(int id)\n{\n\t//do feed UI with players&teams info\n  m_browser->UpdateServerInfo(id);\n}\n"
    "void CMultiPlayerMenu::SelectServer(int id)\n{\n  if(m_browser) m_browser->UpdateServerInfo(id);\n  else if(!m_lan)\n  {\n    CMPLobbyUI::SServerInfo svr;\n    if(m_ui->GetServer(id, svr))\n    {\n      CMPLobbyUI::SServerDetails details;\n      details.m_friendlyfire = false;\n      details.m_dedicated = true;\n      details.m_dx10 = true;\n      m_ui->SetServerDetails(details);\n    }\n  }\n}\n")
coop_replace_menu_fragment(coop_mpmenu_source
    "    if(m_lan)\n    {\n      uint ip = serv.m_publicIP;\n      string connect;\n      connect.Format(\"connect %d.%d.%d.%d:%d\",ip&0xFF,(ip>>8)&0xFF,(ip>>16)&0xFF,(ip>>24)&0xFF,serv.m_hostPort);\n      g_pGame->GetIGameFramework()->ExecuteCommandNextFrame(connect.c_str());\n    } \n    else\n      m_browser->CheckDirectConnect(serv.m_serverId,serv.m_hostPort);\n"
    "    if(m_lan)\n    {\n      uint ip = serv.m_publicIP;\n      string connect;\n      connect.Format(\"connect %d.%d.%d.%d:%d\",ip&0xFF,(ip>>8)&0xFF,(ip>>16)&0xFF,(ip>>24)&0xFF,serv.m_hostPort);\n      g_pGame->GetIGameFramework()->ExecuteCommandNextFrame(connect.c_str());\n    }\n    else\n    {\n      CCoopNat::ConnectToMasterServer(serv.m_serverId, serv.m_publicIP, serv.m_hostPort);\n    }\n")
coop_replace_menu_fragment(coop_mpmenu_source
    "\t\t\t\tm_menu->m_hub->ShowLoadingDlg(\"@ui_connecting_to\",pArgs);\n\t\t\t\tg_pGame->GetIGameFramework()->ExecuteCommandNextFrame(m_joinIpCmd.c_str());\n"
    "\t\t\t\tm_menu->m_hub->ShowLoadingDlg(\"@ui_connecting_to\",pArgs);\n\t\t\t\tCCoopNat::ConnectToAddress(pArgs);\n")
coop_replace_menu_fragment(coop_mpmenu_source
    "\t\t\tm_menu->m_hub->ShowLoadingDlg(\"@ui_connecting_to\", m_joinServerName.c_str());\n\t\t\tg_pGame->GetIGameFramework()->ExecuteCommandNextFrame(m_joinIpCmd.c_str());\n"
    "\t\t\tm_menu->m_hub->ShowLoadingDlg(\"@ui_connecting_to\", m_joinServerName.c_str());\n\t\t\tCCoopNat::ConnectToAddress(m_joinServerName.c_str());\n")
coop_replace_menu_fragment(coop_mpmenu_source
    "  case eGUC_join:\n    {\n\t\t\tif(m_menu->m_hub->IsIngame())\n\t\t\t{\n\t\t\t\tm_menu->m_hub->ShowYesNoDialog(\"@ui_disconnect_warning\",\"disconnect_join\");\n\t\t\t}\n\t\t\telse\n\t\t\t{\n\t\t\t\tm_menu->m_joiningServer = true;\n\t\t\t\tSServerInfo si;\n\t\t\t\tif(GetSelectedServer(si))\n\t\t\t\t{\n\t\t\t\t\tm_menu->m_hub->ShowLoadingDlg(\"@ui_connecting_to\",si.m_hostName.c_str());\n\t\t\t\t\tResetServerDetails();\n\t\t\t\t\tRefreshServer();\n\t\t\t\t}\n\t\t\t}\n    }\n    break;\n"
    "  case eGUC_join:\n    {\n\t\t\tif(m_menu->m_hub->IsIngame())\n\t\t\t{\n\t\t\t\tm_menu->m_hub->ShowYesNoDialog(\"@ui_disconnect_warning\",\"disconnect_join\");\n\t\t\t}\n\t\t\telse if(!m_menu->m_lan)\n\t\t\t{\n\t\t\t\tJoinSelectedServer();\n\t\t\t}\n\t\t\telse\n\t\t\t{\n\t\t\t\tm_menu->m_joiningServer = true;\n\t\t\t\tSServerInfo si;\n\t\t\t\tif(GetSelectedServer(si))\n\t\t\t\t{\n\t\t\t\t\tm_menu->m_hub->ShowLoadingDlg(\"@ui_connecting_to\",si.m_hostName.c_str());\n\t\t\t\t\tResetServerDetails();\n\t\t\t\t\tRefreshServer();\n\t\t\t\t}\n\t\t\t}\n    }\n    break;\n")
coop_replace_menu_fragment(coop_mpmenu_source
    "  case eGUC_displayServerList:\n    SetUpdateProgress(m_menu->m_browser->GetPendingQueryCount(),m_menu->m_browser->GetServerCount());\n    break;\n"
    "  case eGUC_displayServerList:\n    if (!m_menu->m_lan)\n    {\n      if (CCoopMaster::HasNewList())\n      {\n        ClearServerList();\n        const auto servers = CCoopMaster::GetServers();\n        for (size_t i = 0; i < servers.size(); ++i)\n        {\n          const auto& s = servers[i];\n          CMPLobbyUI::SServerInfo info;\n          info.m_serverId = static_cast<int>(i + 1);\n          info.m_hostName = s.serverName;\n          info.m_mapName = s.chapterName.empty() ? s.mapName : s.chapterName;\n          info.m_gameType = \"InstantAction\";\n          info.m_numPlayers = s.playerCount;\n          info.m_maxPlayers = s.maxPlayers;\n          info.m_private = s.hasPassword;\n          info.m_publicIP = inet_addr(s.ip.c_str());\n          info.m_hostPort = static_cast<ushort>(s.port);\n          info.m_publicPort = static_cast<ushort>(s.port);\n          info.m_ping = 50;\n          info.m_canjoin = true;\n          { char ver[256]; gEnv->pSystem->GetProductVersion().ToString(ver); info.m_gameVersion = ver; }\n          info.m_dx10 = true;\n          AddServer(info);\n        }\n        SetUpdateProgress(0, static_cast<int>(servers.size()));\n        FinishUpdate();\n      }\n    }\n    else if (m_menu->m_browser)\n      SetUpdateProgress(m_menu->m_browser->GetPendingQueryCount(),m_menu->m_browser->GetServerCount());\n    break;\n")
coop_replace_menu_fragment(coop_mpmenu_source
    "\t\tm_menu->m_browser->UpdateServerInfo(si.m_serverId);\n"
    "\t\tif(m_menu->m_browser) m_menu->m_browser->UpdateServerInfo(si.m_serverId);\n\t\telse if(m_menu->m_joiningServer) m_menu->OnRefreshComplete(true);\n")
coop_write_menu(MultiplayerMenu.cpp "${coop_mpmenu_source}" COOP_MULTIPLAYERMENU)

file(READ "${crysis_sdk_SOURCE_DIR}/Code/Mod/Menus/CreateGame.cpp" coop_create_source)
string(REPLACE "\r\n" "\n" coop_create_source "${coop_create_source}")
coop_replace_menu_fragment(coop_create_source
    "#include \"CreateGame.h\"\n"
    "#include \"CreateGame.h\"\n#include \"CoopGame.h\"\n")
# The rotation holds co-op start ids, so it must not reach the saved profile.
coop_replace_menu_fragment(coop_create_source
    "  ICVar* rot = gEnv->pConsole->GetCVar(\"sv_levelrotation\");\n"
    "  if(static_cast<CCoopGame*>(g_pGame)->Menu().Host(rotation, m_hub))\n    return;\n\n  ICVar* rot = gEnv->pConsole->GetCVar(\"sv_levelrotation\");\n")
coop_replace_menu_fragment(coop_create_source
    "\tm_player->Invoke0(\"resetMultiplayerLevel\");\n"
    "\tm_player->Invoke0(\"resetMultiplayerLevel\");\n\tCCoopMenu::ShowStarts(m_player);\n\treturn;\n")
coop_replace_menu_fragment(coop_create_source
    "\t\tILevelRotation* rot = pLevelSystem->GetLevelRotation();\n\t\tif(rot && rot->GetLength()>0)\n"
    "\t\tILevelRotation* rot = pLevelSystem->GetLevelRotation();\n\t\tif(rot)\n\t\t{\n\t\t\trot->Reset();\n\t\t\trot->AddLevel(CCoopMenu::StartId(0), \"InstantAction\");\n\t\t}\n\t\tif(rot && rot->GetLength()>0)\n")
coop_replace_menu_fragment(coop_create_source
    "\t\t\t\tstring desc = level;\n"
    "\t\t\t\tstring desc = CCoopMenu::StartName(level);\n")
coop_write_menu(CreateGame.cpp "${coop_create_source}" COOP_CREATEGAME)

# Escape invokes the root Flash onBack handler, which sends Resume even when
# the in-game menu's Resume button is disabled. Keep all Resume paths closed
# until the lobby starts, without altering the original menu asset.
file(READ "${crysis_sdk_SOURCE_DIR}/Code/Mod/Menus/FlashMenuObject.cpp" coop_flash_menu_source)
string(REPLACE "\r\n" "\n" coop_flash_menu_source "${coop_flash_menu_source}")
coop_replace_menu_fragment(coop_flash_menu_source
    "#include \"FlashMenuObject.h\"\n"
    "#include \"FlashMenuObject.h\"\n#include \"CoopRules.h\"\n#include \"CoopMenu.h\"\n")
# The co-op screen's "Show kills" box is a profile setting, like its difficulty.
coop_replace_menu_fragment(coop_flash_menu_source
    "\tif(g_pGame->GetOptions()->HandleFSCommand(szCommand, szArgs))\n\t\treturn;\n"
    "\tif(!stricmp(szCommand, \"CoopShowKills\"))\n\t{\n\t\tCCoopMenu::SetHostShowKills(szArgs && atoi(szArgs) != 0);\n\t\treturn;\n\t}\n\tif(g_pGame->GetOptions()->HandleFSCommand(szCommand, szArgs))\n\t\treturn;\n")
coop_replace_menu_fragment(coop_flash_menu_source
    "\telse if(!strcmp(szCommand,\"Resume\"))\n\t{\n"
    "\telse if(!strcmp(szCommand,\"Resume\"))\n\t{\n\t\tCCoopRules* rules = static_cast<CCoopRules*>(g_pGame->GetGameRules());\n\t\tif (rules && rules->Lobby().ClientWaiting()) return;\n")
# The split-screen screen is drawn over the main menu; while it is open the
# Flash menu behind it must not take mouse clicks.
coop_replace_menu_fragment(coop_flash_menu_source
    "void CFlashMenuObject::OnHardwareMouseEvent(int iX,int iY,EHARDWAREMOUSEEVENT eHardwareMouseEvent)\n{\n"
    "void CFlashMenuObject::OnHardwareMouseEvent(int iX,int iY,EHARDWAREMOUSEEVENT eHardwareMouseEvent)\n{\n\tif (SplitScreen::MenuOpen()) { static_cast<CCoopGame*>(g_pGame)->SplitMenu().WindowsClick(eHardwareMouseEvent); return; }\n\tif (SplitScreen::PadPlayer()) return;\n\tif (static_cast<CCoopGame*>(g_pGame)->SplitMenu().ButtonMouse(iX, iY, eHardwareMouseEvent)) return;\n")
coop_replace_menu_fragment(coop_flash_menu_source
    "void CFlashMenuObject::OnPostUpdate(float fDeltaTime)\n{\n"
    "void CFlashMenuObject::OnPostUpdate(float fDeltaTime)\n{\n\tSplitScreen::SetMenuVideo(m_stateEntryMovies != eEMS_Done);\n")
coop_replace_menu_fragment(coop_flash_menu_source
    "#include \"CoopMenu.h\"\n"
    "#include \"CoopMenu.h\"\n#include \"CoopGame.h\"\n#include \"SplitScreen.h\"\n#include \"SplitTest.h\"\n")
# The D-pad and the arrow keys reach our button too: it is no button the Flash menu knows, so its own
# search for the next one must not move the cursor away again.
coop_replace_menu_fragment(coop_flash_menu_source
    "\tif(IsActive())\n\t{\n\t\t//handling skip and back stuff\n"
    "\t// Any button ends the videos before the main menu, all of them at once.\n\tif(IsActive() && m_stateEntryMovies < eEMS_Stop && !gEnv->pConsole->GetStatus() && SplitScreen::SkipsVideo(rInputEvent))\n\t{\n\t\tStopVideo();\n\t\tm_stateEntryMovies = eEMS_Stop;\n\t\tCryLogAlways(\"[SplitScreen] Videos before the menu skipped\");\n\t\treturn true;\n\t}\n\tif(!SplitScreen::PadPlayer() && static_cast<CCoopGame*>(g_pGame)->SplitMenu().ButtonKey(rInputEvent)) return true;\n\n\tif(IsActive())\n\t{\n\t\t//handling skip and back stuff\n")
# So that the log tells an ordinary end from a crash.
coop_replace_menu_fragment(coop_flash_menu_source
    "\telse if(!strcmp(szCommand,\"Quit\"))\n\t{\n"
    "\telse if(!strcmp(szCommand,\"Quit\"))\n\t{\n\t\tCryLogAlways(\"[SplitScreen] Quit chosen in the menu\");\n")
# Back from a game the videos were seen already.
coop_replace_menu_fragment(coop_flash_menu_source
    "\tif(g_pGameCVars->g_skipIntro==1)\n"
    "\tif(g_pGameCVars->g_skipIntro==1 || SplitScreen::NoVideos())\n")
# The pause menu in a running split-screen game. The original needs the Windows cursor, which a pad
# player's window doesn't have, and lists buttons of hidden pages: pad players get CSplitMenu's.
# The keyboard player gets that one with their pad's BACK; Esc keeps the original (or closes ours), with only the commands that are safe for the team.
coop_replace_menu_fragment(coop_flash_menu_source
    "\tif(gEnv->pSystem->IsEditor() || gEnv->pSystem->IsDedicated()) return;\n\n\t// prevent the menu of showing if the 'Press Fire to start level' screen is present\n"
    "\tif(gEnv->pSystem->IsEditor() || gEnv->pSystem->IsDedicated()) return;\n\tif(bShow && !m_bUpdate && SplitScreen::Enabled() && g_pGame->GetIGameFramework()->GetClientChannel())\n\t{\n\t\tCSplitMenu& splitMenu = static_cast<CCoopGame*>(g_pGame)->SplitMenu();\n\t\tif(SplitScreen::PauseByPad())\n\t\t{\n\t\t\tsplitMenu.OpenPause();\n\t\t\treturn;\n\t\t}\n\t\tif(splitMenu.IsPaused())\n\t\t{\n\t\t\tsplitMenu.ClosePause();\n\t\t\treturn;\n\t\t}\n\t}\n\n\t// prevent the menu of showing if the 'Press Fire to start level' screen is present\n")
file(READ "${CMAKE_CURRENT_LIST_DIR}/snippets/SplitPauseCommand.inc" coop_pause_Command)
string(REPLACE "\r\n" "\n" coop_pause_Command "${coop_pause_Command}")
coop_replace_menu_fragment(coop_flash_menu_source
    "\tif(!stricmp(szCommand, \"CoopShowKills\"))\n"
    "${coop_pause_Command}\tif(!stricmp(szCommand, \"CoopShowKills\"))\n")
# Split windows are wider than the 4:3 loading screen: clear its sides to black, not grey.
coop_replace_menu_fragment(coop_flash_menu_source
    "\t\tif(m_pCurrentFlashMenuScreen != m_apFlashMenuScreens[MENUSCREEN_FRONTENDINGAME])\n\t\t{\n\t\t\tif(m_pVideoPlayer)"
    "\t\tif(SplitScreen::Enabled() && m_pCurrentFlashMenuScreen == m_apFlashMenuScreens[MENUSCREEN_FRONTENDLOADING])\n\t\t{\n\t\t\tColorF cSplitBlack(Col_Black);\n\t\t\tgEnv->pRenderer->ClearBuffer(FRT_CLEAR | FRT_CLEAR_IMMEDIATE, &cSplitBlack);\n\t\t}\n\t\tif(m_pCurrentFlashMenuScreen != m_apFlashMenuScreens[MENUSCREEN_FRONTENDINGAME])\n\t\t{\n\t\t\tif(m_pVideoPlayer)")
coop_write_menu(FlashMenuObject.cpp "${coop_flash_menu_source}" COOP_FLASHMENUOBJECT)
