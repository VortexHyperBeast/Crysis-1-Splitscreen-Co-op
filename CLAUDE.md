# CLAUDE.md: Crysis 1 split-screen co-op

Read this first. Keep it short; update "Current state" and "Known bugs" when they change.

## What this is
Local 1-4P split-screen co-op for the Crysis 1 campaign (1 monitor, Xbox pads, optional KB+M).
Built on **Kroniver/CrysisCoop** (networked co-op, imported at repo root, upstream c908315) plus our split layer:
one headless server + one windowed client per player, each client placed in a borderless screen region and
fed by its own pad.

## Branches and releases
- `claude/project-thread-dard4x` = all code + test pre-releases after test135. Work here. (`claude/project-thread-wcklmf` = up to test135, `claude/project-thread-epvhrs` = up to test132, `claude/project-thread-8453nc` = up to test113, `claude/project-thread-0bwplt` = up to test86; no longer updated.)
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
- `Code/SplitPlayers.h`: names (`PlayerN/name.cfg`), the list of players, the typing page, the place of the pause panel (`Place`); no engine types. Inside the game a player stays `PlayerN` (rejoin, weapons, votes); show names only through `SplitScreen::PlayerName/EntityName`. The server sends the list once a second (`eFlow_Players`).
- `Code/SplitLook.cpp/.h`: SUIT (American/Korean nanosuit, `PlayerN/suit.cfg`), sent with the name, each window changes the model itself (`Wear`); test `split_test suit 2 korean`, driver group `suit`. Not run in the game yet; squad models (Psycho, Prophet) after it.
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

