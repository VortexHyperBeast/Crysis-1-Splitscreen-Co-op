# CLAUDE.md: Crysis 1 split-screen co-op

Read this first. Keep it short; update "Current state" and "Known bugs" when they change.

## What this is
Local 1-4P split-screen co-op for the Crysis 1 campaign (1 monitor, Xbox pads, optional KB+M).
Built on **Kroniver/CrysisCoop** (networked co-op, imported at repo root, upstream c908315) plus our split layer:
one headless server + one windowed client per player, each client placed in a borderless screen region and
fed by its own pad.

## Branches and releases
- `claude/project-thread-ki7h9z` = everything (split-screen + online), test pre-releases since test154. Work here. `claude/project-thread-dard4x` = split-screen alone up to test153 (release candidate). Older `claude/project-thread-*` branches are no longer updated.
- `main` = front page only (README, docs/images banner/screenshots, licences) + official releases. Never merge code into main.
- Push = build. `.github/workflows/splitscreen.yml` runs on every push (windows-latest, pinned c1-mod-sdk, x64 Release)
  and publishes pre-release `CrysisSplitScreen-0.1.0-testN` (N = run number) with `CrysisCoop.pdb` in the zip.
- Use `[skip ci]` in the commit message when no build is wanted. Batch fixes per build.
- Owner does not build locally. Packaging fails if game files (.pak/.gfx/.swf) would be included.

## Layout (our parts)
- `Code/SplitScreen.cpp/.h`: window region/topmost, XInput remap via IAT, focus spoof, PlayerN rename, UDP connreset off,
  WM_CLOSE disconnect, commands.txt hook, progress.cfg, cutscene fullscreen (`-split_cinema`).
