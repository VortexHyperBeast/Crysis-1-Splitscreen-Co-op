# Controls page: check list for the test handheld

```
powershell -ExecutionPolicy Bypass -File scripts\split-drive.ps1 -Crysis <folder> -ViGEm <folder> -Group controls,names,buttons
```
Needs two free controller places, about 30 minutes; point 9 needs a third. The players' own control files are put back at the end.

1. Setup screen: the button CONTROLS beside START GAME opens the page of the player whose pad pressed it; Y shows the next player. A button that is in use is named, with SWAP.
   LOOK: the controller in the picture is Vortex's (black Xbox One), upright, with no box around it. FAIL `NOT loaded` = the .dds files are not found. (test166 to 169: the levels tool moved them to `Mods\CrysisCoop\Removed`; a new build brings them back.)
2. In the game a player's buttons are their own: player 2 jumps with X, player 1 does not.
3. Pause menu > CONTROLS: the page covers only that player's view, the others play on. BACK can not be given away.
4. Fire on RB, aim on RT (1.5 s after the shot: the game refuses to aim while it fires), crouch by holding X (a tap uses), lie down by holding B, night vision on the D-pad (LOOK: green view).
5. Look speed left/right 200 % turns clearly faster; layout MODERN SHOOTER aims with LT.
6. After LEAVE GAME and START the buttons are still the player's own.
7. Layout DRIVE WITH TRIGGERS: RT accelerates a car.
8. Keyboard player: page KEYBOARD, JUMP on K, kept.
9. Four players: JUMP is still on K after a new start; LOOK: picture `controls-quarter`, the page readable in a quarter of 1080p. By eye on `controls-in-game`: the same in half.
10. BUTTON NAMES = PLAYSTATION on the page shows the white DualSense, as large as the Xbox controller.
11. Quick basics: groups `names` and `buttons` still pass (the pause menu and the setup screen have a new row / button).

Not covered by the driver, only if time is left: vibration strength, dead zones, sprint = HOLD, aim = HOLD, pad swap (the buttons stay with the player's place, not with the pad).

How it works: `Code/SplitPads.h` (model, no engine), `Code/SplitControlsPage.h` (page, no engine), `Code/SplitControls.cpp` (between pad and game). Test of the first two on any PC:
`g++ -std=c++17 -ICode scripts/controls-test.cpp -o ct && ./ct`. With `-TestHelpers` every window logs `[SplitTest] CONTROLS ...`: the page, `pad <player's> game <what the game sees>`, `action`, `state`, `turned`.
