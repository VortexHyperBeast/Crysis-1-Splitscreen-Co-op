# Troubleshooting

Symptom → likely cause. Follow the link for the mechanism and the rule. When an obvious explanation is a known dead end, the cause column says so ("not X: …"), so contributors skip it.

| Symptom | Likely cause | See |
|---|---|---|
| Headless server hangs at map load with no CPU use; log ends at `AI bootstrap` | A `Coop:*` node lacks a port the original graph connects; hidden "FlowSystem Warning" dialog | [Generator](Generator.md) |
| Client crash in `CryPhysics` right after a level load; stack `CrysisCoop` (`CActor::SetAspectProfile`) → `CryAnimation` ×2 → `CryPhysics`, read of `0xFFFFFFFFFFFFFFFF` | `StandUp` waking an NPC whose living host was destroyed (Ragdoll then Sleep during the load). Not the 4-player load itself: clean transition runs pass. `CoopSleep` guards it | [Players](Players.md) |
| Client crash in `CryPhysics` while loading over a delayed link; physics thread (`CrySystem` → `CryPhysics`) reads `0xFFFFFFFFFFFFFFFF` right after `NPC ragdoll gravity` | Short ragdoll step and stale query cache. Check `FixCryPhysics` at startup. The separate `StandUp` crash has `CryAnimation` in its stack | [CryPhysics evidence](research/cryphysics-delayed-load.md) |
| Another player's vehicle machine gun sounds out of step with its tracers or crackles; their own client sounds right | The fire loop stops before the queued shots (`QueueRemoteShot`) land: `ClStopFire` arrives on time while bunched shots still wait, or a peer stops a weapon it does not own (overheat, friendly check). Shows only with latency; loopback tests pass | [Networking](Networking.md) |
| Crash or corrupted stack at startup | `std::ifstream`/`istringstream` in mod code (allocator mismatch with the engine) | [Architecture](Architecture.md) |
| `build.ps1` fails after the repo or game moved: `CMakeCache.txt directory ... is different`, git `dubious ownership` in `research/repos/*`, or `ZPatch1.pak` not found | Stale `build/x64-Release` (rename it and rebuild); folders owned by an old Windows account (`git config --global --add safe.directory <path>`); `runtime/game/Game` points at the old install (`prepare-runtime.ps1 -SourceGameRoot <new path>`) | [Playbooks](Playbooks.md) |
| Client disconnects a fixed time after joining (`UpdateAspectN`, `EndUpdateObject`, `Malformed packet`) | An entity whose network state differs between peers (placed weapon, server-init-only Lua entity) | [Networking](Networking.md) |
| Two internet players drop mid-game, then cannot join each other (loading stalls) though both join others | CGNAT on both sides (host IP changes per session); check `coop_nat_status` (`cgnat=`) and the `NAT client` log lines. Join from the server list; host from the side with `direct=1` | [Networking](Networking.md) |
| `CryNetwork` crash on connect | Client picked a different game mode than the server; server-only setting not synchronized | [Networking](Networking.md) |
| Client kicked with `eDC_NotDX10Capable` | DX9 client; immersive maps need DX10 | [World](World.md) |
| Objects are not breakable / do not move | Map loaded without `x` (immersive) | [World](World.md) |
| Entity visible on one client only, or stays hidden for late joiners | Hide/UnHide done on the client instead of the server | [Networking](Networking.md) |
| Scene characters in T-pose | Server visibility message applied before the client's lagging cutscene frame | [Cutscenes](Cutscenes.md) |
| Cutscene audio out of sync with visuals | Client cutscene not locked to the server clock (`UpdateSceneClock`) | [Cutscenes](Cutscenes.md) |
| Player falls through a moving elevator/platform | Platform ride not handled (`UpdatePlatformRide`) | [Cutscenes](Cutscenes.md) |
| Post-cutscene trigger fires during a `NO_PLAYER` scene | Player not held (`UpdateSceneHold`/`UpdateSceneFreeze`) | [Cutscenes](Cutscenes.md) |
| Weapon dropped in an exchange vanishes; picking up shoves the player back | Exchange holstered the old weapon before the server's drop; item overlapping a player regained player collision, on the server as well as the client | [Players](Players.md) |
| Using an object does nothing on the mission | `OnUsed` ran client-locally; not routed through `SvUseEntity` | [Networking](Networking.md) |
| Lua entity's `OnUpdate` never runs | Game object undoes `self:Activate(1)`; needs `CoopEntityUpdate` | [Networking](Networking.md) |
| NPC freezes aim, stops walking after 3 s, `AILookAt` never ends | Idle check; NPC not exempted in `GetStats` | [AI](AI.md) |
| Alerted NPC stands and aims (turns, moves its head) but never shoots | Server fire gate holding shots (`CCoopGrunt::CanFire`); not sleep or perception | [AI](AI.md) |
| NPC stuck in an animation state / graph never continues after `AIAnim` | One-shot signal on a server without clips; needs `Coop:AIAnim` | [AI](AI.md) |
| NPCs stuck at doors, slow-motion running | `CoopNavigation` restricting indoor/waypoint steps | [AI](AI.md) |
| Whole level charges the players on alert | Revealed distant soldiers not sleeping (`CCoopAIActivation`, `bAutoDisable`) | [AI](AI.md) |
| Soldiers ignore a player standing far away | Engine's unalerted ~80% `sightRange` rule (expected) | [AI](AI.md) |
| Vehicles route around nothing | Hidden NPC with AI enabled | [AI](AI.md) |
| NPCs silent in combat | Readability not relayed (`CCoopReadability`); some original lines have no sound | [AI](AI.md) |
| Spawned soldiers show the default North Korean model on clients | Template not matched by `CoopSpawnTemplates` | [Networking](Networking.md) |
| Aliens slide, do not turn, Hunter beam fires straight | Alien movement not synchronized (`CCoopAlienT`) | [Aliens](Aliens.md) |
| Troopers snap between places, melee jumps miss | A clip, its event or a jump the headless server lacks (`JumpStartEvent`, `ReceiveJump`, `AlienSignals`); on the server only: a smart-object link done at once (`UpdateNavJump`) | [Aliens](Aliens.md) |
| Client's Trooper loops melee → jump start and snaps back (`ALIEN snap` with speed 0, server clean) | Client graph's Action stuck at `fly`: CTrooper's landing runs only on the server (`jumpland`). Not melee root motion, though the snaps log melee states | [Aliens](Aliens.md) |
| Scout-carried Troopers drop without tumbling | `overrideFlyAction` not synced (`FlyActions`) | [Aliens](Aliens.md) |
| Rockets pass through the Hunter | Server's unanimated collision skeleton; impact relay (`SvRocketImpact`) | [Aliens](Aliens.md) |
| Player never freezes / frost only on one machine | Frost applied on the owner's client instead of the server | [Aliens](Aliens.md) |
| Player reads as dead while downed | Health below ~1.5 on the network | [Players](Players.md) |
| Scripted death only downs the player | Damage not run inside `CCoopRevive::ForceDeath` | [Players](Players.md) |
| Player counted although still waiting at start | Spectator not excluded (`GetSpectatorMode()`) | [Players](Players.md) |
| Vehicle wreck disappears and cannot be reused | `ScheduleEntityRemoval` not suppressed | [Networking](Networking.md) |
| Player stuck in a vehicle after a scripted seat move (cannot move or exit) | Same-frame server `Exit`+`Enter` from a higher to a lower seat index unlinks the client while keeping `eAP_Linked`; use `CCoopRules::TransferPlayerSeat` | [Networking](Networking.md) |
| Bloom, color grading or foliage distance differ on clients | Machine-spec cvars synced from the server's defaults | [Networking](Networking.md) |
| Far trees black after Core or Fleet | Engine sprite bug; `r_VegetationSpritesAlphaBlend 1` | [World](World.md) |
| HUD break effect missing | `BreakHUD` called while the HUD was hidden; use `CCoopRules::BreakHud` | [World](World.md) |
| Frame hitches in menu games | Periodic `CryLogAlways` not gated by `CoopMode::QuietLog()`, or per-tick RMIs | [Networking](Networking.md) |
| One frame every few seconds plus the connection icon for a whole level or while a terminal downloads, also as a solo host; SP runs fine | Server streams flow events every frame (`Coop:ClientRelay` fed by an `EntityPos` on a moving player, a 20 Hz progress timer) and the client logs each one. Count repeated `FLOW client kind=` lines in a non-quiet client log. Not the player's hardware or GOG build | [Generator](Generator.md) |
| Mod file vanished into `Mods\CrysisCoop\Removed` | Not registered in `ModFiles` | [Generator](Generator.md) |
| Server Lua log line missing | `System.Log` instead of `System.LogAlways` | [Playbooks](Playbooks.md) |
| "Unsupported video card!" on Intel Arc | `-dx9`; use `-dx10` | [World](World.md) |
