# Menu, Localization and Packaging

## Co-op screen and lobby

- Multiplayer > LAN Game > Create Game is the co-op screen (`CCoopMenu`, original LAN menu without GameSpy via `PatchMenus.cmake`). The host picks a campaign level instead of a spawn point; unported levels show "COMING SOON" and cannot be created. Levels are added to the `CCoopMenu` table with map and server flags ([Levels](Levels.md)).
- "CREATE GAME" starts a headless server in the background (`-coop_ai -coop_quietlog -coop_lobby … -coop_difficulty …`, log `runtime/game/CoopServer.log`) and connects. "CONNECT" joins via IP.
- Clients see the lobby view of the same screen in the ESC menu; the game begins when every connected player has clicked "READY", one player alone included (`CCoopLobby`).
- Multiplayer > Internet Game lists the hosted games announced to the master list ([Networking](Networking.md)).
- Windows keep running in the background (`GameDll.cpp`: no inactive sleep, sound keeps time), so a backgrounded client does not stall the team. Game windows that lose focus still stop rendering.

## Localization (`CoopText`)

Co-op menu, lobby and client-bound co-op messages appear in the game's language. Strings live in `Code/CoopText.cpp` in the game's 11 languages (language from `GetLanguage()`; `-coop_language <lang>` forces one; English is the fallback).

- The Flash screen reads them from `_root.CoopTexts` via `T(key)`.
- Server messages travel as `@coop_<key>`, resolved by each client.
- **Add every new string in all languages; never hard-code language strings.** `CoopText.cpp`, `CoopMenu.cpp` and `CoopLobby.cpp` compile with `/utf-8`.

## UI and HUD assets

Game files are never committed. `UI/MultiPlayer` holds only the layout JSON and ActionScript; `scripts/build-ui.ps1` rebuilds the Create Game screen inside the game's `MultiPlayer.swf` with JPEXS FFDec (`runtime/tools/ffdec/ffdec-cli.jar`, needs Java on `PATH` or a JRE unpacked into `runtime/tools/jre`). `scripts/build-hud.ps1` builds the downed-player panel (`HUD_CoopDowned.gfx`) from the game's `HUD_Area_Warning.gfx`. Both outputs are listed in `ModFiles`.

## Packaging

`scripts/package.ps1` writes the player zip to `build\x64-Release\dist`:

- `CrysisCoop-<version>.zip`: contains `Mods\CrysisCoop`, `Mod\Dist\README.txt`, and `PlayCrysisCoop.cmd` (`Mod/Dist`). There is no self-updater; players install C1-Launcher separately and start the game with `PlayCrysisCoop.cmd`.
- No Crytek files or generated maps are included; players generate maps locally on first start.
