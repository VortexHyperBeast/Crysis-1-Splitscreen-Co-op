# Playbooks

Recipes for recurring changes. Each lists the steps that are easy to miss; the linked document explains why.

## Any change: workflow

1. Start at the [documentation index](README.md) and open the relevant live reference, ADR, or spec. Read [Known Issues](KnownIssues.md) before working on a level.
2. Find the root cause in the layer that owns it (generator, server, client); compare with the original behaviour in `GameData.pak` scripts or `research/repos/c1-mod-sdk` before changing anything.
3. Implement systemically ([Architecture](Architecture.md)). If you catch yourself writing a level-name branch, look for the missing general rule first.
4. Estimate the runtime cost across the campaign for per-frame, per-entity or per-message work ([Networking](Networking.md)).
5. Build (`scripts/build.ps1`). If behaviour changed, verify in game (below) or report the change as unverified.
6. Update the documentation the change affects and run `scripts/check-docs.ps1 -Strict`.
7. Bump the version in `CMakeLists.txt` in the same commit if `Code/` or game-affecting files changed; write the commit message in English.

## In-game verification

Verify only with a local test script in `scripts/` (`<scenario>-test.ps1`). Never by hand or with computer use (screenshots, clicks, keys); menu clicks are unreliable and steal the user's desktop. If no script covers the scenario, write or extend one and commit it with the change; otherwise report the change as unverified. The game takes desktop focus, so **ask the user before running a test script**, and first make sure no other game instance is running (`Get-Process | Where-Object ProcessName -match 'Crysis'`).

A test script:

1. Closes only the game processes it started, then runs `scripts/install.ps1`.
2. Starts the headless server directly with the command line `CoopMenu.cpp` builds for Create Game (map, `-coop_*` switches, `+map "<map> x"`), with a scratch `-root`/`-userpath`/`-logfile`.
3. Starts the client(s) with a command-line connect to `127.0.0.1` and drives the scenario through console commands and cvars, not UI input.
4. Asserts on `CoopServer.log` and the client logs (enable the matching probe, e.g. `-coop_perceptionprobe`), prints pass/fail, and closes its processes.

Report exactly what the script showed. Automated tests cannot listen to audio; note audio as unverified. Sound still leaves traces a probe can count: the playing instances on an entity's sound proxy (`GetSoundByIndex`).

Timing bugs that only internet players see (bunched shots, late stops) do not show on loopback: route the clients through `scripts/network-relay.ps1` (`Start-CoopRelay`, Node.js; delay, jitter, loss), as `scripts/tank-gun-test.ps1` does.

## Replace an original FlowGraph node with `Coop:*`

1. Read the original node (`GameData.pak` `Scripts/FlowNodes`, or the C++ node in the SDK) and list every port used by any campaign graph.
2. Implement the node in `Code/CoopFlow.cpp` with **all** of those ports; a missing port silently stalls the server on load ([Generator](Generator.md)).
3. Add the mapping to `ConvertFlowGraph`'s `Classes` table in `Code/Levels/CoopLevels.cpp` and to the table in [Generator](Generator.md).
4. If clients must show something, send one event and let each client run it; do not stream per-tick samples.
5. The generator stamp changes with the build, so maps regenerate on the next start.

## Add a client-visible effect the server triggers

- One-shot local-player effect in a graph: let the generator move it to `<graph>_ClientFX`, relaying the moment via `Coop:ClientRelay`.
- Inside a cutscene: run it on the client's cutscene clock (`<graph>_ClientScene`), keeping `UpdateSceneClock` in charge ([Cutscenes](Cutscenes.md)).
- Visibility: always on the server through `CCoopVisibility`, never client-only.
- Continuous motion: send the command (`Coop:RotateRelay`), not samples.

## Add a mod file

1. Put hand-written files under `Mod/Game/...`, or generate them in `CoopLevels.cpp`.
2. Register the path in `ModFiles` (`Code/Levels/CoopLevels.cpp`); otherwise startup moves it to `Mods\CrysisCoop\Removed` and `install.ps1`/`package.ps1` fail.
3. For a patched original Lua script, use `ReadScript` + `Replace` so a mismatch fails generation instead of shipping a broken script.

## Make an entity class usable

Route use to the server like the existing patches: `coopUseRequest` → `SvUseEntity` → `CoopCanUse` / top-level `OnUsed` ([Networking](Networking.md)). A client-local `OnUsed` never reaches the mission graph.

## Add scripted lethal damage

Run it inside `CCoopRevive::ForceDeath`, as `Coop:DamageEntered` does, so it kills instead of downing ([Players](Players.md)).

## Add a localized string

Add the key in all 11 languages in `Code/CoopText.cpp`. Use `CoopText` in C++, `T(key)` in Flash, `@coop_<key>` for server-to-client text ([Menu](Menu.md)).

## Add a command-line setting

If only the server receives it, synchronize it to clients (synchronized property or RMI); a mode mismatch crashes `CryNetwork` ([Networking](Networking.md)). Keep synchronized integers within ±2²⁴.

## Add a console variable

Decide whether clients must keep their own value. If yes, mark it `VF_NOT_NET_SYNCED` as `KeepSpecSettingsLocal` and `TerrainSprites.cpp` do; otherwise the server's raw default overwrites it on join.

## Change an SDK source file

Add or extend a `cmake/Patch*.cmake` script that searches exact text and fails with `FATAL_ERROR` when it does not match. Never edit the pinned checkout.

## Diagnose

- Server Lua: `System.Log` does not reach the server log; use `System.LogAlways`.
- Visual differences from SP: `coop_effects <tag>` on both, then compare.
- Keep diagnostic logging out of hot paths, or behind `CoopMode::QuietLog()`.
- Symptom lookup: [Troubleshooting](Troubleshooting.md).
