CRYSIS SPLIT-SCREEN CO-OP (test build)
======================================

Local co-op for the Crysis campaign on one PC: 1-4 players, each with their
own part of the screen and their own Xbox pad. One player can use the keyboard and mouse.

Needs: Crysis 1.2.1 64-bit (Steam/GOG/EA), DirectX 10, Windows 10/11.

INSTALL
1. Extract this zip into the Crysis folder (the folder that contains Bin64).
2. Run PlaySplitScreen.cmd. The game starts in its main menu.
3. Click the big SPLITSCREEN CO-OP button on the right (or press F2, or
   BACK + START on any pad). Every player presses START on their pad to join
   (X leaves); the mouse can drag pads to other players. Pick the screen
   layout, who gets keyboard & mouse, chapter and difficulty, then
   START GAME.
   The game reopens with one window per player.
   The first start builds the co-op levels from your own game files. That
   takes a while. Nothing else has to be installed.
   If Windows refuses to write there, run it as administrator the first time.

STARTING IT FROM STEAM
The first start asks once whether PLAY in Steam should start the split-screen
co-op. Say yes and the mod sets it up by itself; Steam closes and opens once.
Launch options you already had are kept and come back when you switch it off.
Double-click PlaySplitScreen-Steam.cmd to switch it on or off at any time.

RESOLUTION
The views take the resolution Windows is set to, on any screen shape. Change it
while you play and they are cut anew after a moment. On very wide monitors the
views are side by side from the start; on an upright one they lie in rows.

QUICK START WITHOUT THE MENU (add options after PlaySplitScreen.cmd)
  -Players 2|3|4             number of players (default 2)
  -Layout Horizontal         top/bottom (default)
  -Layout Vertical           side by side
  -Chapter 1..11 or name     Contact, Recovery, Relic, Assault, Onslaught,
                             Awakening, Core, Paradise, Exodus, Ascension,
                             Reckoning (default Contact)
  -Difficulty 1-4            Easy, Normal, Hard, Delta (default 2)
  -KeyboardPlayer 0-4        who gets keyboard+mouse (default 1, 0 = nobody)
  -Pads 0,1                  pad per player (default player N = pad N-1)
  -SoundPlayer1Only          only player 1's window plays sound

PLAYING WITH A PAD
  Tap BACK                   pause menu, only in your part of the screen:
                             SPLITSCREEN CO-OP (who plays which view), look
                             speed, invert look, teammate tags, leave game.
                             The others play on. Kept for each player.
  Hold BACK                  map and objectives; votes to skip a cutscene
  X at a vehicle             get in. With teammates in it: any free seat
  X at a downed teammate     hold it to revive them
Dead players come back after 15 seconds, or sooner with RT.

DROPPING IN AND OUT
Press START on a controller nobody plays with, at any time in a running
game: the next player joins and the screen rearranges (up to 4 players).
PlayStation pads need a tool that makes them Xbox pads, such as Steam Input
or DS4Windows; there START is OPTIONS.
A player can leave from the pause menu while the others play on; START on
that pad brings them back. If your controller dies, press START on another
one to go on with it. A window that crashes comes back by itself after about
30 seconds.

CHANGING PADS WHILE PLAYING
Pause menu > SPLITSCREEN CO-OP shows the monitor with everyone's view. Pick
up a controller with A, move it to a view, drop it with A: it plays that view
from now on, and the two players swap. With keyboard and mouse: Esc, then the
SPLITSCREEN CO-OP button (or just F2), and drag.
Players who come back keep the weapons they had. When the last player leaves
the game, the main menu opens again.

STILL A TEST BUILD
All views share one monitor; one monitor per player may come later. What was
tested in each build is in CHANGELOG.md on the project's GitHub page.

Your single-player saves are never used: every player gets their own
profile under Documents\My Games\Crysis SplitScreen.

UNINSTALL
First switch the Steam start off (double-click PlaySplitScreen-Steam.cmd), if
it is on. Then delete Mods\CrysisCoop,
PlaySplitScreen.cmd, PlaySplitScreen-Steam.cmd, README-SplitScreen.txt,
Bin64\CrysisSplitScreen.exe and Bin64\CrysisHeadlessServer.exe.

CREDITS
- CrysisCoop by Kroniver and contributors (MIT) - the networked
  campaign co-op this mod is built on.
- c1-launcher v8 by ccomrade - runs the game windows and the co-op server.
  Included with the author's permission (Bin64\CrysisSplitScreen.exe and
  Bin64\CrysisHeadlessServer.exe): https://github.com/ccomrade/c1-launcher
- c1-mod-sdk by ccomrade; CryENGINE 2 Mod SDK by Crytek (licence in
  Mods\CrysisCoop\LICENSE-CryENGINE2-SDK.txt).
Non-commercial fan mod. Not affiliated with Crytek or Electronic Arts.
