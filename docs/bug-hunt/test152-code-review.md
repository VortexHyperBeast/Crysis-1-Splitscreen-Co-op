# Bug hunt by reading the code (commit 936f503, test152)

Nothing was built or run. "Sure" = the code does this; how often players meet it is a separate question.
Files: L = Code/Launcher/Launcher.cs, S = Code/SplitScreen.cpp, M = Code/SplitMenu.cpp.
The original game's menu source (SDK) and the CrysisCoop base were not reviewed.

1. **A window that hangs while closing is never cleared up**
   - Player sees: after LEAVE GAME, a crash or losing the server, an empty part of the screen that START cannot fill again. If it is player 1, the game never ends for the others. The next start says "already running", with nothing on screen to close.
   - Where: L:675 `IsFrozen` (once the window is destroyed, IsHungAppWindow says "not hung", so the 5-minute limit never starts); S:1092 `quit` has no time limit, only WM_CLOSE has one (`CloseForSure`).
   - Sure: the gap yes; whether Crysis ever hangs on exit is not known.
   - Fix: start `CloseForSure` before the `quit` in UpdateLeave too. In LookAfter, kill a process whose left.txt or rejoin.txt is older than 15 s.
   - Test: test command that sleeps forever in Shutdown; LEAVE GAME as player 2, then START; again as player 1.

2. **Player 1's pad dies: no notice, and a new pad becomes an extra player**
   - Player sees: with the default setting (keyboard = player 1) but playing on a pad: no "CONTROLLER DISCONNECTED". START on another pad, or the same one under a new number, opens a new view instead of giving player 1 their pad back.
   - Where: L:704 (`player == m_keyboard` is skipped); S:1406 `PadLost` (`g_kbm` returns false).
   - Sure: yes.
   - Fix: let the keyboard player's pad be taken over too, but only if it was on earlier in this session (`SecondsOff` between 2 and 1e6), so that a remembered pad that was never on doesn't cost player 1 their view. Same rule for the notice.
   - Test: 2 players, keyboard = player 1, unplug virtual pad 1, press START on pad 3. Expected: "takes over player 1", still 2 views. Then the same with pad 1 never on: pad 3 joins as a new player.

3. **The game disappears to the desktop without a word**
   - Player sees: all windows close and Steam says the game is over. Happens when the server stops a third time (within 10 minutes of the last restart), when the last player's window crashed 4 times, or when the main menu crashes while starting.
   - Where: L:842 (returns false, nothing shown, `m_toMenu` stays false), L:923 with nobody left, L:316 (menu exit code not looked at).
   - Sure: yes; rare.
   - Fix: throw a `Problem` with a plain text and the log's name in these three cases; from the menu it then goes back to the menu by itself.
   - Test: kill CrysisHeadlessServer.exe three times in a row.

4. **START GAME fails because of the network port**
   - Player sees: "UDP port 64087 is in use", or "The server was not ready in 4 minutes", until the PC restarts.
   - Where: L:732, fixed port. 64087 is in the range Windows gives out to any program (49152-65535), and Hyper-V, WSL or Docker can reserve blocks there. A reserved port is not in the list that is checked.
   - Sure: yes by design; seldom on a plain gaming PC, more likely with WSL/Docker.
   - Fix: try to bind 127.0.0.1:port; if that fails, take the next from a short list below 49152. `m_port` already goes to server and windows. Do it again in RecoverServer.
   - Test: hold UDP 64087 with a small script, then START GAME.

5. **Blank view after a cutscene: a likely trigger is still there**
   - Player sees: the view stays behind other windows after a scene (test147, main PC).
   - Where: S:657-660 and the same `g_behind` in the last SetWindowPos of `ApplyWindow`. A hidden window is placed right behind the covering one. If that one loses "topmost" between the check and the call (its size is changing then), Windows takes it from the hidden one too.
   - Sure: that Windows does this, yes; that it was the owner's case, a guess. test148 repairs it afterwards, this removes the cause.
   - Fix: hidden windows already show nothing (`ShowNothing`), so never place them behind `g_behind`: leave their order alone while hidden.
   - Test: 20 scenes with 2 players at 2560x1440; the log must have no "Window was not on top".

6. **The repair for 5 can disturb the keyboard player**
   - Player sees: keyboard and mouse cut out twice a second, for as long as Windows refuses the place on top.
   - Where: S:597-611 `ForceTopmost` takes the focus and taps Alt on every try, without limit (`s_tries` only limits the log); S:1257 takes the focus back each time.
   - Sure: medium; only when Windows keeps refusing.
   - Fix: at most 3 tries per scene with focus and Alt, then only plain SetWindowPos.
   - Test: test switch that makes `onTop` false; the keyboard player must be able to walk on.

7. **START a moment before BACK still reaches the main menu**
   - Player sees: opening the co-op screen with START + BACK may also press what is selected behind it.
   - Where: M:1010 `PadOpensScreen` keeps START back only if BACK is already down.
   - Sure: that START gets through, yes; what it does on the first page is unknown (it said yes to the quit question).
   - Fix: keep START from the main menu's first page always, except while its quit question is open; A does the same job.
   - Test: driver group `quit` with START 50 ms before BACK, once on every main menu button.

8. **If the launcher is killed, the game goes on without it**
   - Player sees: joining, pad swaps and crash recovery stop working. After the windows are closed, the hidden server keeps running and Steam still shows "running".
   - Where: S:828 `UpdateTeam` never checks whether the launcher (`g_session`) lives; L `RunMenu` waits for the server to end.
   - Sure: high for the server staying (no check found in our layer); rare.
   - Fix: the server quits when the process `g_session` is gone; the windows show a notice.
   - Test: end the second CrysisCoopLauncher.exe in Task Manager during a game.

9. **Documents folder not writable: wrong message**
   - Player sees: a Windows error, then "could not start, so the normal Crysis starts now", pointing to a log that doesn't exist. Possible with Windows' "Controlled folder access" or a missing OneDrive folder.
   - Where: L:148, CreateDirectory is outside the try.
   - Sure: yes; rare.
   - Fix: move it into the try, with a text that names the folder and that Windows setting.
   - Test: deny writing to "My Games" for the test user.

10. **One locked settings file stops the whole start**
   - Player sees: "Split-screen co-op could not start" now and then, when player 1 isn't the keyboard player.
   - Where: L:630 `MenuGraphics` reads player 1's game.cfg without protection while that window may be writing it.
   - Sure: low.
   - Fix: catch the IOException and go on without those levels.
   - Test: lock Player1\game.cfg with a script, START GAME with keyboard = nobody.

Checked, no bug found: pause menu and pads page (held buttons, closing, swapping the pad while open), stale pad requests, skip vote with pads off, credits skip, player 1 leaving, server restart with players who left. Steam offline or signed out: our launcher never asks Steam anything; only Steam's own PLAY can fail there (not run). Odd resolutions: the views cover the whole screen without gaps (by calculation).
