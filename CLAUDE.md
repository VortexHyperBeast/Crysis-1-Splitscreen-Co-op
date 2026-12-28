# CLAUDE.md: Crysis 1 split-screen co-op

Read this first. Keep it short; update "Current state" and "Known bugs" when they change.

## What this is
Local 1-4P split-screen co-op for the Crysis 1 campaign (1 monitor, Xbox pads, optional KB+M).
Built on **Kroniver/CrysisCoop** (networked co-op, imported at repo root, upstream c908315) plus our split layer:
one headless server + one windowed client per player, each client placed in a borderless screen region and
fed by its own pad.

## Branches and releases
- `claude/project-thread-wcklmf` = all code + test pre-releases after test132. Work here. (`claude/project-thread-epvhrs` = up to test132, `claude/project-thread-8453nc` = up to test113, `claude/project-thread-0bwplt` = up to test86; no longer updated.)
- `main` = front page only (README, docs/images banner/screenshots, licences) + official releases. Never merge code into main.
- Push = build. `.github/workflows/splitscreen.yml` runs on every push (windows-latest, pinned c1-mod-sdk, x64 Release)
  and publishes pre-release `CrysisSplitScreen-0.1.0-testN` (N = run number) with `CrysisCoop.pdb` in the zip.
- Use `[skip ci]` in the commit message when no build is wanted. Batch fixes per build.
- Owner does not build locally. Packaging fails if game files (.pak/.gfx/.swf) would be included.

## Layout (our parts)
- `Code/SplitScreen.cpp/.h`: window region/topmost, XInput remap via IAT, focus spoof, PlayerN rename, UDP connreset off,
  WM_CLOSE disconnect, commands.txt hook, progress.cfg, cutscene fullscreen (`-split_cinema`).
- `Code/SplitMenu.cpp/.h`: in-game SPLITSCREEN CO-OP screen (F2 or BACK+START), overlays drawn from `CCoopRules::Update`.
- `Code/SplitArt.h`: drawing and geometry of the pad icons, main menu button and pads page; no engine types, so it compiles and renders outside the game.
- `cmake/Patch*.cmake` + `cmake/snippets/SplitPad*.inc`: source patches applied to SDK game code at build
  (PatchSplitScreen = PlayerInput aspect/sticks, HUD bars, pad layout; PatchMenus; PatchObjectives).
