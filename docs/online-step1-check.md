# Online co-op step 1: check list for test154 on ROG-ALLY-1

(From test155 on add `-Begin` to the host's command: the game waits for the host's START there.)

Two launchers on one PC play the parts of two PCs. A = host, B = guest. Four windows, so take it like a 4P test.
Zip: `CrysisSplitScreen-public.zip` of pre-release `CrysisSplitScreen-0.1.0-test154`,
sha256 `3c0c3e2e7e21b065390cfbb979d8509fd51197ee74c20656498adf7c23cf3ec9`. It is not a release candidate: put the
splitscreen build back afterwards (copy its zip over it). Four virtual pads; the built-in pad may stay place 1 (index 0).

```powershell
$env:SPLIT_NOPAUSE = '1'    # errors go to Launcher.log, no message box
$l = 'C:\Program Files (x86)\Steam\steamapps\common\Crysis\Mods\CrysisCoop\Bin64\CrysisCoopLauncher.exe'
$g = Join-Path ([Environment]::GetFolderPath('MyDocuments')) 'My Games'
Remove-Item "$g\Crysis SplitScreen A\online.txt" -ErrorAction SilentlyContinue
$a = Start-Process $l -PassThru -ArgumentList '-Host -Players 2 -Chapter 2 -KeyboardPlayer 0 -Pads 0,1 -TestHelpers -TestData A -TestPads 0,1 -TestRects 1=0,0,960,540;2=960,0,960,540'
# wait until online.txt is there, then:
$code = (Get-Content "$g\Crysis SplitScreen A\online.txt" -TotalCount 1).Split(' ')[0]
$b = Start-Process $l -PassThru -ArgumentList "-Join $code -Players 2 -KeyboardPlayer 0 -Pads 2,3 -TestHelpers -TestData B -TestPads 2,3 -TestRects 1=0,540,960,540;2=960,540,960,540"
```

Logs: `Crysis SplitScreen A\Launcher.log`, `A\Server\CoopServer.log`, `A\Player1..2\PlayerN.log`; guest `B\Launcher.log`,
`B\Player1\Player3.log`, `B\Player2\Player4.log`. Server commands: `A\Server\commands.txt`.

1. **Join.** Expected: A says "hosting at ... Code ...", "player 3 joins", "player 4 joins"; B says "In the game as player 3, 4".
   All four windows show the chapter; `split_test status` lists Player1 to Player4. One small screenshot. Note any Windows
   Firewall question: which program, which buttons. If one comes, leave it unanswered, take a picture and go on
   (this test does not need it: the PC talks to its own address).
2. **Play.** Each of the four pads moves only its own player, and each player is seen moving in another window (positions in
   `status`). Player 3 shoots an enemy; `down 3`, then player 1 revives them with X; `down 1`, player 4 revives.
3. **Vehicle.** `ride 1`, then player 4 gets in on their own pad; drive about 100 m. Player 4 stays in, no pulling back.
4. **Scene.** `split_test scenes`, start one that can be skipped. The skip line asks for all four (x/4); it is skipped only
   after the fourth vote. (The full-screen pictures of A and B cover each other here; that is only this test.)
5. **Leave and come back.** Player 4: BACK tap, LEAVE GAME. A says "player 4 left". START on pad 4: B gives player 4 again,
   with their weapons.
6. **Full.** With all four in, start a third launcher with `-Join $code -Players 1 -TestData C -TestPads x`: exit code 1 and
   "The game is full" in `C\Launcher.log`. The others play on.
7. **Wrong code.** The same with one letter of the code changed: "typing mistake" at once, exit code 1.
8. **Next chapter.** `finish`: all four arrive in the next chapter with their weapons.
9. **Lost window.** Kill player 3's process: B brings them back after about 30 s, others play on.
10. **Host's server lost.** Kill `CrysisHeadlessServer.exe`: A starts it again, and players 3 and 4 come back by themselves.
11. **Ten minutes** of moving around with all four. Expected: no "dropped out", no "no answer". Note the frame rates
    ("FRAMES" lines) beside those of a normal 4P game.
12. **Host quits.** Player 1: LEAVE GAME. A and B both end, B says "The host has ended the game", no process is left.
13. **Splitscreen as before.** `CrysisCoopLauncher.exe -Players 2 -Chapter 2`: starts and plays, no `online.txt`, and
    `Get-NetUDPEndpoint` shows only 127.0.0.1 for CrysisHeadlessServer, CrysisSplitScreen and CrysisCoopLauncher.

Report once: passed / failed per number, and the key log lines for failures.
