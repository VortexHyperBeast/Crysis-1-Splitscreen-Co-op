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
  and publishes pre-release `CrysisSplitScreen-<version>-testN` (N = run number) with `CrysisCoop.pdb` in the zip.
- **Versions (owner, 2027-01-02): test200 is 0.8.0, every later update for players counts up: 0.8.1, 0.8.2 ...** Test builds on the way are `CrysisSplitScreen-0.8.1-testN` (N goes on counting). After a version is out, raise the number in four files: `splitscreen.yml`, `Code/Launcher/AssemblyInfo.cs`, `Code/Launcher/app.manifest`, `Code/Start/start.rc`; the build checks them. 0.8.0's own exe details still say 0.1.0 (the tested files, not built again).
- The pre-releases up to test200 keep `0.1.0` in tag, link and zip name (links in use); only their titles say 0.8.0 (done 2027-01-02).
- 0.8.0 is out as pre-release `v0.8.0` (test200's files), by a one-time job the owner allowed for that one time. Releases by hand are refused to Claude's sessions (403): ask the owner each time, who clicks it or allows such a job. Text: `docs/release/RELEASE_NOTES-<version>.md`.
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
- `Code/SplitTurret.cpp/.h` + `cmake/PatchSplitTurret.cmake`: tank, APC, hovercraft: with two players one drives and looks freely, the lowest other seat has the turret and both guns (owner, 2027-01-01). Worked out every frame on every machine from who sits where; nothing is sent for it but the gunner's aim, as seen from the hull, in the look direction that goes out anyway. We turn the turret ourselves (`WriteAngles`) and own the guns' `IWeaponFiringLocator`; ask `SplitTurret::CurrentWeapon`, not `GetCurrentWeaponId`. Not with a soldier of the game at the wheel. Driver groups `turret`, `turretonline`. Hangs on `CCoopRules::PostUpdate` (its `Update` is the HUD's and never runs on the server). Asian_apc and US_hovercraft are in no chapter of the campaign (vehicle list of all ten): no test.
- `scripts/syntax-check.sh <files>`: compile errors of our C++ in seconds on Linux (clang + the SDK + Microsoft's headers from NuGet). Run it before every push that builds.
- `scripts/csharp-check.sh`: the same for the test driver and the launcher (C# 5, warnings as errors for the driver). Run it before every push that changes them.
- `Code/SplitButtons.h`: the one place that turns a pad button into its name or symbol (BUTTON NAMES: XBOX / PLAYSTATION, `PlayerN/buttons.cfg`). Write hints as `SplitButtons::Hint("{A}  SELECT")`, never the letter itself; the game's own hints go through it in PatchObjectives.cmake (HUDTextEvents).
- Vibration: `SendMotors`/`UpdateMotors` in SplitScreen.cpp have the last word (still in the pause menu, scenes, down, loading, leaving, 8 s of the same strength); the engine's steady hum for passengers is taken out in `PatchVehicleMovement.cmake`. Driver group `rumble` counts at the virtual pads; **not run yet** (reported on 0.8.0 with four real pads, 2027-01-02).
- VTOL height: `Code/SplitHover.h` (why they fell, the rule; no engine types) + `cmake/PatchHover.cmake`. Only the pilot's own window holds the height (it flies the VTOL, the server follows); the nose no longer changes it. The helicopter is as in the original. Test: `scripts/hover-test.cpp` passes; driver group `hover` **not run yet**, nor anything of it in the game.
- `Code/SplitPads.h` (each player's buttons, no engine types), `Code/SplitControlsPage.h` (page CONTROLS, no engine types), `Code/SplitControls.cpp/.h` (between pad and game: the player's buttons become the game's pad at the end of `SplitXInputGetState`; actions without a pad button are raised directly). Kept in `PlayerN/controls.cfg` (player's place, not the pad). In snippets ask `SplitControls::GamePadDown`, not `PadButtonDown`. Test: `scripts/controls-test.cpp`; driver group `controls`; `docs/controls-check.md`. Pictures: `Mod/Game/Textures/SplitScreen/*.dds`.
- `cmake/Patch*.cmake` + `cmake/snippets/SplitPad*.inc`: source patches applied to SDK game code at build
  (PatchSplitScreen = PlayerInput aspect/sticks, HUD bars, pad layout; PatchMenus; PatchObjectives).
- `Code/Launcher/` (C#, .NET Framework 4) = `Mods\CrysisCoop\Bin64\CrysisCoopLauncher.exe`, the launcher; same options as the old Play-SplitScreen.ps1 (removed after test137, see git). `Code/Start/`: the start from the game's own exe. Both built and tested by `scripts/build-start.ps1`. `Mod/SplitScreen/README-SplitScreen.txt`.
- `Code/Coop*.cpp`, `Code/Levels/`: CrysisCoop (rules, revive, AI, co-op level generator). `Docs/`: upstream docs
  (Architecture, KnownIssues, Troubleshooting...). `scripts/`: upstream build/test PowerShell.
- Args: client `-split_player N -split_pad P -split_rect x,y,w,h -split_kbm 1 -split_mute 1 -split_subtitles N -split_cinema x,y,w,h`;
  server `-split_players N` (`-devmode` needed for Lua in commands.txt; the clients need it too then, else "Connection attempt timed out"; launcher adds it since test92).

## Test routine
- **The test handheld is off limits since 2027-01-02 10:51Z, until the owner says otherwise.** All planned tests of test200 are done.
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

## Current state (2027-01-02)
- **Last tested build, the one for players: test200 = version 0.8.0** (0610fc4, build = driver, scans clean): https://github.com/VortexHyperBeast/Crysis-1-Splitscreen-Co-op/releases/tag/CrysisSplitScreen-0.1.0-test200 . Passed there, no FAIL: `seats` with four vehicles of the tank chapter 31, `comeback` 4, `onlinefaults` 4, `between` over the VPN 4, setup 9, skips 10, `vehicles -Levels tank` 62 (safety net never needed), `turret` 34. `vehonline` over the VPN, all its chapters: 152 PASS, 1 FAIL (below), no drop-outs. On test199: `turretonline` 37 PASS, `vehback -Levels tank` 45 and 1 FAIL of the test's own, `sync` 25 and 3 FAIL (soldiers, see Known bugs).
- **Newest test build: 0.8.1-test201** (1d06ce2 = build and driver, scans clean): no steady vibration from running engines, VTOLs keep their height. Not run in the game: driver groups `rumble` (5 min) and `hover` (rescue, ascension, 2 pads, 8 min), one VTOL flight online.
- New in test200 and seen working: lost connections and crashes of a player counted apart; a boat without a driver hurts nobody (`OnCollision`); USE does nothing while down (`SplitPadActions.inc`). Compiled only, no test reaches them: a gun freed whose gunner is gone, a long frame counts as loading between chapters, 5 minutes for a just opened window that gets on.
- Fallbacks: test199 (8882eca); without the shared turret test188 (178811b).
- **Release candidate of split-screen alone: test153** (`release-0.1.0-beta` in the project files). The owner publishes; then `docs/release/README-main.md` and `THIRD_PARTY-main.md` go to `main`, after the owner's OK.
- "Passed" = by the test driver with virtual pads on one PC; online = two launchers there with made-up delay and loss. **Never run: two real PCs, a real VPN, Windows' firewall question, 4K, a full playthrough by people.** Next for the owner: `docs/two-pc-test.md`.
- Everything else, per build, with causes: `docs/state-test173-199.md` (until 2027-01-02) and `docs/state-test133-172.md`.

## Rules learned (details in docs/state-test173-199.md)
- **The mod never lowers graphics itself; every window of a PC has player 1's (owner)**: `MenuGraphics`, `UpdateGraphics`. Lowered shadows (`-FourPlayerShadows`) only with `-TestHelpers`. Four windows with high textures don't fit the test handheld: don't test it; the driver sets medium and puts it back.
- Memory: 41-56 MB more per window and chapter, the engine's; three tries made, stop (`docs/memory-plan.md`). Below 1 GB left the game starts itself afresh between two chapters (`-FreshStart`, on by default).
- A window that stays between two chapters closes after 10 s of standstill and comes back (`UpdateBetween`; owner: 5 or 10 s, not 90); two minutes for one that has not played yet.
- A console variable that changes all the time must be `VF_NOT_NET_SYNCED` (else guests never get in). Never mark others so on the server alone: every online start failed on test197.
- A missing pad is asked for through `AskOwnPad` only, never `g_getState` directly. Cost of our parts: `Code/SplitCost.h`, group `speed`.
- Turned parts of a vehicle are solid: a barrel turned into a wall pushes the vehicle (`StopAtWalls`). Who owns a fixed gun and sits in no vehicle is put beside the gun by the engine (`SplitTurret::Left`).
- Second weapons sit on RB in vehicles; LT is the suit menu. Harbor runs at about 33 frames a second even with one player.

## Choices made for the owner
- Online code 6 digits (their wish). 4 save slots. Buttons and suit are kept per player's place, not per pad. Aztec wears his mask (his body file has it). Car slower than 1.5 m/s: no damage to people beside it.

## Where details are
- `docs/state-test173-199.md`: the newest builds, causes and repairs. `docs/state-test133-172.md`: split-screen, Steam start, controls page, online, per build. `docs/HISTORY.md`: up to test135. `CHANGELOG.md`: for players. `docs/online-check.md`, `docs/controls-check.md`: check lists. `docs/bug-hunt/`: what is tested and what is not, faults found by reading (2026-12-31, mostly repaired since).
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
- Soldiers of the game who stand still can be 2 to 4 m beside their place in a window until they walk: for players who joined later (Barnes, Sykes), or in all windows after a skipped scene (Townhall_Leader). Left: moving them by hand can break their scripted animations.
- Coming back into a running game over a slow line (170 ms, 3 % lost) takes about 80 s; why is not known. No guesses at the variables again.
- test200, once: the gunner who got out of the VTOL (rescue, VPN) stood on it instead of beside it; unhurt, nothing beside or above them. Walking off was not tried. Fine in the other VTOL rounds.
- A helicopter whose pilot touches nothing slides along at about 3 m/s; not compared with the original.
- Open, not seen since test176: Asian_helicopter's gun silent now and then (`GUN silent` names who refuses), First_Jeep's engine at 1.00 (`CAR ... engine damage set`).
- Server thinks a bare-handed player holds a pistol; spare ammo can differ server vs client.
- "Hold [Mouse 3]" tip is original text; X reloads before use (original binding).
- Console vehicle spawn can cause "Malformed packet" (test-only).
- Ally built-in pad sometimes not detected after Ally restart.

## Licences
- `Mod/Game/Scripts/**/AreaTrigger.lua` and `FollowerNPCIdle.lua` are Crytek's SDK scripts, adapted by CrysisCoop (said in their headers and THIRD_PARTY.md). The SDK licence lets us spread changed SDK parts free of charge, non-commercially, by download, with the licence file in the zip; no donations. To do without them: the same changes as patches at run time (Lua from our DLL); not needed.
CrysisCoop own code MIT; SDK-derived code under CryENGINE 2 Mod SDK licence (non-commercial, ship
LICENSE-CryENGINE2-SDK.txt). c1-launcher has no licence: ship its two files unchanged with the author's permission and credits; don't copy its code.
- Menu crash (heap corruption 0xc0000374 ~5 s after start) when Player1\game.cfg holds r_Fullscreen = 0 (saved by windowed players) and the menu starts fullscreen. Launcher now resets it to 1 before every menu start (SetScreen in Launcher.cs, r_Width/r_Height too since test143).