## Current state (2026-12-31)
- **test153 = release candidate** (ROG-ALLY-1: all driver groups pass, both scopes too: a tap of RB aims; the assault scope is a tube on the gun, without black sides): the 10 fixes from the code review (`/mnt/project-files/bug-hunt/test152-code-review.md`; list in CHANGELOG), `split_test attach` asks from the player's window, new `split_test next <level>`. Driver groups `hang`, `pad`, `faults` check the fixes; `session` now ends a chapter so that CONTINUE has weapons to compare. Test switch `-ExtraArgs "-split_testhang 1|2"`.
- test152 passed on ROG-ALLY-1: quit (BACK + START in the main menu, fix `CSplitMenu::PadOpensScreen`), buttons, leave/come back, LEAVE GAME by player 1, setup, skips. A SOCOM for a moment after coming back is the multiplayer pistol before the own weapon; not a fault.
- The project's `release-0.1.0-beta` folder has test153 with its texts. Not published; the owner publishes. Then `docs/release/README-main.md` and `THIRD_PARTY-main.md` go to `main`, after the owner's OK.
- Test PC now: ROG-ALLY-1 only (ROG-ALLY-2 is used by another chat). Its built-in pad holds place 1; the driver uses the free places.
- test151 passed on ROG-ALLY-2: both Steam entries, launch option with and without -dx9, one press on START GAME with a pad off, arrows by mouse and RT, pointers and dragging, skip by B/START/BACK/F5, players without a pad don't block the vote, views stay visible after skips, binoculars with 1, 2 and 4 players. The normal game crashes there without our files too: not our bug.
- Open: blank view never reproduced; VirusTotal for the newer files; 4K on a real screen; a full playthrough by people.
- Goal now: a public drag-and-drop build (GitHub release, maybe Nexus Mods). Don't publish the official release until the owner has seen it and says so. Drafts: `docs/release/` (README for main, release notes).
- **Start from Steam** (works with the real game on the Ally since test139, option 1 = Bin32): `Code/Start` = `avifil32.dll` in Bin32 and Bin64. Steam's PLAY runs `Bin32\Crysis.exe` (seen on the Ally); it loads CryGame -> CryAction -> CrySystem.dll, which imports AVIFIL32, and Windows takes ours first (seen on the Ally). It passes every function on, and takes the first GetProcAddress call after that (from CryAction; test137/138 waited for Crysis.exe, which never calls again) to run `CrysisCoopLauncher.exe -FromGame` and wait. Exit code 0/11 = end, 10 = go on as the normal game. SHIFT, `-mod`, `-normal`, `+map`, `+connect` or no Mods\CrysisCoop = normal game. Log: `Documents\My Games\Crysis SplitScreen\Start.log`; loaded at all: `%TEMP%\CrysisCoopStart.txt`. Test: `scripts/build-start.ps1` (runs in every build). The code that changed Steam's launch options (test135) is removed.
- Player 1 = host (owner, 2026-12-29): when they quit, `EndForAll` in Launcher.cs closes everybody; crash or lost pad is not quitting. Players 2-4 drop in and out.
- Videos before the menu (test146): any button skips all (`SkipsVideo`, PatchMenus.cmake); after a game the launcher passes `-split_novideos 1`. They still play when nobody presses.
- test146 passed on the Ally (videos, START GAME with who joined, Alt+F4 while loading, CONTINUE weapons, skip vote). test147 only moves the skip line into the bottom left corner; passed. The owner publishes.
- test151 = test150 + the main menu takes the keyboard once after its start (`FocusMenu`; log "Main menu has the keyboard"). The cause of the blank view (test148 fix) is not proven: not reproduced on either Ally.
- test150 = test149 + players without a pad that is on do not count for the skip vote (`NoInput`, `m_voteAway`; not run in the game yet).
- test149 = test148 + black beside the 16:9 binocular/scope movies in wider views (`SplitScopeSides.inc`; not run in the game yet).
- test148 (built, not run in the game yet): setup screen, right stick = a pointer per pad, RT/RB grabs a pad and clicks (`UpdatePointer` in SplitMenu.cpp). The pads page of the pause menu has its own code (A picks up, left stick moves) and is unchanged. Also: skip vote by one press of B/START/BACK in a scene (`TakeSkipPress`, buttons masked from the game), votes stay; hidden windows keep WS_EX_TOPMOST (`ForceTopmost`, `CheckSeen` logs what covers a view). Both skip bugs proven in the logs of the owner's main PC (test147, Windows 11, RTX 4070, 2560x1440): votes withdrawn by repeated holds; Player2 asked for its place on top every 0.5 s ("Window placed" about 45 times) and Windows refused.
- First start: the launcher reads the level builder's `--progress` lines and shows chapter and bar on the dark start screen.
- Virus scans: every build is scanned by Windows Defender (step in the build) and ClamAV (own job). Nexus Mods uses VirusTotal, which is not part of the build. Keep it plain: no downloads, no removing of download marks, no hidden windows by switches. The programs are started directly (`StartExe`), so the download mark brings up no question.
- Text sizes: our own texts are in 800x600 units, so they grow with the view. `CSplitMenu::DrawMiddle` replaced Draw2dLabel (fixed pixels, tiny at 4K). Teammate tags have at least about 13 pixels. 1440p seen in the owner's logs (menu, 2560x720 views, full-screen scene); 4K only by calculation.
- Tested on the Ally up to test140: Steam start, first start, SHIFT, scaling 150%, network on this PC only, 1-4 players join/leave/crash/layout. test141 (F2 = co-op pause menu for the keyboard player with keys and mouse; held stick in the co-op menu) passed there except the co-op menu; test142 = fix (the opening click also hit the row under the pointer) and BACK tap up to 0.3 s. test142 on the Ally: those pass, but some Steam starts draw the whole main menu twice as high: probably started on the r_Height saved by player 1's half of the screen; proven and fixed: test144 sets the saved size first and logs "[SplitScreen] Screen (...)" in Menu.log. test144 passed the held stick, player 1 = host by Alt+F4 and LEAVE GAME; its menu came back with a title bar, test145 fixes that (`KeepMenuBorderless`, `ShowMenu`) and short START presses (`WatchTaps`). VirusTotal has no result for the new files. This session type may not create releases (HTTP 403), so the owner makes the release: files in the project's `release-0.1.0-beta` folder; README for `main` goes in at the same time.
- VirusTotal (test139): zip 1/66, launcher 4/68, all machine-learning guesses. test140 made the launcher plainer (no registry write, no key polling, icon); not rechecked yet. `docs/release/FALSE_POSITIVES.md` = report drafts, nothing sent.
- Resolution and scaling changes during a game passed on the Ally (test135).
- Each pre-release also has `CrysisSplitScreen-public.zip` = the same files without the PDB, for the public release.
- Everything learned per build up to test135 (logs, test commands, chapter details, limits): `docs/HISTORY.md`. Grep it, don't read it whole.
- Test driver: `scripts/split-drive.ps1` + `scripts/split-drive/*.cs` (C# 5) runs the check list by itself with 4 ViGEm pads: groups setup, skips, scopes, rifles, pictures, session, buttons, quit, hang, pad, faults, start, normal, steam; needs ViGEm driver and client package. Works beside a real pad.
- Vehicle groups (`Vehicles.cs`, `VehiclesMore.cs`, commands in `Code/SplitTestVehicles.inc`): vehlist, vehicles, vehdeath, vehback, seats, latejoin, guns, count, vehonline, onlinefaults; options `-Levels`, `-Players`, `-Connection`. First run on test162: most FAILs were the script's own (vehicles put outside the mission's edge, ForbiddenArea.lua hurts 35 a second there; drives of 100 m and more). Repaired driver + `split_test safe|edge`, `place <id> crew`, `beside ... [seat]` need the next build; not run yet.
- Test helpers: `-TestHelpers`, commands in `Code/SplitTest.h`. CONTINUE starts a chapter from its beginning. Several monitors are switched off (`kSeveralMonitors`, `SeveralMonitors` in Launcher.cs).

