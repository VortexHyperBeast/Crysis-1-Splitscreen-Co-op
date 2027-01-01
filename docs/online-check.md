# Online co-op: check list for the test handheld

## Synchronization (test158 on; everything on one PC, two launchers, a made-up slow connection between them)

```
powershell -ExecutionPolicy Bypass -File scripts\split-drive.ps1 -Crysis <folder> -ViGEm <folder> -Group farsplit,far
powershell ... -Group sync,onlinemenu,setup,skips
powershell ... -Group tour
```

S1. **sync** (about 30 minutes): start from two launchers; then over a home network (5 ms), a VPN (40 ms, 1 % lost) and far away (120 ms, 3 % lost)
    each time: everybody moves, player 1 drives and 4 rides, player 3 drives and 2 rides, revives over both PCs, player 3 kills an enemy, a scene skipped by all;
    player 4 leaves and comes back in mid-chapter; breaks of 5 s and 20 s, after which everybody must be in the game again by themselves.
    Each point compares the server with all four windows (positions, health, weapon, suit mode, seats, enemies, cars, doors, items, objectives, scene, time of day).
S2. **tour** (about 45 minutes): the same comparison in every chapter after Recovery, over the VPN connection.
S3. **long** (about 40 minutes): 30 minutes of play over the VPN connection: drop-outs, memory, frame rate, traffic.
S3b. **endurance** (splitscreen) and **enduronline** (two launchers, `-Connection`): four players through all ten chapters from Recovery on and back to Recovery. Per chapter: who ended or dropped out, seconds to load per window, frame rate and longest frame, memory of every program at rest (90 s, nobody moves) and in play (`-Minutes`, 5). About 2 hours each with everything; `-Levels village,harbor,ice` for a short one (about 40 minutes). Table: `endurance.txt`, every 10 seconds: `endurance.csv`. The FRAMES lines in the logs (builds after test172) also say which part grew: script, textures, meshes, sound. LOOK = below 25 frames a second, a frame of more than 1 s, or more than 3 MB a minute at rest.
S5. **farsplit** and **far** (about 12 and 15 minutes): four players in splitscreen, then from two launchers. Somebody is moved or drives far away:
    how long do the other windows show them at the old place? With the build's own bandwidth: PASS or FAIL; with 50000 as in test153 and older: LOOK (the fault as it was).
    `sync`, `far` and `long` write a `...-timeline.txt`: every second in which a window had somebody elsewhere (`scripts/sync-timeline.ps1` does it for old files).
S4. **online, setup, skips**: as before (joining and splitscreen unchanged).

Report: RESULTS.txt as it is; for every FAIL the first 15 lines of its `sync-NN.txt`. One window behind in one value for a moment is no fault;
a line that lasts for seconds is.

How it works: `link.txt` in the guest's data folder ("Crysis SplitScreen B"), read only with `-TestHelpers`: `40 10 1` = ms there and back, up to so many ms more, % lost each way;
`break 5` = nothing gets through for 5 s. `split_test sync <seconds>` makes the server and all windows write `sync.txt`; `split_test aim <player> <seconds>`
turns a player to the enemy of `split_test shoot`. The comparison: `scripts/split-drive/Sync.cs`, its own test `scripts/sync-test.cs`.

## Menu and joining (passed on test157 except 1, menu 7)

By script (3 free controller places; the script is newer than the build only if the coordinator says so):

```
powershell -ExecutionPolicy Bypass -File scripts\split-drive.ps1 -Crysis <folder> -ViGEm <folder> -Group onlinemenu,online,setup,session,skips
```

1. **onlinemenu** (about 25 minutes; the menu by pad, a second launcher plays the other PC; from the first build with the lobby on):
   menu 1 opening by D-pad and A, YES/NO, at most 3 players here, B back; menu 2 HOST with 2 players opens the lobby: code, nothing loads,
   difficulty and second save; menu 3 the same with pad 2 off: 1 player; menu 4 NO does not change the setup of YES; menu 5 a guest is
   in the lobby with name and ping and leaves again, joins, START begins with 3, next chapter, LEAVE GAME = back in the lobby on
   Recovery, START again; menu 6 the 6 digits by pad into a running game, the host is killed: message in the menu; menu 9 JOIN into a
   lobby: sees what the host changes, host closes it: message; menu 7 a code that nobody has, then HOST'S ADDRESS typed by pad;
   menu 8 splitscreen's own settings unchanged. Pictures "lobby-...": nothing cut off, code and addresses readable.
2. **online** (about 10 minutes): four players from two launchers: own controls, grenade, shots, reviving both ways, shared car, scene,
   LEAVE GAME of player 4 and coming back (test156: failed; "[SplitTest] PAUSE short press" in Player4.log = the new code
   caught a press between two frames), wrong code, LEAVE GAME by the host.
