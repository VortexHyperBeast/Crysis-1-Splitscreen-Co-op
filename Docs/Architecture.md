# Architecture

## Process model

A co-op game is a Crysis multiplayer session in which the campaign runs on a dedicated server:

| Process | Binary | Runs |
|---|---|---|
| Server | `CrysisHeadlessServer.exe -mod CrysisCoop` (from C1-Launcher) | Level FlowGraphs, AI, physics authority, objectives, checkpoints, cutscene timeline (no rendering, no sound, no character animations, no MovieSystem) |
| Client (×2+) | `Bin64\Crysis.exe -mod CrysisCoop -dx10` | Rendering, sound, animations, HUD, local cutscene playback, `ClientOnly` graph copies |
| Generator | `Mods\CrysisCoop\Bin64\CrysisCoopLevels.exe` | Builds the co-op maps from the player's own game files; run by the DLL at every start (`--auto`) |

From the menu, the host's client starts the headless server in the background and connects to it (`CCoopMenu`); other clients join by IP. All peers load the same `CrysisCoop` DLL (`CCoopGame`, a `CGame` subclass) and pick their behaviour from the map the server runs (`CoopMode`).

## Authority split

Only the server runs campaign FlowGraphs, AI and mission logic. Clients run generated presentation-only graph copies and receive server decisions through flow events, RMIs and synchronized properties. See [ADR-0001](adr/0001-authoritative-headless-campaign.md) for the rationale and [AI](AI.md) and [Cutscenes](Cutscenes.md) for systems that need a headless counterpart.

## Code map

`Code/` (mod DLL unless noted). Large files are split by responsibility inside; search for the class or function named here.

| File | Responsibility |
|---|---|
| `GameDll.cpp` | DLL entry; keeps background windows running (no inactive sleep, sound keeps time) and patches CryPhysics 1.2.1 (`FixCryPhysics`) |
| `CoopGame.*` | `CCoopGame`: init, difficulty config, cvar sync policy (`KeepSpecSettingsLocal`), `sv_cheatprotection 0`, runs the generator, performance counters |
| `CoopMode.*` | Launch flags and per-map feature switches (`CoopMode::SetLevel`, `QuietLog`) |
| `CoopRules.*` | `CCoopRules` (game rules): spawning, start hold, scene clock/freeze/hold, platform ride, time of day, HUD break, level end, entity removal, most RMIs |
| `CoopFlow.cpp` | All `Coop:*` flow nodes that replace original local-player/HUD nodes, and their client halves |
| `CoopIntro.*` | Island opening (airdrop/freefall) under one server timeline; cutscene camera transfer (`UpdateCamera`) |
| `CoopSceneSounds.*` | Stops/releases sounds started by cutscene entity events |
| `CoopVisibility.*` | Server-authoritative Hide/UnHide state, cutscene event application (`CCoopSceneEvents`) |
| `CoopPlayer.*` | `CCoopPlayer`: remote player perception, downed pose, aspect profiles |
| `CoopRevive.*` | Downed state, revive, bleed-out, forced deaths |
| `CoopSleep.*` | Fall-and-play wake-up guard: skips `StandUp` when its living host may be gone (patched into `CActor::SetAspectProfile`) |
| `CoopCombat.*` | Player damage through the SP path, frost, rocket impact relay, auto-aim hostility |
| `CoopGrunt.*` | `CCoopGrunt` (Grunt, Civilian): server movement snapshots, animated actions, vehicle transitions, idle-check exemption |
| `CoopAIActivation.*` | Distance/sightline/stimulus AI sleep replacing SP's visibility rule |
| `CoopNavigation.*` | Server-side infantry movement limits (navigation validity, water) |
| `CoopReadability.*` | AI readability sounds relayed from the headless server |
| `CoopRadar.*` | Radar/threat data the client cannot compute without AI |
| `CoopSpawnTemplates.*` | Applies template archetypes to runtime-spawned entities on clients |
| `CoopEntityUpdate.*` | Mirrors Lua `Entity.Activate` to `IGameObject::ForceUpdate` |
| `CoopAliens.*` | Alien hit/death/sound relay, movement sync (`CCoopAlienT`) |
| `CoopWarrior.*`, `CoopWarriorMap.h` | RECKONING Warrior mirroring and part-id mapping |
| `CoopVTOL.*` | ASCENSION per-player VTOL fleet (late join, revive) |
| `CoopObjectives.*` | Server-owned objectives rendered by the original HUD |
| `CoopMenu.*`, `CoopLobby.*` | Create Game / Connect screen, headless server launch, ready lobby |
| `CoopText.*` | Localized co-op strings (11 languages) |
| `CoopLanguage.h` | Shared `Game\Localized` archive/language resolver for Generator |
| `CoopMaster.*`, `CoopNat.*` | Optional internet server list (`coop_master_host`, `/api/servers`), UPnP/STUN/hole-punch/relay connect |
| `TerrainSprites.*` | Black far-vegetation workaround |
| `IslandMoon.h` | Moon direction node using the original engine conversion |
| `AIProbe.*` | AI bootstrap used in production (`InitSmartObjects`, `SetupVehicleTransitions`, `SinglePlayer:EquipActor`); its diagnostic part runs only with `-coop_aiprobe` |
| `EffectsProbe.*` | `coop_effects <tag>` diagnostic dump to compare co-op with SP |
| `CombatProbe.cpp`, `NavigationProbe.cpp`, `VehicleProbe.cpp`, `TacProbe.cpp`, `NetworkProbe.*` | Diagnostic fixtures, inactive unless an explicit `-coop_*probe` flag is passed |
| `Levels/CoopLevels.cpp` | Generator executable (see [Generator](Generator.md)) |

