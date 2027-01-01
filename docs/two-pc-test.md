# Online co-op: the first test with two PCs (about 15 minutes)

<!-- Before sending: put in the newest build that passed on the test handheld; it needs the lobby. -->

Your main PC hosts. Claude plays the other PC on the test handheld. Both must be on in the same home network, without a VPN.

**Before**
1. Download `CrysisSplitScreen-public.zip` from the [test157 release](https://github.com/VortexHyperBeast/Crysis-1-Splitscreen-Co-op/releases/tag/CrysisSplitScreen-0.1.0-test157).
2. Close Crysis. Drag everything from the zip into your Crysis folder (the one with `Bin32` and `Bin64`) and replace the files.
3. Turn on one or two controllers.

**Host**
1. Start Crysis, then choose ONLINE CO-OP, below SPLITSCREEN CO-OP.
2. SPLITSCREEN CO-OP: YES for two players on your PC, NO for you alone. Then HOST, then OPEN LOBBY.
   A lobby opens; choose the chapter there.
3. If Windows asks whether to allow **CrysisCoopLauncher**, tick private networks and allow it. Without that, nobody can join.
   The question can hide behind the game (Alt + Tab). If you see none, that's fine too.
4. The lobby shows a 6-digit code. Write the code in the chat and stay in the lobby.
5. When the list shows a player on ANOTHER PC, choose START GAME.

**Play for about 5 minutes**
- Do both of you see each other move and shoot, without jumping about?
- Ride in the same car, if there is one.
- When a cutscene comes, press B: it ends once everybody has pressed.
- Then leave with LEAVE GAME in the pause menu (BACK on a controller, F2 with the keyboard). Both PCs come back to the lobby.

**Afterwards, tell us**
- What went wrong or felt slow, and whether Windows asked anything.
- If it didn't work: send `Launcher.log` from `Documents\My Games\Crysis SplitScreen`. It contains the PC's address in your home network, so
  send it here only, not on a public page.
