CRYSIS SPLIT-SCREEN CO-OP (test build)
======================================

Local co-op for the Crysis campaign on one PC: 1-4 players, each with their
own part of the screen and their own Xbox pad. One player can use the keyboard and mouse.

Needs: Crysis 1.2.1 64-bit (Steam/GOG/EA), DirectX 10, Windows 10/11.

INSTALL
1. Drag everything in this zip into the Crysis folder (the folder that
   contains Bin32 and Bin64). In Steam: right-click Crysis > Manage > Browse
   local files. No file of the game is replaced.
2. Press PLAY in Steam. If Steam asks what to start, pick "Play Crysis"; the
   second entry, which has no name, opens the co-op too. The game starts in
   its main menu.
   Without Steam, start Crysis as usual.
   Any button skips the videos before the main menu.
3. Click the big SPLITSCREEN CO-OP button on the right (or press F2, or
   BACK + START on any pad). Every player presses START on their pad to join
   (X leaves). To give a pad to another player, drag it with the mouse, or
   move the pointer with the right stick and hold RT. Pick the screen
   layout, who gets keyboard & mouse, chapter and difficulty, then
   START GAME.
   The game reopens with one window per player.
   The first start builds the co-op levels from your own game files. That
   takes a few minutes, and a dark screen shows how far it is. Nothing else
   has to be installed. Windows may ask for permission to write there.

THE NORMAL CRYSIS
Hold SHIFT while you press PLAY, until the game starts. The dark start screen
takes SHIFT too, as long as it says so.
To switch the co-op start off for good, delete avifil32.dll from Bin32 and
Bin64. Mods\CrysisCoop\Bin64\CrysisCoopLauncher.exe still starts the co-op.

RESOLUTION
The views take the resolution Windows is set to, on any screen shape. Change it
while you play and they are cut anew after a moment. On very wide monitors the
views are side by side from the start; on an upright one they lie in rows.
Text and HUD grow with the resolution: 1080p, 1440p and 4K look the same,
only sharper.

QUICK START WITHOUT THE MENU
(a shortcut to Mods\CrysisCoop\Bin64\CrysisCoopLauncher.exe with these options)
  -Players 2|3|4             number of players (default 2)
  -Layout Horizontal         top/bottom (default)
  -Layout Vertical           side by side
  -Chapter 1..11 or name     Contact, Recovery, Relic, Assault, Onslaught,
                             Awakening, Core, Paradise, Exodus, Ascension,
                             Reckoning (default Contact)
  -Difficulty 1-4            Easy, Normal, Hard, Delta (default 2)
  -KeyboardPlayer 0-4        who gets keyboard+mouse (default 1, 0 = nobody)
  -Pads 0,1                  pad per player (default player N = pad N-1)
  -FourPlayerShadows 2|1     medium or low shadows when four play on this PC
                             (in the menu: LIGHTER GRAPHICS WITH 4 PLAYERS)
  -FreshStart 1              restart the game between two chapters when Windows
                             runs out of memory (default 0 = never; on trial)
  -SoundPlayer1Only          only player 1's window plays sound

YOUR OWN CONTROLS
  Pause menu > CONTROLS, or CONTROLS on the setup screen (Y = next player).
  Pick an action, press A, then the new button; keep it held to use its HOLD.
  Also ready-made layouts, look speed, dead zones, vibration and, for the
  keyboard player, the keys. BACK and START can't be changed. Everything is
  saved per player. The controller pictures are two .dds files in
  Mods\CrysisCoop\Game\Textures\SplitScreen: put others there if you like.

PLAYING WITH A PAD  (standard layout)
  Tap BACK                   pause menu, only in your part of the screen:
                             SPLITSCREEN CO-OP (who plays which view), look
                             speed, invert look, teammate tags, leave game.
                             Settings are kept for each player.
  Hold BACK                  map and objectives
  B, START or BACK           in a cutscene: vote to skip it (keyboard: F5). It is
                             skipped once every player has pressed.
  X at a vehicle             get in. With teammates in it: any free seat
  X at a downed teammate     hold it to revive them
Dead players come back after 15 seconds, or sooner with RT.

DROPPING IN AND OUT
Press START on a controller nobody plays with, at any time in a running
game: the next player joins and the screen rearranges (up to 4 players).
PlayStation pads need a tool that makes them Xbox pads, such as Steam Input
or DS4Windows; there START is OPTIONS.
Player 1 is the host: when player 1 leaves the game, it ends for everyone.
Players 2 to 4 can leave from the pause menu while the others play on; START on
that pad brings them back (F2 for the keyboard player). The pause menu
opens with BACK on a pad and with F2 on the keyboard. If your controller dies, press START on another
one to go on with it. A window that crashes comes back by itself after about
30 seconds.

CHANGING PADS WHILE PLAYING
Pause menu > SPLITSCREEN CO-OP shows the monitor with everyone's view. Pick
up a controller with A, move it to a view, drop it with A: it plays that view
from now on, and the two players swap. With keyboard and mouse: F2 (or Esc and the
SPLITSCREEN CO-OP button), then SPLITSCREEN CO-OP, and drag.
Players who come back keep the weapons they had. When the last player leaves
the game, the main menu opens again.

STILL A TEST BUILD
All views share one monitor; one monitor per player may come later. What was
tested in each build is in CHANGELOG.md on the project's GitHub page.

Your single-player saves are never used: every player gets their own
profile under Documents\My Games\Crysis SplitScreen.

UNINSTALL
Delete Mods\CrysisCoop, Bin32\avifil32.dll, Bin64\avifil32.dll,
Bin64\CrysisSplitScreen.exe, Bin64\CrysisHeadlessServer.exe and
README-SplitScreen.txt.
Players' settings are in Documents\My Games\Crysis SplitScreen.

CREDITS
- CrysisCoop by Kroniver and contributors (MIT) - the networked
  campaign co-op this mod is built on.
- c1-launcher v8 by ccomrade - runs the game windows and the co-op server.
  Included with the author's permission (Bin64\CrysisSplitScreen.exe and
  Bin64\CrysisHeadlessServer.exe): https://github.com/ccomrade/c1-launcher
- c1-mod-sdk by ccomrade; CryENGINE 2 Mod SDK by Crytek (licence in
  Mods\CrysisCoop\LICENSE-CryENGINE2-SDK.txt).
Non-commercial fan mod. Not affiliated with Crytek or Electronic Arts.