- `Mod/SplitScreen/`: `PlaySplitScreen.cmd`, `PlaySplitScreen-Steam.cmd` (no argument = Steam start on/off, with Steam's `%command%` = play), `Play-SplitScreen.ps1` (launcher), README-SplitScreen.txt.
- `Code/Coop*.cpp`, `Code/Levels/`: CrysisCoop (rules, revive, AI, co-op level generator). `Docs/`: upstream docs
  (Architecture, KnownIssues, Troubleshooting...). `scripts/`: upstream build/test PowerShell.
- Args: client `-split_player N -split_pad P -split_rect x,y,w,h -split_kbm 1 -split_mute 1 -split_subtitles N -split_cinema x,y,w,h`;
  server `-split_players N` (`-devmode` needed for Lua in commands.txt; the clients need it too then, else "Connection attempt timed out"; launcher adds it since test92).

## Test routine
- Test PC: ROG Ally (`ROG-ALLY-1`) via Remote Control, Steam folder
  `C:\Program Files (x86)\Steam\steamapps\common\Crysis`. AMD GPU 1920x1080, no admin, no git. Its own pad = XInput slot 0.
- Test with ViGEm virtual pads yourself; don't ask the owner to plug in pads.
- **Never start or load single-player saves.** Never commit game files, tokens or real names.
- Test files: `Crysis\_splittest\testN\` (+ RESULTS.md). Run `_splittest\playthrough\work\loadcheck.ps1` after any level-generator change.
- Crash symbols: `llvm-symbolizer --obj=CrysisCoop.dll 0x180000000+offset` with the PDB from the release zip.
- Save tokens: one small screenshot per test, only error lines from logs. Show proof before calling something fixed;
  say what wasn't checked.

## Owner's working rules
- Big work: plan first, wait for "go". Small clear asks: just do. "Don't start yet" = only answer.
- Short status messages. Polished menus; README with banner/screenshots.
- Split-screen must be set up from the in-game menu, not only launcher args.
- Pad layout (default all players): L3 = sprint, B tap = crouch, B hold = prone, LB = binoculars, no push-to-talk.

## Current state (2026-12-28)
- test133: Steam start and resolution/scaling changes UNTESTED (the Ally is in use by others since 2026-12-28, do not use it until Vortex says so). Passed: normal start with PlaySplitScreen.cmd, two players side by side (subtitles, crosshair, vehicle panel).
  Steam: launch options `"...\PlaySplitScreen-Steam.cmd" %command%` -> `Play-SplitScreen.ps1 -Steam` (hidden console, dark start screen, `Wait-GameOver` stays until menu, launcher and windows are gone, so Steam shows the game as running).
  Resolution: `Get-Screens` (EnumDisplaySettings, real pixels) replaces Windows Forms' list; the main loop compares `Get-ScreenKey` and writes new views after two equal readings (Launcher.log "The screen changed", PlayerN.log "View now"). `RealPixels` in SplitScreen.cpp = placing in real pixels when the display scaling changes too. `Get-Regions` and `CSplitMenu::PlayerRect` must agree: upright = rows, 3 players on 32:9 = three in a row, default for 2 on 21:9 and wider = side by side.
  Narrow views (below 4:3): `cmake/snippets/SplitNarrowHud.inc` shrinks subtitles, messages and vehicle stats to fit; crosshair, scopes and markers stay.
- test135 (untested on Windows; the file editing was checked with sample files in pwsh): the mod sets Steam up itself (owner: "automated and built in"). `Offer-Steam` asks once at the first menu start (not with -TestHelpers or SPLIT_NOPAUSE), `Set-SteamStart` closes Steam, changes only 17300's LaunchOptions in userdata\<id>\config\localconfig.vdf (backup beside it), opens Steam again. Old options are kept in `steam.cfg` in the data folder; PlaySplitScreen-Steam.cmd double-clicked = on/off. Refuses while a Steam game runs or the file looks different. To check: does Steam keep the value after its restart?
- test134 (untested): c1-launcher v8 is in the zip. Vortex, 2026-12-28: its author agreed, credits required (README, README-SplitScreen.txt, THIRD_PARTY.md). CI fetches the official release and puts `Bin64\CrysisSplitScreen.exe` + `CrysisHeadlessServer.exe` into the zip (hash pinned in splitscreen.yml). The launcher only checks them now (`Test-C1Launcher`), no download.
- Pad: Y tap (< 0.5 s, thrown on release) = grenade, Y held 1 s = next kind; Fists are fine. RB is zoom in.
- test132 (untested): the option for several monitors is OFF at the owner's request (comes back later; don't test or offer it). Switches: `kSeveralMonitors` (SplitMenu.cpp) and `$severalMonitors` (Play-SplitScreen.ps1); saved layout 2 and `-Layout Monitors` become top/bottom. Restore the texts in both READMEs and PlaySplitScreen.cmd with it.
- test131 (all checks passed, no open bugs): `RestBehind` (SplitScreen.cpp): a window behind a scene draws the world every 5th frame (`e_render`) at max 20 fps; log "Behind the scene: resting / drawing again". Reckoning's opening, 4P, Player 1: 30.0/27.8 fps, test130 24.0/20.3 (test128 after 30 min: 15.8).
- test130 (cutscenes passed, 4P): cutscene flicker, seen once by the owner on test128: not seen on test130, original cause not proven (test128 did not reproduce it). Front window changes in normal play: 1 in 60 s (test128: 3.5 per second). Fault found by code reading: a window without `g_cinemaOn` went HWND_TOPMOST every 0.5 s against the covering one. Now `UpdateCover` (SplitScreen.cpp, 10x/s): each window publishes its scene state as window properties (`CrysisSplitScene`), cover = lead has a scene and no other window on the monitor is "playing"; all others stay behind the cover and show nothing (`ShowNothing`, empty window region); the order is set only when it is wrong. In the owner's case the log had all four in the scene, so that cause is not proven. Logs: "Over the scene at .." (what lies in front), "Scene covers / no longer covers the monitor", "Scene stays in this view: player N is not in one".
- test130/131: sizes and texts of the menus. `SplitArt::Fit`/`TextWidth` (font = about 0.47 of its size per letter, measured on the Ally) keep text inside boxes; use them for new lines. Pads page with a pad held shows `DropText`. The setup screen starts on START GAME (no help line there; down = CANCEL, then PLAYERS).
- test128 (ladder passed: Harbor 2244.3,2820.5 yaw 270; the wooden one at 2274,2819 has surface 180, not a usable ladder; climbing with Fists gave the FY71 back, minor): `split_test goto <player> <x> <y> <z> [yaw]` (yaw 90 = -x, 270 = +x) moves the player in their own window too (Lua SetWorldPos does not); WATCH also shows `usable=` = the server's own ladder check. Static collision shapes seem to load on demand (rays do it, GetEntitiesInBox does not; not proven).
- test127 (found 73/144 ladder parts, none to stand at): `split_test ladder` looks for the surface `mat_ladder` in the physics parts (what `CPlayer::IsLadderUsable` checks, on the client AND again on the server in `SvRequestGrabOnLadder`); if the server finds none, the player's window searches ("[SplitTest] LADDER"). test126 (by file name, found none; its grenade check passed). Ladders by the level files: Harbor workshop (2274,2819,102) and (2245,2820,106), Awakening (2628,2206,237), (2651,2188,235), (2650,2182,226).
- test125 (gun with bare fists on a client passed; ladder command broken): `split_test weapon <player> [class]`, `grenade <player>`, `ladder <player> [n]`; "[SplitTest] LOOK" (PlayerN.log: pickup=2 = X takes it, 0 = nothing) and "WATCH" (server: hands, ladder, items, grenades). An item is picked up only if the view passes within 0.45 m of its middle, max 1.75 m to the side of the eyes, nothing in between. Carrying/throwing objects and grabbing soldiers is off in multiplayer (`COffHand::CanPerformPickUp` checks items only).
- test124 (passed, 4P): `DisarmTeam` now sends ClClearInventory like a respawn (before, windows kept old Fists/OffHand/Binoculars and refused the new ones as unique); `UpdateNotTaken` swaps a leftover after 2.5 s; `UpdateServerHands` (server) = hands nil for 4 s while m_netItem is set, log "server hands: channel=..".
- test123 (failed for P2-P4, see test124): `UpdateBareHands` = hands empty and the holstered item gone for 1 s, outside scenes -> `TakeAnyItem` (primary, secondary, Fists, any); log "bare hands: took Fists of N items". Awakening's real order: walk into cine_3_mineCavern_trigger (2845,2602.5,197.5) -> cine_3_enterCavern -> Coop:RemoveAllItems at its end -> cine_3_prisoner (135 s) -> at 134.5 s cine_3_releaseplayer_dummy gives Fists/OffHand/Binoculars. Empty hands between the two scenes are on purpose. A respawn gives the weapon held at the last save point, not at death: intended.
- test122 (passed): client `CItem::PickUp` drops a unique item while the old one of its class is still in the inventory (old entity goes later) = returning player with nothing, also "ITEM sync gave up". `CoopItems::NotTaken` (PatchActor, ClPickUp) + `UpdateNotTaken` add it later, log "items: .. takes Fists after all"; `TakeAnyItem` falls back to Fists. `split_test swap 2 3` = two swaps at once.
- test121 (passed): pad requests carry `seq N` (`$padsSince`/`$lastPads` in the launcher refuse stale ones, and pads of a joining player), no join after "campaign complete", left.txt counts when the server restarts, `m_pausePadIndex` (held buttons of a swapped pad). `split_test subtitle on|off`, `split_test input FG_StartStuff 595 Trigger` (Reckoning's item swap), `split_test front 1 2 28` (mate beside the pause panel).
- test120 (no crash, ~1 fps slower, passed; Ascension's opening only watched for 45 s x3): client crash in Ascension's opening scene (Cry3DEngine+0x6CB78, RIP 0x3006CB78, read of null+0x160) = engine race: thread "ParticleUpdate" in `CParticleContainer::EmitParticles` uses freed effect geometry. `e_particles_thread` is now held at 0 (log "Particle thread off"); compare FRAMES with test118. Not caused by leaving. LEAVE waits for the end of a level load.
- test118 (passed, but subtitles under the pause panel not exercised): Esc menu starts on its first page (`CMPHub::OnShowIngameMenu` set MainWindow=2 = MULTIPLAYER in every multiplayer game; patched to -1 for split-screen), no subtitles while our pause menu is open (`PadPaused`), `split_test front 1 2`.
- test117 (passed): pads page takes mouse and pad together in the keyboard window (`SetMouse` whenever it is open there; `m_view.mouse` = last one used); `mouse.txt` also "key f2".
- test116 (menu button, setup screen, Y layout, sizes passed): panels drawn with GS_NODEPTHTEST (`DrawRect`), else near geometry cuts them; plus the "After test115" items below. Pads page: Y (pad) / L (keyboard) switches the 2P layout. No pause panel during scenes, on purpose (BACK = skip vote).
- test115 (passed): empty hands after a respawn with a SOCOM. Cause (from the test113 logs): client draws InstantAction's SOCOM, `ClSelectItemByName("SOCOM")` picks that same one, `Equip` then removes it, and the client inventory's current id points at an item that is gone, so `!GetCurrentItem()` checks never fire. `CCoopPlayer::UpdateLostItem` clears the id and selects the same class; log "item in the hands was removed: took SOCOM after ..". Also "Keyboard focus taken back".
- test114 (joins, leaves, takeover, pad moves by pad passed on test115; mouse on test117): drop-in/out, pads page, main menu button.
  `session.cfg` in the data folder is the truth about the running team: the launcher writes it (`Write-Session`, at any change of players, pads, layout or pads switched on), windows and server read it 5x/s (`UpdateTeam` in SplitScreen.cpp; `-split_session <launcher pid>` must match). Windows ask through `PlayerN\request.txt` ("pads 0 2 1 x end", "layout Vertical end"; checked in `Read-Request`).
  Launcher: `SplitPads` (C# thread) catches START taps; `Join-Pad` = takes over a player whose pad is off, else own old place, else a new player. New window first, then the others' views (`$joining`). The dark start screen stays behind the views.
  Player number = person (profile, name, weapons); the view = rank among those who are in. A pad move changes the pad only, never the window.
  Logs: "Team: N players now", "View now", "Player N: pad a -> b", "Notice:", "Asked the launcher:", "join: channel=.. is Player3, not Player2 who left"; with -TestHelpers "[SplitTest] TEAM ...", "[SplitTest] BUTTON shown=". Pause rows are now 0 resume, 1 splitscreen co-op, 2 look speed, 3 invert, 4 tags, 5 leave.
  Main menu button is shown while Flash `_root.StartMenu_Minimized` and `_root.QuitOpened` are 0; clicks come through `CFlashMenuObject::OnHardwareMouseEvent` -> `ButtonMouse`. After test115: D-pad/arrow right focuses it (`ButtonKey`, patched into `OnInputEvent`; log "BUTTON focused"), START in the setup screen only joins, and real mouse clicks/drags for tests go through `mouse.txt` (see `Code/SplitTest.h`; log "[SplitTest] MOUSE").
- All test108-113 checks passed; per build see CHANGELOG.md ("In short" on top = since test86). No open fixes.
- test120 (new player passed on test121): after `DisarmTeam` (Reckoning bridge scene, Awakening capture) a returning/dead/new player gets a teammate's items (`Equip`, log "items: channel=.. gets the same N items as ..").
- Not faults: in Reckoning everybody starts unarmed (`Player_Fleet` pack); the hands show AlienCloak (an item without a model) or Fists. Who joins without a stored inventory gets the chapter's own pack (Exodus: AlienMount, 22 items), others keep what they carried.
- Weapons: `team.cfg` beside progress.cfg = weapons per player at the chapter start (`KeepTeamInventory`/`LoadTeamInventory`, log "team weapons of the last session: ... fits=1"). No gun brought = the chapter's pack (`HasGun`, log "brought no gun"; not in Reckoning). Awakening's cine_3_enterCavern runs Coop:RemoveAllItems and gives back only Fists/OffHand/Binoculars; 9 guns lie near its exit.
- Empty hands after bleeding out (test111, Exodus): same cause as above, most likely; older safety check in `CCoopPlayer::UpdateItemSync`, log "empty hands after spawn".
- Launcher: `Get-MenuGraphics` gives every window the menu's graphics levels; `Keep-Log` keeps the last 5 logs each in "Old logs".
- Rejoin returns the vehicle seat (`UpdateSeatReturns`), else a free one in another team vehicle (`FreeTeamVehicle`).
- Logs with -TestHelpers: "[SplitTest] SETTINGS scene= drawn=WxH" (after test115: 2 s after every change of size), FRAMES every 30 s, HANDS at every change; also "Map opened/closed", "Pad N: BACK pressed/released", "BACK belongs to the skip vote".
- Stability: 45 min 4P Harbor (test102), 30 min 4P Paradise (test109), 20 min 4P Recovery (test112). Client memory grew ~1.5 MB/min in Harbor (probably the engine), flat in the other two.
- Onslaught tank gunners pass on test107 (view follows, both turn and fire; "SEATCHECK agrees=1"). Cause was the late vehicle reset on the client: reset 1.5 s before seating, client never resets a taken vehicle. `split_test gun N` presses for a gunner ("[SplitTest] GUN"). The driver never controls the mounted gun in co-op (`v_driverControlledMountedGuns` 0).
- Player 1's window is only full-screen size during scenes; over 15 min 4P it averaged 39 fps, the others 37. To hold BACK past a scene's natural end use ONE player (`split_test back 1 29 7`); two votes skip the scene in 2P.
- 4P chain Recovery to campaign end passed on test107 (`finish`, no real fights). `finish` can't complete Tank.Objective_03: nothing in the level's graph ever does, and nothing waits for it; not a fault. Before test112 a repeated `finish` started over and never got to exit step 2 (30 s after step 1), which looked like Onslaught not ending.
- `split_test keys` (passed on test109): real keys and mouse through Windows for the keyboard player; "[SplitTest] KEYS result OK/FAIL" per window, pad windows must show keyboard=0 mouse=0. P1's window must be in front.
- test111 (passed): empty hands after `RestoreSavedInventory` fixed (weapon put away in a vehicle/scene counts as current, else the first owned); proof: "[SplitTest] HANDS" in PlayerN.log, `hands=` in the server's "save inventory restored".
- Not proven in the game: several real monitors, a full playthrough by people with real fights. CONTINUE starts a chapter from its beginning: checkpoints live only in the server's memory.
- test89 pieces: rejoin gets old inventory (`Equip`, log "[SplitScreen] rejoin:"), respawn behind a teammate's vehicle (`GetSpawnLocation`, log "respawn behind vehicle"),
  `CCoopRevive::GetUp` (scene/seat gets downed players up), launcher splash + error box + back to menu (only when started from the menu, `-WaitForPid`), pad re-assignment in `JoinPad`.
- Test helpers (test90): start with `-TestHelpers` (menu or direct launch); commands in `Code/SplitTest.h`, written to `Server\commands.txt`,
  answers "[SplitTest]" in CoopServer.log; menu state "[SplitTest] MENU" in Menu.log. Never active without the switch.
  `split_test flat N` + `split_test speed N` (test102): car on 100 m of flat ground, then throttle/brake/handbrake per second in CoopServer.log and PlayerN.log. Only the 100 m are checked: beyond them may be water, which kills an engine for good (engine=0, enginedamage=1; the game's own rule).
  `split_test finish` (test94) completes objectives, then walks the team into the exit, else reports it entered, else starts the ending scene. A trigger entity often lies outside the AreaShape it watches: use `split_test enter <trigger>`, don't teleport to the trigger.
- Several monitors (switched off since test132; test97, only calculated; no multi-monitor PC tested): `Get-Regions` and `CSplitMenu::PlayerRect` must agree. Order: main, landscape, upright; upright ones are shared first; alone on an upright = 9:8 view + `Show-Backdrop`; no `-split_cinema` there. Flash HUD scales with window HEIGHT (4:3 movie), so views narrower than about 9:8 lose HUD at the sides. Rects are passed as `r-1440,...` (a leading minus looks like a switch).
- Pad in a running game: BACK released within 0.2 s = pause menu (CHUD::OnAction xi_hud_back; not during a skip vote or 2 s after), longer = objectives.
  Pad windows have no cursor and the Flash pause menu lists hidden buttons, so pad players get our own panel (test95): `CSplitMenu::OpenPause/UpdatePause/DrawPause`,
  hooked in `ShowInGameMenu` (PatchMenus). While it is open the XInput hook hands the game a pad at rest (`SetPadPaused`). Log with -TestHelpers: "[SplitTest] PAUSE open= row= leaveAsked=" in PlayerN.log
  (rows: see test114). Never run `disconnect` from CCoopRules::Update or anything it draws (deletes the rules: heap corruption, test95). Since test97 also for the KB+M player's own pad (`PauseByPad`: BACK down in the last 0.5 s); settings per player in `PlayerN\pausemenu.cfg` (`KeepSettings`/`UpdateSettings`; log "Settings kept/applied"). Esc keeps the Flash menu; `SplitScreen::MenuCommand` refuses saves/mods/other servers there.
- test94: 4P chain Recovery to "Campaign complete" passed with `split_test finish` (Harbor by hand). Harbor ending: helicopters down -> VTOLs land -> walk to Strickland (2405,3103,102) -> 46 s scene -> tank opens the gate if the tunnel is empty.
- Exodus boarding: starts by walking into AB1_Meet_Keegan (3354.3,2804.8,258; enabled ~20 s after the opening) -> 3 waves -> "OBJECTIVE server id=Sphere.Objective_05 status=3" = LTV (3338.3,2826.0) unlocked. Killing all aliens with OnHit skips straight there in ~8 s. Barnes takes the wheel ~27 s later. All four must press X within 12 s of the first, else we seat them ("force seat"). Seat log lines before test97 can hide the unlock (shared 10 s limit).
- test99: X beside a vehicle with teammates in it: client waits 0.4 s for the game's own boarding, then `kBoardVehicle` via SvUseEntity -> `BoardVehicle` (any free unlocked passenger seat, never the driver's). `BoardableVehicle` (client) also keeps the ENTER prompt up. Logs "VEHICLE use on foot ... offered= lookat=" (client), "VEHICLE board request ... seated=" (server). `CSplitMenu::HoldVehicle` stops the driver's vehicle while paused. Launcher `-TestRects '1=-200,0,960,540;2=...'`.
- Exodus probe `HoldsUntilAllAboard` fails because of our 12 s team seating ("FLOW team force seat" comes first in the log): not a fault.
- Pieces from test87/88:
  `UpdateLeave` in SplitScreen.cpp (window without a game quits, writes PlayerN\rejoin.txt unless the player chose to leave),
  launcher loop (rejoin, BACK+START drop-in, server restart), `UpdateAutoRespawn` in CoopRules.cpp (test88),
  `cmake/snippets/SplitAirstrikeAssist.inc`, lobby timeout in CoopLobby.cpp, revive grace.
- test88: launcher decides by files in PlayerN: left.txt (chosen, written by WM_CLOSE/Shutdown), rejoin.txt (lost server, "connected 0/1"), neither + exit code not 0 = crash/kill, back after 30 s (server timeout). Simulate: crash = `Stop-Process -Force`, freeze = suspend the process, lost server = suspend CrysisHeadlessServer.
- Launcher checks without the game: run it through pwsh (parser, Get-Regions, main loop with stand-in processes).
- Player 4 "stuck" reports (test80/81/86/87 tank and ride exits) came or may have come from the Ally's test script, which ignored pad 4. Check that every pad gives input before calling it a mod bug.
- Log lines to look for: "VEHICLE use pressed", "Pad N: X pressed", "AIRSTRIKE aim", "AIRSTRIKE client target", "No game any more", "Pad N lost", "LOBBY missing players".
- Onslaught: second tank (3-4P) needed a reset on the clients too (test86). Its stops are scripted driving (dead end east at x~698-710, road turns south at x~655-665); tanks answer slowly, so wait before judging input. Airstrike, gauss rifle and both tanks through the bend passed on test88-92.
- 4 players tested through Recovery, Rescue, Harbor, Onslaught (partly), Paradise start, Exodus obj 5, Ascension. Campaign ending (credits, back to menu) works. Teammate tags/edge markers are a menu setting, off by default (-split_tags 1, TEAMMATE TAGS row, splitscreen.cfg key "tags"). Tag health comes from synched key 32090 (client reads GetSynchedStorage, NOT GetServerSynchedStorage). Test lessons: scripted teleports/SetHealth/forced tokens cause fake bugs; kill via Server.OnHit and play triggers honestly.
- Exodus level end (from the flow graph): cine_3_vtolDoor_open_dummyTrigger enables End_trigger (2542.24,2310.07,118.58); a player walking into it completes objective 10 and starts cine_3_p3_vtolEvac, then the level ends. Not cine_3_screenFade_dummyTrigger. Walk there, don't teleport.
- Onslaught CoopTeamVehicle2: was stuck after ~30 m (client copy not reset when unhidden); fixed in test86. TANKCHECK logs (server+client) remain for diagnosis.
- Bug 1 (Ascension wipe loop) FIXED in test61: restart moves the aircraft out of the sphere; 2 wipes recovered in 5 s. Unproven: health set to 0 while seated in a VTOL -> wipe never completes. One Ascension client once showed the MP menu fullscreen (cause unknown).
- Open bug 2 (Exodus, seen once on test59): both clients dropped to menu during cine_3_p3_vtolEvac, server "Remote disconnected: Malformed packet" / CClientContextView:EndUpdateObject, while test ServerExplosions were running. Not seen on test60 replay.
- Campaign ending: after "COOP campaign complete" the server sends eFlow_Credits; every client rolls full-screen credits (A/click skips after 3 s), then quits; the launcher reopens the menu. Log "[CrysisCoop] CREDITS start/end".
- Minor: binocular overlay covers only middle 960 px; yellow-orange sphere at Relic graveyard (2600,1500); Village radio repeats ~30 s.
- Logs and RESULTS.md on the Ally in _splittest\test60 and _splittest\playthrough\work.
- The Ally's battery sleep/hibernate timeouts were set to never at the owner's request (were 30 and 60 min).
- A session on the Ally has no git: it sends edits through the coordinator to the build thread to push.

## Known bugs (unfixed)
- Server thinks a bare-handed player holds a pistol; spare ammo can differ server vs client.
- "Hold [Mouse 3]" tip is original text; X reloads before use (original binding).
- Console vehicle spawn can cause "Malformed packet" (test-only).
- Ally built-in pad sometimes not detected after Ally restart.

## Licences
CrysisCoop own code MIT; SDK-derived code under CryENGINE 2 Mod SDK licence (non-commercial, ship
LICENSE-CryENGINE2-SDK.txt). c1-launcher has no licence: ship its two files unchanged with the author's permission and credits; don't copy its code.
- Menu crash (heap corruption 0xc0000374 ~5 s after start) when Player1\game.cfg holds r_Fullscreen = 0 (saved by windowed players) and the menu starts fullscreen. Launcher now resets it to 1 before every menu start (Reset-MenuFullscreen).