Other source:

- `cmake/Patch*.cmake`: patch pinned SDK sources (`crysis_sdk_SOURCE_DIR/Code/Mod/*.cpp`) into generated translation units at configure time without touching the checkout. Each patch searches exact text and fails the configure with `FATAL_ERROR` if the SDK no longer matches.

| Patch | SDK change |
|---|---|
| `PatchActor.cmake` | Deselect items before the network inventory clear (revive fists) |
| `PatchAliens.cmake` | Trooper landing notification stays on the server |
| `PatchCombat.cmake` | SP weapon safety, server-side frost for NPC/turret beams, TAC lock part ids |
| `PatchGruntFactory.cmake` | Registers `Grunt` as the mod actor |
| `PatchGunTurret.cmake` | Turret properties read on every update |
| `PatchLam.cmake` | Every flashlight lights the world |
| `PatchMenus.cmake` | Original LAN menu without GameSpy; co-op hosting from it |
| `PatchNanoSuit.cmake` | Nano suit adaptations for co-op |
| `PatchNavigation.cmake` | Validates final NPC velocity before AnimatedCharacter submits it |
| `PatchObjectives.cmake` | Campaign HUD objective entry points |
| `PatchShotValidator.cmake` | Shot validator adaptations for co-op |
| `PatchTornado.cmake` | Tornado clients follow the server transform |
- `Mod/Game/`: hand-written overrides shipped as mod files (`FollowerNPCIdle.lua`, `AreaTrigger.lua`). Patched copies of original Lua scripts are produced by the generator instead. Both kinds must be listed in `ModFiles`.
- `Mod/Dist/`: files added to the player zip (`README.txt`, `PlayCrysisCoop.cmd` for the Nexus package). `Mod/info.xml.in`: mod manifest template.
- `UI/MultiPlayer/`: co-op screen layout and ActionScript, compiled into the game's `MultiPlayer.swf` by `scripts/build-ui.ps1`.
- `research/sources.json`: pinned reference repositories (`Crysis-Co-op`, `c1-mod-sdk`, `c1-launcher`, `rea`) checked out under `research/repos/` for reading; original game scripts are read from `GameData.pak`/`ZPatch1.pak` (`ZPatch1.pak` overrides `GameData.pak`).

## Glossary

- **Peer**: the server or any client.
- **Headless server**: `CrysisHeadlessServer.exe`; see the capability list above.
- **Level-placed entity**: an entity from the map with a GUID; the unit of server-authoritative visibility.
- **Immersive mode**: maps loaded as `map <map> x`; required for physics and destruction ([World](World.md)).
- **Client copies of graphs**: `ClientOnly` FlowGraph copies made by the generator: `<graph>_Client` (cutscene visuals), `<graph>_ClientScene` (cutscene-triggered client entities), `<graph>_ClientFX` (local-player effects) ([Generator](Generator.md)).
- **Start hold**: the spectator phase in which the server waits for every player to finish loading ([Players](Players.md)).
- **SP path**: the single-player code path the mod forces in co-op (`bMultiplayer=false` branches, SP scripts).