- Files that are kept (saves, settings): write them only with `SplitScreen::SaveText` (C#: `SaveText` in Launcher.cs). Time in seconds: `SplitScreen::Seconds()`, never `GetAsyncTime().GetSeconds()` (a float since the PC's start).
- `Code/SplitMenu.cpp/.h`: in-game SPLITSCREEN CO-OP screen (F2 or BACK+START), overlays drawn from `CCoopRules::Update`.
- `Code/SplitArt.h`: drawing and geometry of the pad icons, main menu button and pads page; no engine types, so it compiles and renders outside the game.
- `Code/SplitPlayers.h`: names (`PlayerN/name.cfg`), the list of players, the typing page, the place of the pause panel (`Place`); no engine types. Inside the game a player stays `PlayerN` (rejoin, weapons, votes); show names only through `SplitScreen::PlayerName/EntityName`. The server sends the list once a second (`eFlow_Players`).
- `Code/SplitLook.cpp/.h`: SUIT (American/Korean nanosuit, `PlayerN/suit.cfg`), sent with the name, each window changes the model itself (`Wear`); test `split_test suit 2 korean`, driver group `suit`.
- `Code/SplitTurret.cpp/.h` + `cmake/PatchSplitTurret.cmake`: tank, APC, hovercraft: with two players one drives and looks freely, the lowest other seat has the turret and both guns (owner, 2027-01-01). Worked out every frame on every machine from who sits where; nothing is sent for it but the gunner's aim, as seen from the hull, in the look direction that goes out anyway. We turn the turret ourselves (`WriteAngles`) and own the guns' `IWeaponFiringLocator`; ask `SplitTurret::CurrentWeapon`, not `GetCurrentWeaponId`. Not with a soldier of the game at the wheel. Driver groups `turret`, `turretonline`. Hangs on `CCoopRules::PostUpdate` (its `Update` is the HUD's and never runs on the server). test194 (driver 0cf85f6): `turret` 28 PASS, 0 FAIL on Asian_tank, US_apc, US_tank, one PC, 3 windows: two aboard, and a driver alone (also after the other gets out, dies, leaves) has turret and both guns, judged by the windows. `turretonline` not run. `vehicles -Levels tank` on test194: whoever had the guns and got out could end up in or under the vehicle (US_tank, US_apc): `CItem::UpdateMounted` puts the owner of a fixed gun who sits in no vehicle right beside the gun, and we gave the guns back a frame too late (`LeaveFree` of test196 was the wrong cause, gone). Now `SplitTurret::Left` gives them back before the player is out, and guns of vehicles hold nobody (ItemView patch): seen working on test197. Asian_apc and US_hovercraft are in no chapter of the campaign (vehicle list of all ten): no test.
- `scripts/syntax-check.sh <files>`: compile errors of our C++ in seconds on Linux (clang + the SDK + Microsoft's headers from NuGet). Run it before every push that builds.
- `Code/SplitButtons.h`: the one place that turns a pad button into its name or symbol (BUTTON NAMES: XBOX / PLAYSTATION, `PlayerN/buttons.cfg`). Write hints as `SplitButtons::Hint("{A}  SELECT")`, never the letter itself; the game's own hints go through it in PatchObjectives.cmake (HUDTextEvents).
- `Code/SplitPads.h` (each player's buttons, no engine types), `Code/SplitControlsPage.h` (page CONTROLS, no engine types), `Code/SplitControls.cpp/.h` (between pad and game: the player's buttons become the game's pad at the end of `SplitXInputGetState`; actions without a pad button are raised directly). Kept in `PlayerN/controls.cfg` (player's place, not the pad). In snippets ask `SplitControls::GamePadDown`, not `PadButtonDown`. Test: `scripts/controls-test.cpp`; driver group `controls`; `docs/controls-check.md`. Pictures: `Mod/Game/Textures/SplitScreen/*.dds`.
- `cmake/Patch*.cmake` + `cmake/snippets/SplitPad*.inc`: source patches applied to SDK game code at build
  (PatchSplitScreen = PlayerInput aspect/sticks, HUD bars, pad layout; PatchMenus; PatchObjectives).
- `Code/Launcher/` (C#, .NET Framework 4) = `Mods\CrysisCoop\Bin64\CrysisCoopLauncher.exe`, the launcher; same options as the old Play-SplitScreen.ps1 (removed after test137, see git). `Code/Start/`: the start from the game's own exe. Both built and tested by `scripts/build-start.ps1`. `Mod/SplitScreen/README-SplitScreen.txt`.
- `Code/Coop*.cpp`, `Code/Levels/`: CrysisCoop (rules, revive, AI, co-op level generator). `Docs/`: upstream docs
  (Architecture, KnownIssues, Troubleshooting...). `scripts/`: upstream build/test PowerShell.
- Args: client `-split_player N -split_pad P -split_rect x,y,w,h -split_kbm 1 -split_mute 1 -split_subtitles N -split_cinema x,y,w,h`;
  server `-split_players N` (`-devmode` needed for Lua in commands.txt; the clients need it too then, else "Connection attempt timed out"; launcher adds it since test92).

## Test routine
- Test PC: an ROG Ally ("the test handheld") via Remote Control, Steam folder
  `C:\Program Files (x86)\Steam\steamapps\common\Crysis`. AMD GPU 1920x1080, no admin, no git. Its own pad = XInput slot 0.
- Test with ViGEm virtual pads yourself; don't ask the owner to plug in pads.
- The repo is public: no device names, personal paths, account IDs or real names in it.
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

## Current state (2027-01-01)
- **Newest finished round: test177** (c04bf0d, driver 73c69e9, scans clean), no FAIL: setup 9, skips 10, online 10 (1 not run: no enemy there), chat 19, squad 12, suit 7, vehicles 52 (village, sphere; all second weapons fire). endurance and enduronline on test177: PASS, nobody dropped. test179: setup 9, skips 10, `chapters` without a drop-out, but every window keeps 41-56 MB more per chapter change, cause open (`docs/memory-plan.md`). test182: `fresh` PASS with 2 players, skips 10, BACK TO MENU by Esc with one window. test184: `online` 11 of 11 (a guest kills an enemy: hits counted on the server, dead in all windows), `back` PASS with 4 windows. Newest build: test197, see Next steps. test187 (fresh start on by default, out of a vehicle at the right place); test185 brought a gun instead of bare hands when a chapter begins.
- **Release candidate of split-screen alone: test153** (`release-0.1.0-beta` in the project files). The owner publishes; then `docs/release/README-main.md` and `THIRD_PARTY-main.md` go to `main`, after the owner's OK.
- Seen working in the game by the test driver (virtual pads, one PC; online = two launchers on that PC with made-up delay and loss): split-screen 1-4 players, start from Steam, menus, skips, CONTINUE, leave and come back, scopes (test153); online hosting, joining by 6 digits, lobby, names and list, button names, suits, controls page, all revives, people far apart (test169-171); vehicles 84 of 96 points (test171).
- Built, not seen in the game yet (test172): out of boats and helicopters (`CCoopPlayer::LinkToVehicle`), a nearly standing car hurts nobody beside it (`OnCollision`), a standing car with a driver is corrected in all windows (`SendParkChecks`), test clicks.
- Never run: two real PCs, a real VPN, Windows' firewall question, 4K screen, a full playthrough by people.

- Open: Asian_helicopter's gun silent now and then (`GUN silent` names who refuses), First_Jeep's engine at 1.00 once, unseen (`CAR ... engine damage set`, `cmake/PatchVehicleMovement.cmake`); neither came back on test176. Getting into a car that is looked at: `BoardableVehicle` now also takes the game's own look-at, the line `VEHICLE use on foot` tells frozen, down, place.
- New since test175, not seen in the game: files that are kept are never half written, a crashed guest PC gets its places back after 15 s, one clock for all holds and taps; driver groups `endurance` and `enduronline` (memory and frame rate over time).
- Seen working on test178 (`edge`, `edgeonline`, 10 of 10): the mission's edge (`UpdateEdge`, `EdgeHurts` in CoopRules.cpp): our own countdown in the player's view, damage only after it, none while down; driver groups `edge`, `edgeonline`.

- Frame rate (test179 against test178: no clear change; with 4 players the graphics chip is the limit at 94-97 %, our parts take about 2 ms of a server frame and 0.6 ms of a window's): `Code/SplitCost.h` = what our parts cost a frame, line `[SplitTest] COST` every 30 s with `-TestHelpers`; driver group `speed` (20 min) compares builds. A missing pad is asked for through `AskOwnPad` only, never `g_getState` directly.

- Memory: each window keeps 41-56 MB more per chapter change, with one player too; about a third of it are the engine's own forgotten constant buffers of materials (test184), no small repair, three tries made, stop here: `docs/memory-plan.md`. Fallback: fresh start of everything at a chapter change below 1 GB left (`LookAtMemory` in Launcher.cs, `SplitScreen::FreshStart`, `-FreshStart 0/1/2`), ON by default since the build after test185. The restart is tested (test185), its automatic start too (test187, `freshauto` 2 of 2, with a raised limit: nobody waited for a PC that is really full). Notice for the players meanwhile, guests too: `FreshNotice`, `FollowFreshStart` in Launcher.cs: seen on test188 (`freshonline` 4 of 4, guests told, no drop-outs; `lightback` PASS; `fresh` 3 of 4, the FAIL = pushing in Harbor's cabin again, the driver now tries all four directions). test188's pictures also showed the game's plain Windows window with the taskbar over the notice while the windows open: the dark screen now stays over that until every window is in its place, at every start (`CoverOpening`, `Uncover`), compiled only.
- test185: `starts` 11 of 11 (nobody slides, falls or goes down when a chapter begins; in Ascension the four VTOLs fly 55 m apart on purpose), `freshonline` 4 of 4, `fresh` 3 of 4: the FAIL in Harbor is players who push each other in the narrow cabin (the driver now tells that apart, not run).
- test185 `sync` (19 PASS, 8 FAIL): "their X did not arrive" was player 2's buttons left over from `freshonline` (repaired in the driver); getting out of a car 2 to 7 m off for 4 to 5 s was real: `SendStandChecks` tells it at once; on test187 still 2 m for 4.6 s, because the place jumped to and fro and ended the quick check; now it holds for 5 s (`Standing::quick`): gone on test188 (`sync` 25 PASS, 3 FAIL, all Townhall_Leader, see Known bugs); the enemy who did not fall: teammates stood in the line of fire.
- Group `freshauto` (2 players, 6 minutes, needs the build with `-FreshLimit`): the fresh start comes by itself when less than the limit is left, and does not with enough memory. `-FreshLimit MB` works only with `-TestHelpers`. PASS on test187.
- Lowered shadows with four windows (`-FourPlayerShadows 1/2`) are ONLY for our own tests (owner, 2027-01-01): they work only with `-TestHelpers`, the menu row of test185 to test187 is gone. **The mod never lowers graphics itself; every window of a PC has player 1's (owner, 2027-01-01)**: levels at the start from `Player1\game.cfg` (`MenuGraphics`), changes and antialiasing by `UpdateGraphics` in SplitScreen.cpp (`Player1\graphics.cfg`; others' changes are undone), group `graphics` 5 of 5 on test188. `KeepLevels` only puts back what test builds up to 187 had lowered. Four windows with high textures do not fit the test handheld (12 GB; owner: don't test it): the driver lowers player 1's textures to medium for its runs and puts them back (`MediumTextures`). Groups `light` (test187: low 34-39 -> 50-60 fps busy, trees and leaves without shadows) and `lightback` (own level back; the driver writes the low level itself if the window did not; not run). The driver uses no WMI (it crashed in combase.dll); it ends itself after 10 minutes without a step and says where it stood (`Watch` in Drive.cs).
- Harbor runs at about 33 frames a second even with one player (test182: graphics chip 71 %, our parts about 1 ms of 30): one thread of the engine is most likely the limit. The game without the mod was not measured (that would start single player). Left as it is.

## Next steps
1. test188 (178811b, driver the same) = stable candidate without the shared turret and without `UpdateBetween`. test192 = test188 + `SplitTurret` (owner's wish) + `UpdateBetween` (test189 to test191 are skipped; test191 failed on a race in `build-start.ps1`): `between -Connection vpn` first, `turret`, `turretonline -Connection vpn`, `vehicles -Levels tank`, then setup, skips, sync. test193 = test192 + turret on the server, 10 s limit, dark screen over opening windows, `UpdateGonePlayers` and the waking of Onslaught's tanks on the server. If the turret needs more work and time is short, test188 stays.
2. Second weapons sit on RB in vehicles; LT is the suit menu.
3. test194 = test193 + the mine repair (done): setup 9, skips 10, fresh 4, freshonline 4 PASS there. test195 is skipped, test196: `turret` 28 PASS, 6 FAIL. test197 (build c746132) = that + the guns given back before getting out, safety net, coming back over a slow line, hidden vehicles for late joiners. On it: `turret -Levels village,tank`, `vehicles -Levels tank`, `comeback`, `sync`, `between` over the VPN, latejoin, onlinefaults, `turretonline` over the VPN, seats, guns, vehback, vehonline last; then setup and skips once more.
4. CHANGELOG and `docs/two-pc-test.md` with the final build's link, for the owner.
- The last build must be a stable one.

## Choices made for the owner
- Online code 6 digits (their wish). 4 save slots. Buttons and suit are kept per player's place, not per pad. Aztec wears his mask (his body file has it). Car slower than 1.5 m/s: no damage to people beside it.

## Where details are
- `docs/state-test133-172.md`: split-screen, Steam start, controls page, online, per build. `docs/HISTORY.md`: up to test135. `CHANGELOG.md`: for players. `docs/online-check.md`, `docs/controls-check.md`: check lists.
- Start from Steam: `Code/Start` = `avifil32.dll` beside the game's exe, starts `CrysisCoopLauncher.exe -FromGame`; SHIFT = normal game.
- Player 1 = host: when they quit, all quit; a crash or a lost pad is not quitting. Players 2-4 drop in and out.
- Online: only the launchers talk between PCs (`Code/Launcher/Online.cs`, one UDP port on the host, 64087 first); server and windows stay on 127.0.0.1. Split-screen alone opens no port to other PCs. Launcher and menu talk by files (`lobby.cfg`, `lobby-ask.txt`, `online-notice.txt`).
- Two launchers on one PC: `-TestData B`, `-TestPads`, `-TestRects`. Made-up connection: `link.txt`.
- The server repairs what a window has wrong: `SendPlaceChecks`, `SendStandChecks`, `SendParkChecks`, `SendSeatChecks`. The driver's window has the say over a vehicle.
- Test driver: `scripts/split-drive.ps1 -Group ...` (list in its head), C# 5, compiled with Roslyn and warnings as errors before a push. Its commit must be the build's. Commands: `Code/SplitTest.h`, `Code/SplitTestVehicles.inc`, `Code/SplitTestCars.inc`.
- `min` and `max` are macros in our C++: never a call with side effects inside (test171: every test click lost).
- The level builder moves files it does not know out of `Game`: new ones go into its `ModFiles`.
- Virus scans: Windows Defender and ClamAV in every build. Keep the programs plain: no downloads, no removing of download marks, no hidden windows by switches.

## Text chat (online games only)
- test175: 4 PASS, 15 FAIL. Causes: a typed ~ opened the console and it stayed open (real, `KeepConsoleShut`); two keyboard windows of two launchers took the focus from each other (`OwnGameInFront` keeps to its own launcher); the connection break stayed on. test176: 16 PASS, 3 FAIL, all three the test's own (~ is a dead key on "US international"; only keyboard windows log `CHAT state`). **test177: all 19 points PASS**, pictures looked at. Not done: typed by a person, two real PCs.
- `Code/SplitChat.h` (rules, line, places, page; no engine types), `Code/SplitChat.cpp`, `SplitChatGame.h` (keyboard, sending, settings), lobby part in SplitMenu.cpp and `ChatLog` in Online.cs. Opens on the key of the game's `hud_openchat` (Y); the game's Flash chat is blocked in PatchObjectives.cmake (no player colours, and it believes the sender). Every way out of typing goes through `GiveBack`.
- Messages: `eFlow_Chat` up by SvAirstrike, the server takes the sender from the channel, cleans and counts, back by ClFlowEvent. Kept in `PlayerN/chat.cfg`. `eKI_Escape` is 0: "no key" is -1.
- Driver group `chat`, `docs/chat-check.md`; test keys by `PlayerN/chat.txt`. Limits: Latin letters, no IME.

## Known bugs (unfixed)
- Guests did not get into the mine over a connection with delay (test187, test192): repaired in test194, `rate`: in every time (no delay 16 s, home 19 s, VPN 22 s, mine to ice 12 s), same light in all windows; `gates` (all six chapters, also a window that comes back later) and `between` (4 of 4) over the VPN PASS too. Cause: in the mine the day cycle of multiplayer and our clock write `e_time_of_day_speed` in turns, twice a frame (`[SplitTest] BUSY`: 620 changes in 10 s), and the engine sends a changed variable anew to a joining window before it goes on to the game rules. It is local now (`KeepSpecSettingsLocal`), and our clock values go out twice a second. Lesson: a variable that changes all the time must be `VF_NOT_NET_SYNCED`. Lines `[SplitTest] STEP` = every step of every connection. Should a window still stay between two chapters: `UpdateBetween` in SplitScreen.cpp closes such a window after 10 s of standstill (owner, 2027-01-01; 20 s for a window just opened, 30 s once it has loaded: healthy ones waited up to 8.9 s there): no new step of the connection and no new object, while the server is in the new chapter (`between.txt` = it loads), the window itself does not load and the line is not broken; at the latest after 3 minutes of waiting, whatever moves. Line `In the chapter after ... stood still for ...` = how near healthy windows come to it. It does so at most three times, and the launcher brings it back; group `between` (makes the first change fail by `stay.txt`), seen working on test194: both windows came back, healthy ones stood still for 0.3 s at most.
- Coming back into a running game over a slow line (170 ms, 3 % lost): about 100 s on test185 to test188 (window at view 1, code 2213; server 2204), and on test194 to test196 the standstill limit closed the window each time, then "dropped out too often" (test194 `sync`). A lost goodbye adds "Disallowing more than 4 players" for 30 s. In test197: two minutes for a window that has not played yet, up to 10 tries (`Returns`), and the online server tells a joining window only the variables that were changed or that a difficulty sets (`TellOnlyWhatDiffers` in CoopGame.cpp, line `VARS`; `-split_tellall 1` = old way). That the variables are what takes so long is a guess from that step: group `comeback` compares both ways.
- A player who joined later saw vehicles that had been moved while hidden at the level's own place, 360 to 1000 m off (test194 `latejoin`): `SendParkChecks` did not remember hidden ones. Repaired in test197, cause from reading, compiled only.
- Under the vehicle after getting out (gunners of tank and APC, test194, still on test196): the window of whoever got out says so after the server put them beside it. Safety net for test197, every seat and vehicle but boats: `GotOut`/`UpdateGotOut` in CoopRules.cpp look for 3 s, move them beside it in their own window too, and that vehicle does not crush them meanwhile; line `VEHICLE exit: ... is in or under`. The cause was the turret split's and is repaired: test197 `turret` 34 PASS, 0 FAIL, all 1.5 to 4.9 m beside it, net never needed; `vehicles -Levels tank` 58 PASS, 3 FAIL: two times the net was too eager (helicopter, VTOL; also a tank's barrel above the head), it now only takes the vehicle at the body or less than 1.9 m above the feet (after test197, compiled only); once the start tank went 7.6 m forwards and 7 m back (24 m on test194), most likely something in its way.
- After a 20 s break in an online connection, soldiers who stand still can be about 2 m beside their place in one window until they walk again (test185, Barnes and Sykes), once 3.8 m without a break after a skipped scene (test187 and test188, Townhall_Leader, until he walked). Left: moving the game's own actors by hand can break their scripted animations.
- A passenger can be seen with the gun in hand in one window for the ride (test187, once).
- Server thinks a bare-handed player holds a pistol; spare ammo can differ server vs client.
- "Hold [Mouse 3]" tip is original text; X reloads before use (original binding).
- Console vehicle spawn can cause "Malformed packet" (test-only).
- Ally built-in pad sometimes not detected after Ally restart.

## Licences
- `Mod/Game/Scripts/**/AreaTrigger.lua` and `FollowerNPCIdle.lua` are Crytek's SDK scripts, adapted by CrysisCoop (said in their headers and THIRD_PARTY.md). The SDK licence lets us spread changed SDK parts free of charge, non-commercially, by download, with the licence file in the zip; no donations. To do without them: the same changes as patches at run time (Lua from our DLL); not needed.
CrysisCoop own code MIT; SDK-derived code under CryENGINE 2 Mod SDK licence (non-commercial, ship
LICENSE-CryENGINE2-SDK.txt). c1-launcher has no licence: ship its two files unchanged with the author's permission and credits; don't copy its code.
- Menu crash (heap corruption 0xc0000374 ~5 s after start) when Player1\game.cfg holds r_Fullscreen = 0 (saved by windowed players) and the menu starts fullscreen. Launcher now resets it to 1 before every menu start (SetScreen in Launcher.cs, r_Width/r_Height too since test143).
