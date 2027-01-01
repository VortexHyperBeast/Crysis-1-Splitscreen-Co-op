# Text chat: check list for the test PC

```
powershell -ExecutionPolicy Bypass -File scripts\split-drive.ps1 -Crysis <folder> -ViGEm <folder> -Group chat
```
Needs three free controller places, about 30 minutes. Two launchers on one PC: players 1 (keyboard) and 2 are the host's, 3 (keyboard) and 4 the joining PC's.
Keys go through the game's own input by `PlayerN\chat.txt` (`key y`, `down w`, `wait 500`, `type text`, `scan 1a`, `layout 00000407`), so no window has to be in front.

1. Host and joiner write, with a ~ (test175: it opened the console, so that every later point failed); all four windows have the message, with the right player number. LOOK `chat-typing`, `chat-in-game`, `chat-two-players`: bottom left above the radar, nothing of the HUD covered, name in the player's colour.
2. W is held when the chat opens: the player stands still, the line does not begin with Y, letters that are keys of the game (map, suit, weapons) only type. Afterwards the keys move the player.
3. ESC closes the line only, also when it is held: no menu of the game, nothing sent.
4. At the wheel: W held, chat opened: the car rolls out. Afterwards it drives again. LOOK `chat-driving`: speed and damage of the car not covered.
5. Down: writing works; LOOK `chat-down`: above the box DOWN.
6. In a scene (full screen), and the scene can still be skipped.
7. Keyboards: German, French and Polish with accents, Russian (Latin letter of the same key), US.
8. Untrusted text: 4 of 10 at once, 96 of 300 letters, control characters and $ gone, % only text, the game's own chat in another's name refused.
9. Page CHAT of the pause menu (online games only) by keyboard, mouse and controller: W refused, K taken, corner, opacity; kept in `PlayerN\chat.cfg` and after a new start. LOOK `chat-page`, `chat-page-changed`, `chat-page-controller`: the picture shows the change.
10. Gone about 6 s after the last message, never while typing.
11. The line closes and the keys are back after: another window in front (ALT+TAB), 8 s without the host, restart at the checkpoint, next chapter. The half line is there again within a minute. A window of the same PC that comes to the front for a moment does not close it.
12. Lobby: host writes, the other PC has it and answers; ESC leaves the lobby open. LOOK `lobby-chat-typing`, `lobby-chat`.

Quick basics with it: groups `online`, `controls` (point 8: keys) and `onlinemenu`; `names` for split-screen without online (no row CHAT there).
Not covered: real typing by a person, two real PCs, IME (Chinese, Japanese, Korean: not supported, the game's font has Latin letters only).

Without the game: `g++ -std=c++17 -ICode scripts/chat-test.cpp -o ct && ./ct` (rules, line, places, page), `scripts/online-test.cs` (the lobby's messages between two PCs).
