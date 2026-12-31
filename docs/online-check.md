# Online co-op: check list for ROG-ALLY-1

By script (3 free controller places; the script is newer than the build only if the coordinator says so):

```
powershell -ExecutionPolicy Bypass -File scripts\split-drive.ps1 -Crysis <folder> -ViGEm <folder> -Group onlinemenu,online,setup,session,skips
```

1. **onlinemenu** (about 25 minutes; the menu by pad, a second launcher plays the other PC):
   menu 1 opening by D-pad and A, YES/NO, at most 3 players here, B back; menu 2 HOST in Contact with 2 players: the code is
   visible (test156: black) and nothing begins in 3 minutes; menu 3 the same with pad 2 off: 1 player and still the waiting screen;
   menu 4 NO does not change the setup of YES; menu 5 a guest joins, START begins with 3, next chapter, LEAVE GAME, CONTINUE online
   in Recovery; menu 6 the 6 digits by pad, the search finds the host, the host is killed: message in the menu;
   menu 7 a code that nobody has, then HOST'S ADDRESS typed by pad; menu 8 splitscreen's own settings unchanged.
2. **online** (about 10 minutes): four players from two launchers: own controls, grenade, shots, reviving both ways, shared car, scene,
   LEAVE GAME of player 4 and coming back (test156: failed; "[SplitTest] PAUSE short press" in Player4.log = the new code
   caught a press between two frames), wrong code, LEAVE GAME by the host.
3. **setup, session, skips**: splitscreen as before.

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
