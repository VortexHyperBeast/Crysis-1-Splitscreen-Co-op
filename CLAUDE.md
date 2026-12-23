# CLAUDE.md: Crysis 1 split-screen co-op

Read this first. Keep it short; update "Current state" and "Known bugs" when they change.

## What this is
Local 1-4P split-screen co-op for the Crysis 1 campaign (1 or more monitors, Xbox pads, optional KB+M).
Built on **Kroniver/CrysisCoop** (networked co-op, imported at repo root, upstream c908315) plus our split layer:
one headless server + one windowed client per player, each client placed in a borderless screen region and
fed by its own pad.

## Branches and releases
- `claude/project-thread-8453nc` = all code + test pre-releases. Work here. (`claude/project-thread-0bwplt` = the old work branch up to test86, no longer updated.)
- `main` = front page only (README, docs/images banner/screenshots, licences) + official releases. Never merge code into main.
- Push = build. `.github/workflows/splitscreen.yml` runs on every push (windows-latest, pinned c1-mod-sdk, x64 Release)
  and publishes pre-release `CrysisSplitScreen-0.1.0-testN` (N = run number) with `CrysisCoop.pdb` in the zip.
- Use `[skip ci]` in the commit message when no build is wanted. Batch fixes per build.
- Owner does not build locally. Packaging fails if game files (.pak/.gfx/.swf) would be included.

## Layout (our parts)
- `Code/SplitScreen.cpp/.h`: window region/topmost, XInput remap via IAT, focus spoof, PlayerN rename, UDP connreset off,
  WM_CLOSE disconnect, commands.txt hook, progress.cfg, cutscene fullscreen (`-split_cinema`).
- `Code/SplitMenu.cpp/.h`: in-game SPLITSCREEN CO-OP screen (F2 or BACK+START), overlays drawn from `CCoopRules::Update`.
- `cmake/Patch*.cmake` + `cmake/snippets/SplitPad*.inc`: source patches applied to SDK game code at build
  (PatchSplitScreen = PlayerInput aspect/sticks, HUD bars, pad layout; PatchMenus; PatchObjectives).
- `Mod/SplitScreen/`: `PlaySplitScreen.cmd`, `Play-SplitScreen.ps1` (launcher), README-SplitScreen.txt.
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

## Current state (2026-12-23)
- test88 passed on the Ally (CHANGELOG.md). test89 = second review round, not tested yet: rejoin gets old inventory (`Equip`, log "[SplitScreen] rejoin:"),
  respawn behind a teammate's vehicle (`GetSpawnLocation`, log "respawn behind vehicle"), `CCoopRevive::GetUp` (scene/seat gets downed players up),
  launcher splash + error box + back to menu (only when started from the menu, `-WaitForPid`), pad re-assignment in `JoinPad`.
