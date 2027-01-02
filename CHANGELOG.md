# Changelog

Test builds from test58 on, in plain words. "Tested" means checked on the ROG Ally (2 players, virtual pads) unless noted. "Not tested" means built but not yet run.

## Next (built into no test build yet, not tested)
- VTOLs stay at the height where you let go of UP or DOWN on the D-pad, also while flying forward and turning, and come back to it after a hit. Before, they sank by themselves after any damage to the engine, when flying forward with the nose down, and when UP was held near the greatest height. The nose no longer changes the height: only UP and DOWN do.
- Controllers no longer vibrate all the time while you sit in a vehicle with its engine running. In Onslaught, where everybody starts in a tank, all four did from the first second.
- Controllers go quiet in the pause menu, in scenes, while down or dead, while a chapter loads, when leaving and after a crash.
- Trying out VIBRATION on the setup screen's CONTROLS page stops by itself; the controller could go on vibrating.

## 0.8.0 = test200 (newest build; tested on one PC, online with two launchers and a made-up connection)
- When the driver gets out of a boat, the boat no longer knocks down somebody who swims beside it (happened on test199; on test200 nobody was hurt in the same test).
- Who is down can no longer get into a vehicle, where nobody could help them.
- Lost connections no longer use up the tries of a player whose game crashes later: both bring the player back by themselves.
- A player who comes back over a very slow line gets five minutes instead of three, as long as the joining moves on (compiled only, no test needed it).
- After getting out under a tank's turned barrel nobody is moved aside for nothing.
- Passed: getting in and out and changing seats, coming back, faults online, chapter changes over a made-up VPN, setup 9 of 9, skips 10 of 10, all vehicles of the tank chapter, one drives and one shoots. All vehicles of the chapters online over a made-up VPN: 152 points passed, nobody dropped out; once a player who got out of the VTOL stood on it instead of beside it.
- Known limits:
  - Never tried: two real PCs, a real VPN, Windows' firewall question, a 4K screen, a whole campaign played by people.
  - Coming back into a running online game takes about 20 seconds at home, 50 over a VPN and 80 over a very slow line.
  - A soldier of the game who stands still can be seen 2 to 4 m beside his place until he walks, mostly by players who joined later.
  - Every chapter keeps about 50 MB more memory in each window; the game starts itself afresh between two chapters when memory runs short. Four players with high textures need about 15 GB free: with 16 GB or less choose medium textures.

## test199 (tested on one PC, online with two launchers and a made-up connection)
- Passed: setup 9 of 9, skips 10 of 10, all vehicles of the tank chapter, one drives and one shoots (also online), leaving and coming back into every seat.
- In a narrow place the gunner's barrel no longer pushes the tank away: the turret stops in front of walls and other vehicles. In the tunnel where the tank chapter begins, turning the turret could put the tank across the track, where it was stuck.
- Who leaves the game while sitting in a vehicle always comes back to that seat; now and then it was forgotten.
- A passenger's gun is no longer seen in their hands by the others during the ride.

## One drives, the other shoots (tested on test194 with the tanks and the APC, on one PC)
- Tanks, APCs and the hovercraft: with two players in it, the one at the wheel drives and looks around freely, and the first player in another seat has the turret: aims it and fires both of its weapons. A line on the screen says who has what and the buttons.
- Alone you have both, as before. Getting in or out, changing seats, dying or dropping out hands the turret over at once.
- In a tank the second player has the big turret instead of the machine gun on its roof.
- Nothing changes where the gun already has its own seat (jeeps, trucks, boats, helicopter, VTOL) or where there is only one seat (anti-air tank).

## Guests and the chapter in the mine (tested on test194 with a made-up connection on one PC)
- Players on another PC did not get into the mine chapter (and now and then not out of it) when their connection had any real delay. The server changed the speed of the sun twice in every frame there and sent it to everybody each time, and a joining window waits for that. The clock is now sent twice a second at most, and the sky still moves smoothly.

## A window that stays between two chapters (tested on test194)
- Once (test187, online, after 70 minutes) both windows of a guest did not follow into the next chapter and stayed like that. The cause is repaired (see above). Should it ever happen again, such a window now closes by itself once nothing has moved on for 10 seconds (the loading never counts) and comes back into the new chapter, with the player's weapons.

## Coming back into a running online game over a slow line (tested on test197)
- It takes 80 to 100 seconds at 170 ms and 3 % loss, and on test194 to test196 the check above closed such a window again each time until the player stayed out. A window that was just opened now gets two minutes, and the launcher tries up to ten times.

- Vehicles that the level keeps hidden and brings out somewhere else now stand at the right place for a player who joins later (tested on test197).

## When the PC runs out of memory (tested on test185 and test187, with a raised limit)
- The engine keeps about 50 MB more in every window for each chapter. If Windows has less than 1 GB left to give, the next chapter now begins with a fresh start of the whole game: same players, pads and weapons, a longer loading time. Never inside a chapter. `-FreshStart 0` switches it off. Tested on test185 by asking for the restart every time: four players on one PC, and two launchers on one PC.
- While the windows are closed for it, the screen says "Starting the next chapter" and "Restarting the game to free up memory". Players on other PCs read it too; their windows close at once and no longer stand still first (tested on test188).
- While the game's windows open, at every start, the dark screen hides the taskbar and the plain black window that the game opens in the middle first (compiled only).

## Getting out of a vehicle (tested on test188 to test199)
- Whoever still ends up in or under the vehicle right after getting out is put beside it, and it no longer crushes them.
- In the other windows, somebody who got out of a car could stand 2 to 7 m beside their real place and jump there after 4 to 5 seconds (test185). The right place is now told at once, so it should take under a second.

## A gun in the hands at the start of a chapter (compiled only)
- Whoever ended the last chapter with bare hands or binoculars, but owns a gun, starts the next one with the gun.

## Smoother play (in the builds since test179)
- A controller that is switched off or has an empty battery is asked for four times a second instead of several times a frame. Windows can be slow to answer for a missing one.
- Less work every frame on the server and four times a second in every window (looking through all things of a chapter by name).
- Every player on a PC has player 1's graphics, and the mod no longer lowers anything by itself: the medium textures with four players are gone, and whoever played an earlier test build gets their own level back at the next start. What player 1 changes while they play, antialiasing, vertical sync and brightness too, comes over to the other views within seconds; changes in another player's view don't count (tested on test188). Four players with high textures need a lot of memory (about 15 GB free): with 16 GB or less choose medium ones in the menu.
- test185 to test187 had a row LIGHTER GRAPHICS WITH 4 PLAYERS on the SPLITSCREEN CO-OP page. It is gone again: lowered shadows are only for our own tests. Who had switched it on gets their own shadow level back at the next start.
- Measured on test179: no clear change in frames a second (with four players the graphics chip is the limit).

## The mission's edge (tested on test178, split-screen and two launchers on one PC)
- Whoever leaves the mission area now sees YOU ARE LEAVING THE MISSION with a countdown in their own view. Damage starts only after it. On test172 a player was hurt at once, without a word.
- No damage out there while down or in a scene, so a teammate can revive there; after getting up the countdown starts again.

