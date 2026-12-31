# Online co-op steps 2 and 3: check list for ROG-ALLY-1

After step 1 (`online-step1-check.md`; add `-Begin` to the host's command there). One PC has one main menu, so
once the host comes from the menu and the guest from the command line, and once the other way round. Start the menu with
`CrysisCoopLauncher.exe -Menu -TestHelpers`. `Menu.log` shows each page: `[SplitTest] MENU ... online=host|join
page=choice|setup|code|notice split= choice= key= code=`. Mouse test places (`mouse.txt`): `online` on the main menu;
`split`, `host`, `join`, `back` on the choice; `delete`, `paste`, `join`, `back` on the code page.

1. **Main menu.** ONLINE CO-OP lies below SPLITSCREEN CO-OP and covers nothing of the original menu (one screenshot). It opens
   by mouse, and by D-pad right, down, A. Right then A still opens SPLITSCREEN CO-OP; so do F2 and BACK + START.
2. **Choice.** SPLITSCREEN CO-OP starts on YES the first time; left/right, A and a click change it. B and ESC go back.
3. **Host, YES.** HOST shows the setup screen, titled ONLINE CO-OP - HOST, at most 3 players, button HOST GAME. BACK leads to the choice.
4. **Host, NO.** One player with the whole screen, chapter and difficulty can be chosen, PLAYERS stays 1.
5. **Waiting screen.** HOST GAME, chapter 1 (Contact), 2 players: the waiting screen shows a code per network, players 1 and 2
   (one screenshot). Nothing begins for 3 minutes, no player dies or drops out. Then join from the command line:
   `-Join <code> -Players 2 -KeyboardPlayer 0 -Pads 2,3 -TestHelpers -TestData B -TestPads 2,3` (with `-TestRects` as in step 1):
   the host's screen shows players 3 and 4 on ANOTHER PC; the guest's windows wait for the host. START on pad 1: the
   opening begins in all four windows. Also once with ENTER in the keyboard player's window.
6. **Code in the pause menu.** Host, BACK tap: the code stands below the panel, readable, not over the text.
7. **Join from the menu.** Host by command line with `-Host -Begin -TestData A`. Menu: JOIN, setup says THE HOST CHOOSES for chapter and
   difficulty, NEXT, code page. Type the code once with the pad (D-pad + A, X deletes, START joins), once with the keyboard,
   once with Ctrl + V. The game is joined with the chosen players and layout.
8. **Mistakes.** One wrong letter: "typing mistake" on the page, nothing starts. A code of a game that has ended: the menu
   comes back with "No answer from the host", OK leads to the code page with the code still there. Host kills the game
   while the guest plays: same way, "The connection to the host is gone" after about a minute.
9. **Host leaves.** Player 1, LEAVE GAME: the guest's menu comes back and says "The host has ended the game".
10. **Leaving the waiting screen.** Hold B for 1.5 s: that player leaves; player 1 doing so ends it for all.
11. **Separate settings.** Before: note `splitscreen.cfg`, `progress.cfg`, `team.cfg`. After an online game that ended a chapter
    they are unchanged; `online.cfg` and `online-progress.cfg` are there, and the online setup says CONTINUE.
12. **Splitscreen basics** (driver groups setup, session, skips): as with the last splitscreen build. Only 127.0.0.1 in use.

Report once: passed / failed per number, and the key log lines for failures.

## By script: step 1, points 2 to 5 and 12

`scripts\split-drive.ps1 -Crysis <folder> -ViGEm <folder> -Group online` (works with test156; needs 3 free controller places; about 10 minutes).
It starts host and guest itself (player 1 on the keyboard, players 2 to 4 on virtual pads) and checks: own controls, grenade and shots
of player 3, reviving both ways between the "PCs", player 4 in player 1's car, the skip vote of all four, player 4 leaving and coming back, a
complete but wrong code, LEAVE GAME by the host with F2. F2 is only for the player with keyboard and mouse: with `-KeyboardPlayer 0`
it does nothing on purpose, in windows of every size; there BACK opens the pause menu.