- Test helpers (test90): start with `-TestHelpers` (menu or direct launch); commands in `Code/SplitTest.h`, written to `Server\commands.txt`,
  answers "[SplitTest]" in CoopServer.log; menu state "[SplitTest] MENU" in Menu.log. Never active without the switch.
  `split_test flat N` + `split_test speed N` (test102): car on 100 m of flat ground, then throttle/brake/handbrake per second in CoopServer.log and PlayerN.log. Only the 100 m are checked: beyond them may be water, which kills an engine for good (engine=0, enginedamage=1; the game's own rule).
  `split_test finish` (test94) completes objectives, then walks the team into the exit, else reports it entered, else starts the ending scene. A trigger entity often lies outside the AreaShape it watches: use `split_test enter <trigger>`, don't teleport to the trigger.
- Several monitors (test97, only calculated; no multi-monitor PC tested): `Get-Regions` and `CSplitMenu::PlayerRect` must agree. Order: main, landscape, upright; upright ones are shared first; alone on an upright = 9:8 view + `Show-Backdrop`; no `-split_cinema` there. Flash HUD scales with window HEIGHT (4:3 movie), so views narrower than about 9:8 lose HUD at the sides. Rects are passed as `r-1440,...` (a leading minus looks like a switch).
- Pad in a running game: BACK released within 0.2 s = pause menu (CHUD::OnAction xi_hud_back; not during a skip vote or 2 s after), longer = objectives.
  Pad windows have no cursor and the Flash pause menu lists hidden buttons, so pad players get our own panel (test95): `CSplitMenu::OpenPause/UpdatePause/DrawPause`,
  hooked in `ShowInGameMenu` (PatchMenus). While it is open the XInput hook hands the game a pad at rest (`SetPadPaused`). Log with -TestHelpers: "[SplitTest] PAUSE open= row= leaveAsked=" in PlayerN.log
  (rows 0 resume, 1 look speed, 2 invert, 3 tags, 4 leave). Never run `disconnect` from CCoopRules::Update or anything it draws (deletes the rules: heap corruption, test95). Since test97 also for the KB+M player's own pad (`PauseByPad`: BACK down in the last 0.5 s); settings per player in `PlayerN\pausemenu.cfg` (`KeepSettings`/`UpdateSettings`; log "Settings kept/applied"). Esc keeps the Flash menu; `SplitScreen::MenuCommand` refuses saves/mods/other servers there.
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
- Latest build test86 (bbdf987). Onslaught second tank (3-4P) drives (fixed, tested): it needed a reset on the clients too. Remaining Onslaught stops are scripted driving (dead end east at x~698-710, road turns south at x~655-665) and the tanks touching in the bend; tanks answer slowly, so wait before judging input. Not tested by a person: both tanks through the bend with 3-4P, airstrike painting, gauss rifle pickup, multiple monitors. Older: test84 (dd5668a): shared credits skip (4P, tested), Exodus ride 2P and 4P (tested), Exodus ends by walking into End_trigger (tested). Details per build: CHANGELOG.md (player-facing, tested vs not tested).
- 4 players tested through Recovery, Rescue, Harbor, Onslaught (partly), Paradise start, Exodus obj 5, Ascension. Campaign ending (credits, back to menu) works. Teammate tags/edge markers are a menu setting, off by default (-split_tags 1, TEAMMATE TAGS row, splitscreen.cfg key "tags"). Tag health comes from synched key 32090 (client reads GetSynchedStorage, NOT GetServerSynchedStorage). Test lessons: scripted teleports/SetHealth/forced tokens cause fake bugs; kill via Server.OnHit and play triggers honestly.
- Exodus level end (from the flow graph): cine_3_vtolDoor_open_dummyTrigger enables End_trigger (2542.24,2310.07,118.58); a player walking into it completes objective 10 and starts cine_3_p3_vtolEvac, then the level ends. Not cine_3_screenFade_dummyTrigger. Walk there, don't teleport.
- Onslaught CoopTeamVehicle2: was stuck after ~30 m (client copy not reset when unhidden); fixed in test86. TANKCHECK logs (server+client) remain for diagnosis.
- Queued for test78: KB+M credits skip (click/Space/Enter). Open: Onslaught with 4P from the airstrike to the end; multiple monitors. Core and Reckoning passed with 4P on test74.
- Older state below (2026-12-21):
- Latest build test59 (352b9eb), installed on the Ally. Verified: all 11 chapters load; after cutscenes all windows stay visible (keyboard P1 and P2 cases); black_bars no longer counts as a scene; Relic clock stops at 17:30; guns on hidden vehicles; no ENTER prompt on locked jeeps; mouse click closes the map while dead; KB+M after a scene; a scene ending by itself.
- Latest build test60 (4170f21): adds the stuck-blur safety net after skipped scenes (test60 not yet verified on the Ally).
- test59 2P playthrough (2026-12-21): Recovery, Relic, Assault, Onslaught, Awakening, Core reach the next level (Contact done earlier); Paradise, Exodus, Ascension, Reckoning left.
- 2026-12-21, 2 players, virtual pads + scripted teleports/kills: every chapter progresses through to "COOP campaign complete". test59 up to Paradise; test60 for Exodus, Ascension, Reckoning. Awakening cine_3_prisoner blur fixed on test60. Not tested: 3-4 players, real combat/driving, loadcheck.ps1 on test60.
- Bug 1 (Ascension wipe loop) FIXED in test61: restart moves the aircraft out of the sphere; 2 wipes recovered in 5 s. Unproven: health set to 0 while seated in a VTOL -> wipe never completes. One Ascension client once showed the MP menu fullscreen (cause unknown).
- Open bug 2 (Exodus, seen once on test59): both clients dropped to menu during cine_3_p3_vtolEvac, server "Remote disconnected: Malformed packet" / CClientContextView:EndUpdateObject, while test ServerExplosions were running. Not seen on test60 replay.
- Campaign ending (test63, untested): after "COOP campaign complete" the server sends eFlow_Credits; every client rolls scrolling credits full screen (cinema view; A/click skips after 3 s), then quits (split) or disconnects; Play-SplitScreen.ps1 restarts the menu if the server log has "COOP campaign complete". Test: log "[CrysisCoop] CREDITS start/end".
- Minor: binocular overlay covers only middle 960 px; yellow-orange sphere at Relic graveyard (2600,1500); Village radio repeats ~30 s.
- Logs and RESULTS.md on the Ally in _splittest\test60 and _splittest\playthrough\work.
- Not checked: several monitors.
- The Ally's battery sleep/hibernate timeouts were set to never at the owner's request (were 30 and 60 min).
- A session on the Ally has no git: it sends edits through the coordinator to the build thread to push.

## Known bugs (unfixed)
- Server thinks a bare-handed player holds a pistol; spare ammo can differ server vs client.
- "Hold [Mouse 3]" tip is original text; X reloads before use (original binding).
- Console vehicle spawn can cause "Malformed packet" (test-only).
- Ally built-in pad sometimes not detected after Ally restart.

## Licences
CrysisCoop own code MIT; SDK-derived code under CryENGINE 2 Mod SDK licence (non-commercial, ship
LICENSE-CryENGINE2-SDK.txt). c1-launcher has no licence: don't copy its code.
- Menu crash (heap corruption 0xc0000374 ~5 s after start) when Player1\game.cfg holds r_Fullscreen = 0 (saved by windowed players) and the menu starts fullscreen. Launcher now resets it to 1 before every menu start (Reset-MenuFullscreen).
- test64 PASS (2026-12-21): ending replayed 2P, A skips credits, menu relaunches and stays up. Mouse-click skip untested.