## Text chat for online co-op (tested on test177, two launchers on one PC)
- Players with a keyboard press **Y** (the game's own chat key) to write, ENTER sends, ESC cancels. Everybody sees the messages, with the sender's name in their colour, also in the lobby, in scenes and while down.
- While typing the game hears no key; whatever was held is let go. The line closes by itself after a level change, a checkpoint, a lost connection or ALT+TAB. What was typed is there again when the chat is opened within a minute.
- Page CHAT in the pause menu of online games: key, corner, opacity, fading out after 6 seconds, with a picture that shows every change. Saved per player.
- 96 letters a message, 4 messages in 5 seconds. The host says who wrote it; colour codes and control characters are removed.

## Controls for each player (tested on test169 to test171)
- **CONTROLS page:** on the setup screen and in every player's pause menu, while the others play on. On the left all actions on foot and in vehicles, on the right the controller (Xbox or PlayStation): the chosen action's button lights up, and so do the buttons that are pressed.
- Choose an action and press the new button. Keep it held to use the button's HOLD: one button can do two things. A button that is in use is named, with SWAP, REPLACE or BOTH.
- Actions that the pad did not have before: night vision, suit modes, previous weapon, pistol, rifle, explosives, drop weapon, lean, reload only, driver's seat.
- Look speed left/right, up/down and while aiming, dead zones, swapped sticks, sprint and aim by HOLD or PRESS ONCE, vibration, six ready-made layouts, reset. STANDARD is the layout as it was.
- The keyboard player gets the game's own keys on the same page.
- Saved per player. BACK and START can not be changed, so the menu always opens. The game's hints show the player's own buttons.

## Menu, names and buttons (tested on test169 to test171, where nothing else is said)
- A list of the players on the right of the pause menu and on the waiting screens: name, on which PC, ping (online), and what is up with them (down, joining, connection lost). See-through; in tall narrow views it stands below the menu.
- Everybody can give themselves a name (up to 12 letters): NAME in the pause menu, or Y / N / a click on the name on the setup screen. Typed with controller, keyboard or mouse, saved per player, shown on teammate tags, in join and revive messages, the skip vote and the list. Two players with the same name: the later one gets a number.
- When everybody else rides in a boat or an aircraft, a respawned player gets a free seat there instead of the last save alone.
- Badly hurt in the seat of a ground vehicle: the player gets out and goes down beside it, so that a teammate can help, instead of dying at once. In aircraft, boats and destroyed vehicles it stays as it was.
- A window that has somebody hundreds of metres from their place over a bad connection puts them right within about two seconds (before, up to 40 s).
- An old message of an online game no longer opens the online page at the next start of Crysis.
- Saves and settings survive a crash or a power cut in the moment they are written; a chapter that could not be noted is tried again (not tested).
- Holding and tapping buttons keeps its timing on a PC that has not been restarted for weeks (not tested).
- Online: a PC that crashed and comes back with a full game gets its places again after 15 seconds instead of 90 (tested outside the game).
- Setup screen: a mouse click that the game's input misses (such as the first one into a window that was not in front) counts all the same.
- Reviving works where the server has a downed player too, not only where their body lies in one's own window.
- A driver whose engine was off in their own window after a change of drivers over a slow connection gets it started; a driver alone and far from the team is no longer left outside when their seat is repaired.
- A teammate whom one window shows in the wrong seat, or beside the vehicle they sit in, is put right after about four seconds.
- Getting out of a boat on deep water puts the player beside it, no longer into the hull; getting out on a slope no longer ends in the ground.
- A car that stands almost still does not hurt a player right beside it. Being run over still does.
- A car standing with somebody at the wheel is at the same place in all windows.
- A boat somebody moved is at its new place for players who join later; a wrong seat within the same vehicle is repaired.
- Online: B held on the host's waiting screen asks once when others are in; short presses of START count; a line about Windows' network question.
- Online: after a server restart the game waits up to a minute for the players on other PCs. Launcher and level builder have to be the same on all PCs too. "Connection broke" and "game is full" are told apart.
- Online: a lobby. HOST opens it in the main menu before anything loads: the others join with the code, everybody sees who is in (name, ping) and what the host has chosen. The host changes save, chapter and difficulty meanwhile; START GAME loads it on all PCs. After LEAVE GAME by the host everybody is back in the lobby. Joining a running game with the code still works.
- Online: four saves, each with the chapter reached, weapons, date and players.
- Online: a line says when the host's PC has not answered for some seconds.
- SUIT in the pause menu: the American or the Korean nanosuit, for every player on their own, saved and seen by everybody, split-screen and online. In a vehicle, on a ladder, cloaked or down the change waits. Also Prophet, Psycho, Jester and Aztec, with their own faces: the others see them, your own hands stay the American suit's.
- Setting BUTTON NAMES: XBOX or PLAYSTATION, on the setup screen (for all players of this PC) and in every player's pause menu (their own, saved). It changes the names in our menus and hints and in the game's own hints, and draws cross, circle, square and triangle. The buttons do what they did.

## Online co-op, step 1 (own branch, not in the game yet)
- Players on two or more PCs in one game, up to 4 in total, each PC with its own split-screen. So far only with launcher options (`-Host`, `-Join <code>`); the menu comes in step 2.
- Step 2: ONLINE CO-OP button below SPLITSCREEN CO-OP. SPLITSCREEN CO-OP YES / NO, HOST, JOIN; typing the code with controller, keyboard, mouse or Ctrl + V; a waiting screen with the code and the players of all PCs, where the host presses START; the code in the pause menu. Its settings and its CONTINUE are separate from split-screen's.
- Step 3: when joining fails or the game ends, the menu comes back and says why, with the code still typed in.
- Join code: six digits, shown as 123 456. JOIN looks for the host by itself on every network of the PC (home network, VPN). Where a VPN cannot be searched (Tailscale), the host's address can be typed in after a search that found nothing. A wrong code or another version of the mod is refused with a message; whoever tries codes has to wait.
- Fixed after the first test in the game (test156): the waiting screen was black in Contact (the opening's fade lay over it); a short press in the pause menu could get lost at low frame rates; SPLITSCREEN CO-OP NO changed the number of players of YES.
- test158 (not in the game yet): players who join in the middle of a chapter also get changed materials and the right music; a place no longer stays taken when its player leaves while the connection is down, and a PC that lost its connection gets its own places back. The log says once a minute how good the connection is. For tests: a made-up slow, lossy connection and a comparison of the server with every window.
- test159 (not in the game yet): the other windows showed a player who was moved or had driven far away at the old place for up to a minute. Cause: the game sends each player only a small amount of data a second (`sv_bandwidth`); now 1 Mbit/s in split-screen and 400 kbit/s online. Split-screen up to test153 starts the server the same way, so it most likely has this fault too.
- test159: cars that were moved and stand still are checked in every window; players who joined late saw them where the level had put them.
- Split-screen on one PC works as before and still opens nothing to the network.

## test153
- **Leaving:** a window that hangs while it closes is ended after a few seconds, so its place is free again and player 1 leaving always ends the game.
- **Keyboard player on a pad:** when their pad goes off they get the notice too, and START on another pad within two minutes gives them that one instead of adding a player.
- **No more silent end:** when the server stops for the third time, the last window keeps crashing or the main menu crashes at the start, a message says what happened and where the log is.
- **Network port:** if the port is taken or kept back by Windows (Hyper-V, WSL, Docker), the game takes another one.
- **Cutscenes:** the hidden views are no longer moved behind the scene, which could cost them their place on top (likely cause of the blank view, not proven). The repair takes the keyboard focus three times at most.
- **Main menu:** START alone does nothing on the original menu any more (A does), so START just before BACK presses nothing behind the co-op screen.
- **Launcher killed:** the hidden server ends by itself a minute after the last player is gone.
- A Documents folder that can't be written to is named in the message; a locked settings file no longer stops the start.

## test152 (not in the game yet)
- **Main menu:** BACK + START could quit the game instead of opening the co-op screen: the original menu heard both buttons too, BACK as "quit the game?" and START as "yes" (seen on the ROG Ally with test151). It no longer hears them. B goes back as before, and the B that closes the co-op screen does nothing else.
- **Test helpers** for weapon scopes, only with the developer switch.

## test151 (tested on the second ROG Ally)
- **Main menu:** it makes sure once that it has the keyboard after a start from Steam. On the second ROG Ally, keys did nothing in the menu after Steam's second entry, while a pad worked; the cause is not proven.

## test150 (built, not in the game)
- **Cutscenes:** a player whose controller is off, unplugged or out of battery no longer counts for the skip vote, so the others can skip without them. With the controller back they count again. The keyboard player always counts.

## test149 (built, not in the game)
- **Binoculars and scopes in wide views:** with two players top and bottom, the dark frame of the binoculars covered only a box in the middle. The area beside it is black now, and the frame runs into it softly. The same goes for the weapon scopes.

## test148 (not in the game yet)
- **Co-op menu:** the right stick of any pad moves a pointer; hold RT (or RB) to grab a pad, let go to drop it on a player. RT also clicks the options and START GAME.
- **Cutscenes:** B, START or BACK votes to skip, with one press instead of a hold (F5 on the keyboard). A vote stays: pressing again took it back before. The line names the players who still have to press.
- **Windows:** a view that was hidden behind a scene could lose its place on top and stay behind other windows afterwards. It no longer gives that place away, and asks for it again if Windows took it. What covered the view is not proven: it was seen once and could not be repeated.
- **Co-op menu:** START GAME no longer stops at a player whose remembered controller is off; the game starts without them, and they can join later with START.
- **Fixed:** clicking the ">" of a setting went to the previous value, because the click area for "<" reached past it. In the pause menu the "<" of LOOK SPEED went up for the same reason.

## test147
- **Cutscenes:** the skip line stands in the bottom left corner, below the subtitles, and says that the others still have to hold the button once somebody voted.

## test146
- **Startup videos:** any key, mouse click or pad button skips all videos before the main menu at once. They are not shown again when you come back from a game.
- **Cutscenes:** the "hold F5 / Back to vote skip" line is now on the left.
- **Co-op menu:** START GAME starts with the players who joined, also when PLAYERS is set higher. The others can join while you play.
- **Closing a window:** Alt+F4 also works while a window loads or joins, and a window that was closed is gone after 12 seconds at the latest.

## test145 (Ally check running)
- **Short presses of START:** a quick press to join no longer gets lost while the picture stops for a moment or right after the pad was plugged in, in the co-op menu and during a game.
- **Back to the main menu:** the menu opened as a window with a title bar after player 1 left the game. The dark screen now stays until the menu is there, and the menu takes off a title bar if it still gets one.

## test144 (Ally check running; test143 did not compile)
- **Player 1 is the host:** when player 1 leaves the game or closes their window, the game ends for everyone. After LEAVE GAME the main menu comes back. A crash or a dead pad of player 1 does not end it. Players 2 to 4 leave and come back as before.
- **Main menu drawn twice as high:** this happened at some starts from Steam. The likely cause: the menu read the size of player 1's half of the screen, saved by the game before. The launcher now sets the saved size to the whole screen first.
- **For testing:** the log says which screen sizes the menu uses, and what pads and keys do while the co-op menu opens.

## test142 (tested: opening by mouse, Esc menu button, BACK tap; the menu was sometimes drawn too big)
- **Co-op menu opened with the mouse:** the click on the big button also pressed the setting under the pointer, which changed it and took the selection off START GAME. Clicks now count from 0.3 s after the screen opened, in the pause menu too.
- **BACK on a pad:** a press of up to 0.3 s (before 0.2 s) opens the pause menu, a longer one the map. With the map open, a short press closes the map first.

## test141 (tested: pause menu by keyboard and mouse, leaving and coming back; the co-op menu point failed)
- **Pause menu for keyboard and mouse:** F2, or Esc and the SPLITSCREEN CO-OP button, now opens the same menu as BACK on a pad, with LEAVE GAME. Use the arrow keys, Enter and Esc, or click. The pads page is its second entry.
- **Co-op menu:** a stick that is held while the screen opens moves nothing until it was let go (test140's fix did not work).

## test140 (tested; the two menu points below failed)
- **Launcher does less in Windows:** it no longer writes to the registry (display scaling is set only for the game windows it starts) and no longer watches the keyboard. F2 is a normal shortcut, active only while the keyboard player is away. It now has an icon.
- **Players' windows stay on this PC:** their network sockets no longer listen to other computers.
- **Pause menu:** arrow keys, Enter and Backspace work for the keyboard player.
- **Co-op menu:** a stick still held from the main menu no longer moves the selection away from START GAME when the screen opens.

## test139 (tested: start from Steam, first start, 1-4 players, leaving, layout switch)
- **Start from Steam fixed:** on the Ally, test137 let the normal game start instead of the co-op. The mod waited for a call that the real game never makes at that point.

## test138 (not in the game yet)
- **One normal program instead of scripts:** the launcher is now CrysisCoopLauncher.exe. No PowerShell and no cmd file any more, so virus scanners have less to complain about, and the start is quicker.

## test137 (the start was tried on GitHub with stand-ins for the game, not in the game yet)
- **Drag and drop:** copy the files into the Crysis folder and press PLAY in Steam. No script to run, no setting of Steam is changed, no file of the game is replaced. Hold SHIFT for the normal Crysis.
- **First start:** a progress screen shows which chapter is being built and how far it is.
- **Text at 1440p and 4K:** the skip vote and the waiting message grow with the resolution. Teammate tags are easier to read with four players at 1080p.
- **Virus scans:** every build is scanned with Windows Defender and ClamAV.

## test135 (replaced: its Steam setup is gone)
- **Steam sets itself up:** the first start asks once whether PLAY in Steam should start the co-op, and the mod does the rest. Your own launch options are kept. PlaySplitScreen-Steam.cmd switches it off or on again.

## test134 (not tested yet)
- **Nothing to install:** c1-launcher by ccomrade now comes with the mod, with the author's permission. The first start needs no internet.

## test133 (normal start and side by side tested; Steam start and changing the resolution not tested yet)
- **Steam:** PLAY in Steam can start the split-screen co-op. Set up by hand in this build.
- **Resolution:** the views follow the resolution Windows is set to, also when it changes during the game. Very wide and upright monitors get views in a better shape.
- **Side by side:** subtitles, messages and vehicle panels are made smaller in narrow views, so their sides are not cut off.

## In short: what you asked for on 24 December (test114 to test131)
For Vortex. Tested by script on the ROG Ally with virtual controllers, not by people playing.

**New and working in the game**
- **Drop in:** press START on a free controller while the game runs, and the next player joins.
- **Drop out:** a player leaves from the pause menu, and the others' views grow. START brings them back with their weapons.
- **Pause menu > SPLITSCREEN CO-OP:** the monitor with everyone's view, and a picture of each controller (PAD 1 to PAD 4). Move a picture to another view, by controller or mouse, and that controller plays that player.
- **Main menu:** a big SPLITSCREEN CO-OP button on the right side, for mouse, keyboard and controller. F2 still works.

**The main bugs fixed on the way**
- Empty hands: after a respawn with the pistol, after coming back to Reckoning, and after the capture in Awakening.
- A rare crash in Ascension's opening. The engine's own particle thread caused it, and it is now off. This costs about 1 fps.
- The Esc menu opened on MULTIPLAYER. Now it opens on its first page.
- Subtitles ran through the pause menu.
- Cutscenes that flickered between the split views and full screen: not seen since test130. We could not make it happen on the older build either, so the original cause is not proven.

**Better than before**
- Cutscenes with four players run at 28 to 30 fps, before 20 to 24 (Reckoning's opening on the Ally).
- Larger menu text, and a line that says what moving a controller will do.

**Not proven**
- Real controllers in hand, and a full playthrough by people with real fights.

**Not possible in co-op**
- Picking up and throwing barrels, crates or soldiers. The game switches this off in multiplayer, and our co-op runs as multiplayer.

## In short: test86 to test113
As of test113 (2026-12-23). Tested by script on the ROG Ally with virtual pads, not by people playing.

**New and tested in the game**
- Tap BACK for a pause menu in your own part of the screen: resume, look speed, invert look, teammate tags, leave game. The others play on, and your settings are kept.
- Leave at any time, and join again with BACK + START. Your weapons and ammo come back with you.
- A crashed window comes back by itself after about 30 s. A server that hangs is restarted at the current chapter.
- Dead players come back after 15 s, also when playing alone, and behind the team's vehicle if the team drove on.
- Board together: press X at a teammate's vehicle and you get any free passenger seat. All four boarded the Exodus vehicle by themselves.
- A car stands still while its driver has the pause menu open, and drives on normally afterwards.
- 45 minutes with 4 players in Harbor (fights, downs, cars, menus): no crash and no lost player, and the change into Onslaught worked.
- One player alone can start a game.
- No damage for 3 s after a revive.
- A player who is down gets up when a cutscene starts (checked with a scene started by a test command).
- "Controller disconnected" appears when a pad is lost and goes when it is back (seen in the logs, no screenshot).
- Airstrike painting, the gauss rifle and both Onslaught tanks work.
- The campaign ran from Recovery to "Campaign complete" with 4 players. Test commands completed the objectives, so this shows that the chapters connect, not that every fight was played.

- Your weapons stay with you. CONTINUE on another day, or a restarted server, gives everyone the weapons they brought into the chapter. You start each chapter with a weapon in hand.
- Awakening's capture takes all weapons, as in the original game. A player who picks up no gun afterwards gets Core's standard weapons, and no longer stays unarmed to the end.
- Back in the game after a crash, you return to your seat in the vehicle, or to a free one in the team's other vehicle.
- The gunner of the second Onslaught tank sits in it again. Both gunners can aim and fire.
- Keyboard and mouse: walking, turning, firing, the map, the menu and driving work for player 1, and the pad players get none of it. The key presses came from a test command.
- Every window uses the graphics levels chosen in the menu (4 players: medium textures, to save memory).
- Holding BACK while a cutscene ends opens nothing by accident.
- The game restarts a stopped server more than twice in a long session, and keeps the last five logs of the server and each player.
- Longer runs without a crash or lost player: 4 players for 30 minutes in Paradise and 20 in Recovery, 3 players for 20 minutes in Relic.

**Built, but not proven in the game**
- Several real monitors: the window places are only calculated. The HUD on an upright monitor was checked only as a window of that shape.
- A full playthrough by people, with real fights and driving. The chapter runs used test commands.
- The menus and the game with real controllers in hand.
- Empty hands after bleeding out: seen on test111, not seen again on test112. The cause was never found; a safety check now draws the weapon after 2 seconds.

**Known and left as it is**
- CONTINUE starts at the beginning of the chapter you had reached. Checkpoints last only while the game runs, so stopping halfway through a chapter loses that part.
- A car driven into deep water is dead for good. That is the game's own rule.
- Civilian cars like the one in Harbor have only 2 seats.

## test132
- **Several monitors are switched off for now, as you asked.** The setup screen no longer offers ACROSS MONITORS, and all views share one monitor. The code is still there, so it can come back when it can be tested. Not tested yet.
- A saved setting or an old shortcut that asks for several monitors starts on one monitor instead.
- With three or four players the screen row on the setup screen only says how the screen is split; there is nothing to choose.

## test131
On the Ally with four players: all views came back normally after a scene and after a skipped one. The box for a lost controller appears after the scene and fits (two players stacked). Also passed with two players: a scene cut off by a level change, the setup screen with its help line, the pads page side by side, and LEAVE GAME with one player left.
- Cutscenes run smoother with several players: the windows behind the scene draw the world only about four times a second. Reckoning's opening, four players: 28 to 30 fps, before 20 to 24.
- Menus: larger text once more, and more room between the title and the monitor on the pads page.

## test130
On the Ally with four players: no cutscene flicker in normal play and in Reckoning's opening, also with a join and a pad swap during it (sampled every 40 ms). The flicker was not seen on test130, but it could not be reproduced on test128 either, so its original cause is not proven. The menu changes below were checked with test131.
- Cutscenes: the picture could jump between the full-screen scene and the split views. The windows put themselves in order twice a second, each on its own. Now they agree: the scene covers the monitor when all players there have it, the other windows show nothing until it is over, and the order is left alone while it is right. If one player really plays on, everyone keeps their own view.
- Larger text on the pads page, in the pause panel and in the boxes for a lost controller, being down and the respawn: it was tiny in a quarter of the screen. Text now always fits its box in tall narrow windows (two players side by side).
- While you hold a pad, the pads page says what dropping it does ("PLAYER 4 GETS PAD 2, PLAYER 2 GETS PAD 4").
- LEAVE GAME says so when nobody else is playing and the game would end.
- The pause panel shows LEFT / RIGHT CHANGE on rows with a value, and messages no longer cover its title.
- Setup screen: a line about the selected row, and with three or four players the screen setting has two choices instead of two that look the same.

## test128
On the Ally: Player 2 climbed a ladder in Harbor to the top, got off halfway too, and had the gun back in hand each time. No change to the game itself.
- Test helper: `split_test goto` moves a player to a place, with their view.

## test127
The ladder test command still finds no ladder to stand at. No change to the game itself.
- Test helper: `split_test ladder` looks for ladders the way the game does.

## test126
On the Ally: a thrown grenade, and the gun is back in hand afterwards. The ladder test command found no ladder. No change to the game itself.

## test125
Passed on the Ally: a player with bare fists picks up a gun (Player 2 in Awakening), holds it and fires. No change to the game itself.
- Test helpers: `split_test weapon <player> [class]` puts a gun in front of a player and in view, `split_test grenade <player>`, `split_test ladder <player>`.

## test124
Passed on the Ally with 4 players: fists for everyone after Awakening's capture, with and without skipping the scene, in the windows and on the server; the same after leaving and returning; Reckoning's item swap; the chapters from Awakening to Ascension; the old weapon back after a vehicle and a revive in Harbor. The two safety nets did not have to step in there.
- Awakening after the capture, the rest of the fix: the server took the team's items, but every window kept its old fists, hands and binoculars and refused the new ones, so window and server disagreed about what a player holds. The windows now forget them at the same moment.
- Two safety nets for empty hands at any time: a window swaps a leftover item for the server's new one after 2.5 s, and the server takes up an item itself when a player says they hold something it doesn't know.

## test123
Tested on the Ally: no crash, but after the capture only Player 1 had fists on the server too.
- Awakening after the capture: the whole team stood there with nothing in hand. The level takes all weapons while the scene has them put away and then hands out fists, which nothing selected. Now they are taken a second after the scene. This covers any place where a level swaps items during a scene.

## test122
Passed on the Ally: fists after returning to Reckoning, two swaps at once, the teammate's tag beside the pause menu.
- Somebody who returned to Reckoning after the item swap stood there with nothing in hand, not even fists. The game drops a new item while the old one of its kind is still there, and the old one went a moment later. Such items are now taken after all; this also covers what the others see in a teammate's hands.
- Both safety checks for empty hands fall back to bare fists.
- Test helper: `split_test swap 2 3`.

## test121
Passed on the Ally: a new player joining after the item swap, subtitles and the pause menu, the end of the campaign with START on two controllers, Ascension for 7 minutes with 4 players. Found by reading the code for two things in the same moment; the launcher part was run through with stand-in windows.
- Two players who swap controllers at the same moment no longer undo each other's change: the later one is refused and their page shows how things are now.
- The controller of a player who is just joining can't be given away on the Splitscreen page.
- START to skip the credits no longer opens a new window after the campaign has ended.
- A player who leaves just as the server restarts stays out.
- A window that closes at an awkward moment, or can't be opened again, no longer ends the game for the others.
- The pause menu ignores buttons still held on a controller that has just been moved to it.
- Test helpers: `split_test subtitle on|off`, `split_test input <entity> <node> <port>`, `split_test front 1 2 28`.

## test120
On the Ally: no crash, about 1 fps slower with explosions, LEAVE GAME passed. The items in Reckoning passed with test121 and test122.
- A window could crash during a scene: the engine's own particle thread used an effect that was already gone (seen once, Player 2 in Ascension's opening scene). That thread is now off in split-screen.
- Reckoning and Awakening take or swap everybody's items in the middle of the chapter. Whoever was away or dead then, or joins afterwards, now gets what a teammate has. Before, they could come back with the old items or with nothing.
- LEAVE GAME waits until a level has finished loading.

## test118
Passed on the Ally: Esc menu, no shots while dragging, controller after a mouse drag, B closes the page, chapter chain to the campaign end with players joining on the way. Subtitles with the pause menu open passed with test121.
- Esc in a running game opens the menu on its first page with the SPLITSCREEN CO-OP button. Before, it always opened on MULTIPLAYER.
- Subtitles no longer run through the text of the pause menu. They are back when it closes.
- Test helper: `split_test front 1 2` puts a teammate in view.

## test117
Passed on the Ally: dragging on a page opened with the controller, F2 and Esc, a free controller dragged onto a player, L for the layout, the main menu by keyboard, panels close to rock and leaves.
- Pads page in a running game: the keyboard player can use the mouse and their controller, however the page was opened. Before, the mouse did nothing (and clicked into the game) when the page was opened with the controller.
- Test helper: keys as well as mouse clicks in the menus.

## test116
Passed on the Ally: menu button by D-pad and by mouse, START only joins, dragging controllers in the setup screen, whole panels, switching the layout with Y, drawing sizes after joins. From the test115 round on the Ally: joining 1 to 4 players, also during a scene, a level change, while others are down and while one sits in a vehicle; leaving and returning with weapons; taking over a lost controller; moving controllers on the pads page with a pad; own pistol in hand after a team wipe.
- Panels over the running game (pause menu, pads page, notices) are always whole. Before, a wall or the weapon close to the camera cut pieces out of them.
- Pads page: with two players the hint now says "Y  SWITCH TO SIDE BY SIDE" (L on the keyboard).
- Main menu: D-pad right (or the right arrow key) chooses the SPLITSCREEN CO-OP button, and A or Enter opens it. Before, the menu took the cursor straight back to SINGLE PLAYER.
- Setup screen: START on a controller only joins and never starts the game. The button is now called START GAME and is pressed with A, Enter or the mouse.
- Test helper: clicks and drags with the real mouse in the menus.
- The pads page in the pause menu sits a little lower, clear of the top edge of the view.
- Test log: every window writes its drawing size again whenever it changes ("SETTINGS ... drawn=").

## test115
Passed on the Ally (see test116).
- Players 2 and 4 stood there empty-handed after a team wipe, and whenever a player holding the pistol came back. The start pistol they had drawn was replaced by their own, and the game kept believing the old one was in their hands. Now their own pistol comes up straight away.
- The keyboard keeps working for player 1 when somebody joins during the game: the new window no longer keeps the focus.

## test114
Passed on the Ally with test115 and test116, the mouse with test117. The launcher's part (join, leave, pad moves, layout, crash, server restart) was run with stand-in windows.
- **Drop in:** press START on a controller nobody plays with, at any time in a running game, and the next player joins. The views rearrange once the new window is there. In the setup screen START joins too.
- **Drop out:** when somebody leaves, the others' views grow to fill the screen. START brings them back with their weapons (F2 for a player with only the keyboard).
- **Pause menu > SPLITSCREEN CO-OP:** the monitor with everyone's view and a picture of each controller. Move a controller to another view (A picks up and drops; the keyboard player drags with the mouse) and it plays that player. With two players the layout can be switched as well.
- **Main menu button:** a big SPLITSCREEN CO-OP button on the right. F2 and BACK + START still work. The keyboard player has the same button in the Esc menu.
- The setup screen shows the controller pictures, and they can be dragged with the mouse.
- A player whose controller died can go on with another one: press START on it.
- Short notices tell everyone who joins, leaves or changes controllers.
- Enemy strength follows the number of players who are in.
- Fixed: a new player joining after somebody left could have been given that player's weapons and vehicle seat.

## test113
Passed on the Ally with 4 players: all four came from Awakening without guns and got Core's weapons; a player with a SCAR kept it while the others got the pack; CONTINUE from an empty save gave everyone the pack; from Core to Reckoning nobody started without a gun, and Reckoning starts unarmed as it should. 9 guns lie near Awakening's exit, enough for 4.
- Awakening's capture takes everyone's weapons, as in the original game, and only what they pick up afterwards goes on to Core. A player who brings no gun into a chapter now gets that chapter's standard weapons. Before, they could stay unarmed to the end of the campaign. CONTINUE from an already empty save recovers the same way.

## test112
Passed on the Ally: the weapon is back in hand after bleeding out and after a teammate's revive; Harbor to Onslaught to the next chapter with one `finish`; a chain to the end of the campaign; old logs are kept. The safety check for empty hands was not needed in these runs. A 20-minute session with 4 players in Recovery had no crash, drop or stuck player: 35 to 37 frames per second on average, memory flat.
- A player who bled out and came back stood there empty-handed until they changed weapon (seen in Exodus). Now a check draws the weapon after 2 seconds if the hands are still empty.
- The last five logs of the server and of each player are kept in "Old logs", with the time.
- `split_test finish`: a second one while it runs no longer starts it over (that kept Onslaught from ending in a test), and it begins afresh in each chapter. The "HANDS" line shows the time, scenes and the weapon put away.

## test111
Passed on the Ally: Relic to Harbor with a player in a vehicle at the end, everyone with a weapon in hand; the weapon comes back after leaving a vehicle.
- A player who ended a chapter with the weapon put away (in a vehicle or a scene) starts the next one, or comes back after dying, with that weapon in hand. Before, they stood there empty-handed until they changed weapon.
- `split_test keys` looks at the car before the second F (test only).

## test110
Passed on the Ally: CONTINUE brought both players back with their own weapons, also after the server was killed (back in about 10 seconds); another chapter from the menu gives its standard weapons; weapons carry over from Relic to Harbor to Onslaught. A 30-minute session with 4 players in Paradise (test109) had no crash, drop or stuck player: 48 to 49 frames per second on average, slowest frame 281 ms, no memory growth in the last 15 minutes.
- CONTINUE in a later session gives every player the weapons and ammo they brought into that chapter. Before, they got the chapter's standard weapons. The same after the server was started again.
- The launcher restarts a stopped server again in a long session: only stops within 10 minutes of the last restart count towards the limit of two.
- `split_test keys`: a shorter drive and a turn back, so that the second F reaches the car.

## test109
On the Ally: with keyboard and mouse player 1 walks, turns, fires, opens the map and the menu, drives and gets out of a car. With 4 players and busy pads, player 1 got only keyboard and mouse input, the others only their pad. A 20-minute session with 3 players in Relic (test108) had no crash or drop: 39, 49 and 48 frames per second on average, about 0.2 GB more memory per game window.
- Test command `split_test keys`: presses real keys and moves the mouse in the keyboard player's window (walk, turn, fire, map, vehicle, Esc menu), and every window logs what reached it.

## test108
Passed on the Ally: with 2 players both windows draw 1920x540 in normal play with the same graphics levels; BACK held past a scene's natural end opens neither the map nor the pause panel; 4 players start with four 960x540 windows and medium textures.
- Every player's window uses the graphics levels chosen in the menu. With 2 or 3 players the others could have lower textures than player 1.
- The log says when BACK opens or closes the map, and shows each window's picture size in a scene and in normal play.

## test107
4 players went from Recovery to the end of the campaign (chapters completed by the test command, without real fights or driving): 9 level changes, nobody dropped, no crash.
On the Ally: the gunner's view follows the tank (80 checks after 250 m), both Onslaught gunners aim and fire in the tunnel, and a player whose old seat is taken gets one in the other tank. Player 1's window is not slower as such: over 15 minutes with 4 players it averaged 39 frames per second, the others 37. The earlier difference came from the place and the view. BACK held as a scene ends passed on test108.
- **The gunner of the second tank in Onslaught (3-4 players) sits in the tank again.** On their own screen they were thrown out right after the start: the view stayed in the tunnel and aiming and firing did nothing, while everyone else saw them in the tank. The players now get in only after every window has prepared the tank.
- If a window loses its player's seat in any vehicle, the player is put back in after about 6 s.
- For tests: every 5 s the log of a seated player shows their own vehicle, seat, position and camera next to what the server has ("SEATCHECK").

## test106
Only in test107.
- For tests: `split_test gun <player>` shows whether a vehicle seat's gun can turn and fire, and presses the pad by itself. Reported on test103: the tank gunners in Onslaught seemed unable to aim or fire. The cause is not known yet.

## test104
Not tested yet.
- A player who joins again and whose old vehicle is full, gone or left behind gets a free passenger seat in another vehicle that a teammate sits in, up to 100 m away.
- The log shows when BACK goes down and up on each pad. For tests: `split_test back <player|all> <after> <hold>` holds BACK at an exact moment, and "[SplitTest] SETTINGS" lists each window's graphics and sound settings, to find why player 1's window is slower.

## test103
On the Ally (Onslaught, 4 players): a player who left the tank's gunner seat got it back after the tanks had driven on, and could get out; one who left on foot came in beside the team. Aiming and firing from the seat after joining again is not confirmed yet. BACK held as a scene ends: the map still opened, but no log line shows that the press reached the game during the scene, so it is not decided yet. Frame rate in a 6-minute fight in Harbor with 4 players: 38 to 41 on average, player 1's window 35.
- **A player who left while sitting in a vehicle and joins again gets that seat back**, also if the vehicle has driven on. If the seat is taken, any free passenger seat of the same vehicle. If there is none, they come in beside the team as before.
- For tests: frame rate, entity count and script memory go to the log every 30 s, and the log says why a BACK tap opened nothing.

## test102
On the Ally: a car drives on normally after its driver closed the pause menu (flat ground, 42 m); four players boarded the Exodus vehicle by themselves again; a held BACK opens the map and a tap opens the pause menu, as before. A trigger pressed while A is still down works too. Not proven yet: BACK held as a scene ends, the D-pad held while the menu opens.
- Stability run, 45 minutes, 4 players in Harbor: no crash, no lost player, server memory flat. Each window's memory grew by about 1.5 MB a minute after the first 5 minutes (60-70 MB in all). Nothing in the split-screen code was found that explains it, so it is probably the game itself. The frame rate was not measured.
- Closing the pause menu clears everything the vehicle was told while it stood still, so the driver goes on at once.
- A trigger pressed just before the pause menu closes works at once, instead of only after everything was let go.
- Pause menu: the D-pad or stick held while it opens no longer moves the selection; a held stick must rest for half a second first.
- Holding BACK to skip a scene that ends meanwhile no longer opens the objectives.
- For tests: `split_test speed <player>` and `split_test flat <player>`.
- Boarding a teammate's vehicle needs the view on the vehicle itself, not on the empty space at its corners.

## test99
On the Ally: four players boarded the Exodus vehicle by themselves, look speed works, windows can be placed by hand. A car stands still behind the open menu; driving on afterwards was proven on test102.
- **Boarding together:** aim at a vehicle that has teammates in it, up to about 4 m away, and press X: you get any free passenger seat. Until now the game only offered the seat of the door in front of you, so often one player got in and the others had to wait for the mod. The ENTER VEHICLE prompt stays while a seat is free. Locked seats and the driver's seat are left alone.
- A vehicle no longer drives on while its driver has the pause menu open: it brakes.
- Look speed in the pause menu changes the game's value directly.
- For tests: launcher option `-TestRects` places windows by hand.

## test97
On the Ally: player 1's pad opens the new menu, all players leaving returns the main menu, invert and tags are kept per player, 2 and 4 windows sit right. Look speed stayed at 45 and a car kept driving behind the menu (both changed in test99). Several monitors: only calculated, for 2 landscape monitors plus 1 upright one, 2 to 4 players.
- **Player 1 with a pad and the keyboard gets the pad pause menu too:** tapping BACK opens it, so player 1 can leave with the pad. Esc still opens the original menu, or closes the pad menu.
- Look speed, invert look and teammate tags are saved for each player at every change (`PlayerN\pausemenu.cfg`). D-pad left/right or A changes them. Tags are still off by default, and changing them in the setup screen counts for everyone again.
- Pause menu: one push of the stick moves one row. A stick held for long no longer makes the selection run.
- Several monitors: a monitor to the left of (or above) the main one gets its window. Its negative position was probably read as another switch.
- With more players than monitors, an upright monitor is shared first: two 9:8 views, one above the other. Before, the main monitor was cut into two very flat views.
- One player alone on an upright monitor gets a 9:8 view in the middle with black around it. Over the full height the HUD would run off the sides.
- Upright monitors keep their normal views during cutscenes: a full-height view would show only the middle third of the scene.
- The setup screen's preview shows upright monitors.

## test96
On the Ally: leaving closes only that player's window, they stay out, and BACK + START brings them back with all their items. Invert look is kept after rejoining. Not tested: the last player leaving, driving with a held stick.
- **Leaving from the pause menu no longer crashes.** The game was deleted while it was still updating. The launcher also counts it as "left" now, whatever happens while the window closes.
- A stick that is already pushed when the pause menu opens doesn't move the selection.

## test95
On the Ally (2 players): the pause menu opens, moves, asks before leaving and stops the player's input. LEAVE GAME crashed the window (fixed in test96). Also passed: Assault to its end with 4 players, a crash inside the tunnel frees it, respawn behind a teammate's vehicle, the RT prompt, pad swap in the setup menu. Not tested: whether look speed and invert are kept.
- **New pause menu for pads:** tap BACK and a small panel opens in the player's own part of the screen: resume, look speed, invert look, teammate tags, leave game (asks once more). The others play on. It replaces the original menu on pads, where only hidden buttons could be selected. Look speed and invert are remembered. Keyboard & mouse keeps the original menu.
- **A crash in the wrong place no longer blocks the level:** when a player's game crashed while they stood in a trigger area, that area could stay "occupied" for the rest of the level. It is now freed when the player is gone. Assault, for example, waits for an empty tunnel before the tank opens the gate.
- Test helpers: `finish` plays Assault's ending in the right order, waits up to 5 minutes for a long ending (Reckoning), and `enter` checks at the trigger that it chose the right area.

## test94
Tested on the Ally with 4 players: `finish` alone ends Recovery and Rescue; Assault needed two extra commands (helper's fault); its ending works when the team walks up to Strickland. The whole campaign ran through to "Campaign complete". No change for players.
- **Test helpers:** `split_test finish` now also starts a level whose first objective waits for a player's first step (Recovery), and leaves the level by itself: everyone into the exit area, else the exit's cutscene. New: `split_test enter <trigger>`.

## test93
Not tested yet.
- **Pause menu with a pad:** D-pad and left stick now move the selection and A presses it. Before, A clicked at the position of the hidden mouse cursor, so nothing happened. One entry is always selected, also when a question opens.
- **Safe pause menu:** loading or saving games, loading mods and joining or hosting other games are refused in a split-screen game, because they would end the session for that player. A window's resolution can no longer be changed from the options, because its place on the screen decides it.
- Test helpers: `split_test hit`, `split_test protect` (checks the 3 s protection by itself), pause menu state in each player's log. `PlaySplitScreen.cmd -TestHelpers` alone opens the main menu.

## test92
- **Test helpers:** with `-TestHelpers` no player could connect, because the server ran in developer mode and the player windows did not. The launcher now gives both the same mode. Normal games were never affected. Not tested.
- The readme explains the pause menu on a pad: tap BACK (hold it for the objectives).

## test91
- **No glimpse of the desktop after START:** the menu window now stays ("STARTING...") until the launcher's dark screen is up. On test89 the desktop could show for a few seconds in between. Not tested.

## test90
- **Test helpers for automatic testing**, only with a developer switch (`-TestHelpers`), never in a normal game: finish objectives, start cutscenes, let an enemy attack a player, log hits and the setup menu. No change for players.
- Checked in the code: the protection after a revive does end after 3 seconds. Hits after that can still cost no health, because the suit's armor energy absorbs them. To be confirmed with the new hit log.

## test89
Tested on the Ally: a crashed player comes back with the same weapons and ammo; a blocked port gives the reason and closes cleanly. The rest is not tested in the game yet (launcher logic checked with stand-in programs).
- **Joining again in a running level** (after a crash or after leaving) gives back the weapons and ammo the player had, not the level's opening pack.
- **Respawning while the others drive:** the player comes back behind their vehicle when the team has left the save point more than 50 m behind. Not for aircraft and boats.
- **Down when a cutscene starts or the team is seated in a vehicle:** the player gets up instead of lying on the ground through it.
- **Dead in a vehicle seat:** if the respawn keeps being refused, the player is freed from the seat.
- **From the menu to the game:** a dark screen says what is happening instead of the bare desktop. If the start fails, a message gives the reason and the main menu comes back. When the last player chooses "leave game", the main menu comes back too.
- **After the campaign** the menu offers Contact again instead of Reckoning.
- **Setup menu:** a pad that got another number takes the place of the player whose pad is missing (it became an extra player before). With keyboard & mouse on player 1, the first pad goes to player 2. START warns once when a player's controller is off.

## test88
Tested on the Ally: crash recovery (2 and 4 players, back after about 30 s), closing a window keeps it closed, BACK + START joins again in about 15 s, hung server restarted with both windows, frozen window closed and reopened, a window closed while loading, solo water death with respawn after 15 s. Also tested later (test92): airstrike painting. Also tested: gauss rifle pickup (aim at it), both Onslaught tanks through the bend one after the other. Not tested: quitting through the game menu, the RT prompt, Exodus boarding with 4 players, the 3 s protection.
- **Crashed, killed and frozen windows come back by themselves.** On test87 a killed window counted as "left on purpose". The game now notes when a player really chose to leave; every other ending brings the window back after about 30 seconds (the server keeps the old place that long), up to 3 times. A window that stays frozen is closed and reopened after 5 minutes, or after 30 seconds if that player holds BACK + START. Launcher logic checked with stand-in programs; not tested in the game.
- **A server that hangs** (runs, but lets nobody in) is restarted at the current chapter. Checked with stand-in programs only.
- **Dead players come back by themselves after 15 seconds** if they do not press RT / fire, also when playing alone (a solo player stayed dead after drowning). The prompt counts down. Not tested.
- **Removed: the forced vehicle exit from test87.** Player 4 being stuck in the Onslaught tank was a fault in the test script (it sent player 4 no input), not in the mod. The use button now only leaves a trace in the log.

## test87
Code review round. Everything here is new and not tested in the game yet, unless noted.
- **Coming back into the game:** a player whose window crashes or loses its connection is brought back into the running game by itself (up to 3 times). A player who left on purpose can join again by holding BACK + START on their pad for 2 seconds while the others play on. The launcher logic was run against stand-in programs only.
- **Server crash:** the launcher starts the server again at the chapter the team had reached and reopens every player's window (up to 2 times). Before, the windows stayed on a main menu and blocked the next start.
- **Fixed: 1 player could not start.** The launcher worked out a broken window area for one player. Checked with a script for 1-4 players on 1-3 monitors.
- **Fixed: endless "waiting for the other players"** when a window closed while loading. The game starts without it after 2 minutes.
- Forced vehicle exit after a refused X press. Added for a bug that turned out to be a test script fault; removed in test88.
- **Fixed: teammates getting out of a vehicle one after another** could still land inside each other with 3-4 players.
- **Fixed: after the Exodus ride** the last player to board could be pulled back to the vehicle.
- **Fixed: a failed mission with one player** did not go back to the checkpoint.
- **Airstrike painting (LB, then RT):** the aim no longer has to be exact to the pixel (3 degrees), and works up to 1000 m. The log says why a press did nothing.
- **Controller unplugged or empty:** the player stops instead of running on, and their view says "CONTROLLER DISCONNECTED".
- **Revive:** no damage for 3 seconds after getting up, and the bleed-out timer waits during cutscenes.
- **ACROSS MONITORS** (was ONE PER MONITOR) also works with more players than monitors: the first monitors are shared, top and bottom. Upright monitors are filled last.
- A Turkish waiting text in the English game is now English.

## test86
- **Onslaught, 4 players:** the second tank is reset on the clients too and now drives like the front one (past its old stop). Tested. A resting tank starts again by itself (sleeping physics was not the problem). Not tested by a person: both tanks through the bend with 3-4 players, painting the airstrike, picking up the gauss rifle, multiple monitors.

## test85
- Onslaught second tank (3-4 players): logging only. Server and client now log both tanks' position, heading, speed, physics state every 10 s to find why the second tank stops after about 30 m. Not tested.
- Onslaught second tank: when it is unhidden, it is reset on the driver's own client too (it was reset on the server only). The log also covers the hidden reserve tanks US_tank_close_5/6 (hidden, physics present). Not tested.

## test84
- **Credits shared skip, second try:** in test83 the skipping window quit in the same moment it sent the request, so the request never left. Now it waits 0.8 s first. Server and client log every step (request sent, request received, broadcast). Tested: with 4 players one click ended the credits in all windows within 60 ms and the menu came back.
- **Exodus with 4 players** now plays to the level end (walk into End_trigger). Tested.

## test83
- **Credits:** shared skip did not work in test83 (the other three ran on to the end); fixed in test84.

## test82
- The credits log what ended them. Tested: a click skip works ("ended by click/key after 4.6 s").
- **Exodus ride 4P:** nobody let out early, the LTV drives to the crash site, forced players let out about 23 s after objective 6 appears, nobody put back in; objectives 7, 8, 10 follow. Tested.
- The Exodus level end at the final VTOL trigger does not fire yet (being traced).
- **Exodus ride:** players are let out (and left-out players placed beside the vehicle) only after the vehicle has driven at least 60 m and stood still for 15 s; if it never drives, after 2 minutes. In test81 they were let out 6 s after boarding, before the ride began. Not tested.

## test81
- **Exodus ride:** the let-out fired 6 s after boarding, before the ride began (fixed in test82).
- **Onslaught reserve tank:** after the reset it drives (powered, moved, 7 wheel contacts); the TANKCHECK log works. Tested.
- **Onslaught, 3-4 players:** the second tank is reset once after it is unhidden (and only while empty) so its engine and driving work. Only if it did not move by itself in test80. Not tested.

## test80
- **Ride:** once the team is aboard (or the ride has gone on without some), players who get out at the destination are no longer moved back into the vehicle by the seat fallback. Not tested.

## test79 (build of the queued test78 changes)
- **Exodus ride:** seats the level has not opened yet no longer count as "full" (the ride started with one player in test77 when the other seats were still locked). The 12 s and 45 s steps apply again, and any player left out when the ride starts, however it starts, is placed beside the vehicle once it stops. Not tested.
- **Credits skip for the keyboard player:** a click, Space or Enter skips the credits even when another player's window is the one in front. Not tested.

## test77
- **Exodus 4 players, objective 5:** first run everyone boarded and the LTV drove to its stop; a second run started the ride with one player aboard (locked seats counted as full) and left the others at the start. Fixed in test78.
- **TEAMMATE TAGS menu row:** reads ON from the settings file and keeps the setting after leaving the menu; tags are off by default; 2-player Contact start fine. Tested (the menu's own click-through and the START command line not checked).

- **Exodus ride (4 players), second try:** if teammates cannot board free seats from outside, after 12 s the server moves them in with the staged seat transfer; if that fails too the ride goes on after 45 s with the players who could board, and the players left out are placed beside the vehicle once it stops. Not tested. (test76's locked-seat change did not help: seats 2 and 3 were not locked.)

## test76
- **Exodus ride (4 players):** a seat the level keeps locked no longer holds the team back at "Waiting for every player to board"; the server logs each seat's state while it waits. Not tested.
- **Paradise Lost:** Barnes' fire (his mounted alien gun) can no longer hurt players. Not tested.

## test75
- **New menu setting "TEAMMATE TAGS" (OFF by default)** in the SPLITSCREEN CO-OP screen: off shows no tags or edge markers at all; on shows the small see-through tags and faint edge markers. Saved with the other settings. Not tested.
- **Calmer teammate tags** (Vortex's feedback: too big and flashy). Tags are about half the size, much more see-through, with a thin colour line, a small health bar and no marker square; distance changes in 5 m steps so the numbers don't flicker. Edge plates and the downed plates are smaller and fainter too (downed stays red). Not tested.

## test74
- **Rescue with 4 players to the end of the extraction:** Objective_10 stays completed, killing 4 graveyard grunts completes Objective_11. Tested. (Earlier stall was the test method.) Real weapon kills not tested.
- Rescue graveyard: the server log now counts the NK_Suit grunts (alive/hidden/dead) every 10 s, to see why Objective_11 does not progress in a test. No player-facing change. Not tested.
- Edge plates stay higher while you are in a vehicle, clear of the vehicle damage bar. Not tested.

## test73
- **Rescue:** a finished objective (e.g. the extraction zone) is no longer set back to active by a late dialog end within two minutes. Not tested.
- **Edge plates** keep clear of the bottom corners: ammo counter clear (tested); the vehicle damage bar was still covered (fixed in test74).
- Onslaught/Harbor: Harbor with 4 players completes (airstrike with LB then RT works) and 4 players carry into Onslaught in tanks. Tested.
- **Downed teammate: one label.** The old revive marker (name, seconds, distance) is replaced in split windows by the tag, which now shows "P2  DOWN 15  7m" on a red plate. A downed teammate who is off screen gets a wide red edge plate with the same text. Not tested.

- Server log: when a finished objective becomes active again, the Lua call chain is logged (to find what reverts Rescue's extraction objective). No player-facing change. Not tested.

## test72
- **Teammate edge markers.** When a teammate is off screen (beside, behind, above), a small marker with their colour and P-number sits on the screen edge on their side, so you know where to look. Tested.
- **Downed teammates keep their tag** and show "DOWN" with their bleed-out seconds. Tested (counts down). The edge plate for a downed teammate who is off screen did not show (retry in test73).

## test71 (building)
- No player-facing change. The server log now records every player death (who or what killed them, weapon, damage, position) and the saved checkpoint at a team wipe, to find out why Rescue wiped the 4-player team. Not tested.

## test70
- **Teammate tag health follows damage** (observer saw P2 at 25/100, bar shrank). Tested. Teammate tag work is done.

## test69
- Engine name labels gone, only the new tags show. Tested.
- Tags draw on teammates ahead of you at close range (1.5 m). Teammates beside or behind you have no tag, which is intended. Tested.
- Tag health still did not follow damage (fixed in test70).

## test68
- Hidden/shown reason in the tag log: cutscene case tested. Tag health, close-up tags and the label switch-off did NOT work.

## test67
- Wipe with 4 seated pilots at zero health by script: all 4 revive and re-seat, wipe complete in 16.5 s. Tested.
- Tags hide during cutscenes. Tested. Double label (engine name text) still showed. Tag health did not follow damage (fixed in test68).
- Recovery with 4 players to its end: all carried into Rescue at full health with their items, cutscene fullscreen and back. Tested.

## test66
- **Teammate tags.** Readable now in 4 players: dark plate with player colour, P-number, distance ("P3  134m") and a health bar; tags off screen are skipped. Tested: readable. Colours checked (P1 orange, P2 blue, P3 green, P4 pink, same in every window). Not yet checked: the health bar following damage, tags hiding in cutscenes.
- **Credits** show no respawn prompt when players are dead at the end. Tested in 4P.
- **Pilots killed for real** (aircraft destroyed or lethal hit): the team restart works, all 4 respawn in their aircraft in 5 s. Tested. Setting health to 0 by script only revived one player (script-only case, low priority).

## test64 (and the end of the campaign)
- **Campaign ending.** After the last cutscene of Reckoning the credits roll full screen for everyone, then the windows close and the main menu comes back. A pad A press or a click skips the credits. Tested (A on pads); mouse skip not tested.
- **Menu crash after a split game fixed.** The menu could crash on start because the players' windowed setting was saved in the same profile. The launcher now repairs it. Tested.
- **Not tested yet:** a pilot who dies seated in an aircraft is freed from it so the team restart can finish.

## test61
- **Ascension restart loop fixed.** After a team wipe near the growing sphere the aircraft now restarts outside it, facing away. Tested.

## test60
- **Awakening:** a blur left behind after skipping the prisoner scene clears itself. Tested.

## test59
- Fire (click) closes the objectives map for the keyboard player too while dead. Tested.
- Locked vehicles show no ENTER prompt; guns on hidden vehicles hide with them. Tested.

## test58
- **Cutscenes:** after a scene every player's window comes back (they no longer stay behind the desktop). Tested.
- The black bars at the start of a chapter no longer count as a cutscene, so you can move. Tested.
- **Relic:** the day clock stops at 17:30 instead of running into the night. Tested.

## Earlier builds
- Pad layout for every player: left-stick click sprints, B crouches (hold for prone), LB binoculars, no push-to-talk.
- Fullscreen cutscenes: one view per monitor, then back to split-screen.
- Team fail states: when the whole team must fail (Paradise kill zone, Exodus jeeps), everyone restarts from the last save.
- Join name is "Player", suit state replays to late joiners and respawned players, Harbor and Exodus fixes.