3. **setup, session, skips**: splitscreen as before.

4. **names** (about 6 minutes; new after test159): names typed on the setup screen and in the pause menu, the list of players on the right,
   BUTTON NAMES to PLAYSTATION and back, the name after leaving and coming back. Pictures "names-...": list see-through and beside the menu,
   nothing cut off or on top of each other; AB and K on list, message and tags; symbols (cross, circle, square, triangle) only in player 1's view.
   In all groups: a line "stood ... m from where the server has them" is the repair of the 6 m fault: count them, no fail.
   **suit** (about 12 minutes; needs a build with `Code/SplitLook.cpp`): SUIT in the pause menu, both windows, arms, firing, down, revive, death,
   not in a seat, coming back, next chapter. LOOK lines need eyes: no T-pose, gun in the hand, Korean arms. By hand once: the four suit modes
   and cloak (switch while cloaked: it changes after the cloak), ladder, swimming, a scene.
   **squad** (about 6 minutes; needs a build after test175): PROPHET, PSYCHO, JESTER, AZTEC by test command (the menu does not offer them yet):
   whole body with head, materials, gun in the hand, down, revive, in a car, back to the plain suits. A look that passes is offered by raising
   `kOffered` in `Code/SplitLook.h` (order of `ESuit`). By hand: the four suit modes and cloak.
   **light** (about 20 minutes, splitscreen, needs the build with the row LIGHTER GRAPHICS WITH 4 PLAYERS): four players with their own graphics, medium shadows, low shadows, and low effects (water, volumetric, post-processing, motion blur); table `light.txt`, one picture of each from the same place (`light-*`, for choosing between medium and low). Then: player 1's own shadow level is back after a game with low ones, and the row in the menu (off, medium, low). On test182 low shadows gave player 1 65 instead of 43 frames a second while busy.
   **chapters** (about 30 minutes, splitscreen): four players go through village, harbor and ice five times, nothing else. Table `chapters.txt`: memory of every program at rest at every visit. `chapters-grown.txt` (after test178): which textures, meshes, entities and parts of the engine are more at the last visit than at the first two. PASS = from the second visit on, less than 15 MB more for each change of the chapter. Any build since test173, but textures and meshes in the FRAMES lines are right only after test178.
   **chapters1** (about 15 minutes): the same with one player and three rounds. Both end with "tidied up": what Windows gets back when the heaps are cleaned. See `docs/memory-plan.md`.
   **speed** (about 20 minutes; splitscreen only; builds up to test178 give frame rate and load, later ones also the COST values): 1, 2 and 4 players, each standing, in a busy moment (all walk, turn and fire, an enemy attacks) and loading Harbor. To compare two builds, run it on both with the same power setting and the charger in the same state. Table `speed.txt`: frames a second, middle/95 %/99 %/worst frame, processor cores and graphics card per program, log lines a minute and what one costs, and the mod's own parts in ms a frame (mean/worst; `test` is the helpers' own, no player pays it). LOOK = a window below 30 frames a second, or 1 frame in 100 longer than 50 ms.
   **edge**, **edgeonline** (about 6 and 9 minutes; need a build with "EDGE" lines): over the mission's edge on foot and by car, in splitscreen and as
   a guest: the warning is on that player's screen with a countdown, damage only after it, turning back ends it, no damage while down, a revive
   out there works. Pictures "edge-...": the warning only in that player's view, nothing on top of it.
5. Last, in this order: **vehicles, vehdeath, latejoin, seats, guns, vehback, onlinefaults, vehonline, count** (every kind of vehicle: seats, guns, driving, getting out; deaths in seats and wrecks). "Badly hurt in the seat"
   (builds with the lobby): in ground vehicles they get out and go down beside it; in aircraft and boats they die, LOOK is right there.

By hand or by a look at the pictures that the script made:

4. Pictures "waiting-...": code as 123 456 in large digits, addresses of this PC below it, players in the right colours, nothing cut off.
5. Picture "code-message": red line THE CODE HAS 6 DIGITS above the number pad. "address": HOST'S ADDRESS page with 127.0.0.1.
6. Keyboard on the code page: digits, number block, Ctrl + V of "123 456", Backspace, ENTER. A 7-digit number in the clipboard is refused.
7. Pause menu of the host: CODE FOR JOINING below the panel.
8. Splitscreen game (not online): UDP only on 127.0.0.1 (`Get-NetUDPEndpoint`).
9. Any Windows Firewall question: when, which program, a picture. Leave it unanswered.

Not provable on one PC: whether the search reaches a second PC, over the home network and over each VPN.

Notes: the keyboard's F2 opens the pause menu only for the player with keyboard and mouse (`-KeyboardPlayer`), BACK on every pad.
Players whose pad is off do not count for the skip vote (0/3 with four players is right then).

Report once: passed / failed per number, and the key log lines for failures.