## Controls page (merged into the online branch as b467d1f, built as test169; 2026-12-31)
- test169 on ROG-ALLY-1: works, night vision too, two faults. (1) Pictures missing: `CrysisCoopLevels.exe` moves every file that is not in its `ModFiles` out of `Game` at each start; the two .dds are in the list now, come back from `Removed` (`BringBackPictures`), and Package fails for a shipped file that is not in the list. (2) Aim on RT did not zoom right after a shot: probably the test step (it waits now; the state line says raised/firing/busy); not proven. Next: group `controls` again, with point 9 (four players, JUMP on K after a new start). Loading of the .dds by the engine still unproven.

## Online co-op (branch `claude/project-thread-ki7h9z` only; owner said go 2026-12-31: home network + VPN, join code)
- `Code/Launcher/Online.cs`: only the launchers talk between PCs (one UDP port on the host, 64087 first; the server then takes the next port). Server and windows stay on 127.0.0.1; the launchers pass their packets on. No UPnP, no Steam; both could replace the sockets there.
- `-Host`: code in `Launcher.log` and `online.txt` (with every address). The code = 6 random digits (Vortex), no address in it: JOIN sends HELLO as a broadcast from every address of the PC to all ports in `JoinCode.Ports` (Windows sends a broadcast into one network only) and tries its code with whoever answers. `-Address` for networks without broadcast (Tailscale). `-Join CODE`: the host gives out numbers 2-4 (PlayerN stays unique); `m_profileOf` / `-split_profile` keeps this PC's own settings folders. `remote` in session.cfg = players on other PCs (enemy strength, JOINED/LEFT lines).
- Two launchers on one PC: `-TestData B` (folder "Crysis SplitScreen B", `-split_data B`), `-TestPads 2,3`, `-TestRects` (counted from this launcher's player 1). Tested in the build: `scripts/online-test.cs` and two launchers in `build-start.ps1`.
- Rules: host = player 1; host quits = all quit; skip votes over all PCs; CONTINUE only on the host. Step 2 written: `Code/SplitOnline.h` (pages, no engine types: draws outside the game), `SetOnline`/`Choose`/`DrawGathering` in SplitMenu.cpp; own files `online.cfg`, `online-progress.cfg`, `online-team.cfg`; the lobby waits for the host's START (`MayBegin`, session.cfg `begin`; launcher `-Begin` skips it). Step 3 written: errors of online games go to `online-notice.txt`, and the menu shows them (`Page_Notice`) with the code still there. Check list: `docs/online-check.md`; driver groups `online`, `onlinemenu`. test154/156 ran on ROG-ALLY-1 (two launchers on one PC). Never run: two real PCs, a VPN, a firewall question.
- Synchronization is tested on one PC first (owner, 2026-12-31: before any real two-PC test): `link.txt` = made-up delay/loss (`TestLink` in Online.cs), `split_test sync|aim`, driver groups `sync`, `tour`, `long` (`scripts/split-drive/OnlineSync.cs`, comparison in `Sync.cs`). test158 found: with the default `sv_bandwidth` people moved far away stay at the old place in other windows (own commit 83dffe6, wanted for the split-screen release too), and moved cars at rest are never sent (3a5d66f, `SendParkChecks`). test159 = both; check with groups `far`, `farsplit`. Compile the driver with Roslyn, C# 5, warnings as errors, before a push (PowerShell 5.1 refuses warnings). Then `docs/two-pc-test.md`. Release after the first split-screen beta.
- Lobby (after test162): the menu starts the launcher with `-Lobby -Save N` and stays open; `Gather`/`BackToLobby` in Launcher.cs, `Page_Lobby` in SplitMenu.cpp, `LobbyPage`/`ReadLobby` in SplitOnline.h. Launcher -> menu: `lobby.cfg`; menu -> launcher: `lobby-ask.txt` (chapter, difficulty, save, begin, leave). Between PCs: Tell (names, ping) and Lobby (the host's text) in Online.cs. After the host's LEAVE GAME the launcher starts the menu with `-split_lobby 1`. Saves 2-4: `online-progress-N.cfg`, `online-team-N.cfg`, `online-players-N.cfg` (`-split_save N`). Tested in the build (build-start.ps1) with stand-ins for the game; driver group `onlinemenu`.
- After test159 (compiled, nothing run yet): button names, names + list, `SendStandChecks` (somebody at rest about 6 m off in one window, cause not proven, also seen on test158), bug hunt findings B1-B3, B6-B12 (`/mnt/project-files/bug-hunt/coverage-and-gaps.md`); B4 (`LeaveSeat` in CoopRevive.cpp: out of a ground vehicle, then down) came with the lobby; not done: B5 (lone driver and mounted gun). Driver group `names`. After test159: `SendPlaceChecks` (every player's place once a second, windows more than 15 m off on foot, 50 m in a car, correct it). Test-only cause: a car put elsewhere by `flat` was sent back by its driver's window. After test169 (not built): the place check also compares seats (a teammate in the wrong seat in one window: `kMateSeat`, seated again by the server), `PLAYER death in vehicle=` tells destroyed/damage/speed/height, repaired vehicle checks (664025e). test169: lobby, names, suits, session passed; revives failed only in the far stage: the log shows Player1 bleeding out before the test's step and Player4 (the helper) down in its place, so enemies most likely; the driver now makes everybody well and safe first (`Ready`). Reach now also counts from the server's place (`DownedPlace`), and `REVIVE use without a target` says why. Driver with a dead engine over a bad connection: `CheckOwnSeat` starts it; `SeatReturn.again`. test170 = all this. After test170 (not built): test command `feed` in mouse.txt (`feed click more0`, `feed hold 17 5000`): the driver uses it by itself when no game window comes to the front.

## Known bugs (unfixed)
- Server thinks a bare-handed player holds a pistol; spare ammo can differ server vs client.
- "Hold [Mouse 3]" tip is original text; X reloads before use (original binding).
- Console vehicle spawn can cause "Malformed packet" (test-only).
- Ally built-in pad sometimes not detected after Ally restart.

## Licences
CrysisCoop own code MIT; SDK-derived code under CryENGINE 2 Mod SDK licence (non-commercial, ship
LICENSE-CryENGINE2-SDK.txt). c1-launcher has no licence: ship its two files unchanged with the author's permission and credits; don't copy its code.
- Menu crash (heap corruption 0xc0000374 ~5 s after start) when Player1\game.cfg holds r_Fullscreen = 0 (saved by windowed players) and the menu starts fullscreen. Launcher now resets it to 1 before every menu start (SetScreen in Launcher.cs, r_Width/r_Height too since test143).
