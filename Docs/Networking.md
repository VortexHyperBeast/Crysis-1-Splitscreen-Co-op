# Networking and Server Authority

## Mode detection

Menu clients start without co-op flags and determine the mode from the map the server runs (`CoopMode`). Game rules are instantiated before the map loads; if a client selects a different mode than the server, `CryNetwork` crashes. **Any setting passed on the server's command line only must be synchronized to clients.**

## Visibility (`CCoopVisibility`)

Entity visibility is not part of the network stream; the server is authoritative. It sends every Hide/UnHide change on level-placed (GUID-bearing) entities to clients and gives joining clients the full state. Players, items and `ClientEntities` classes are excluded. **Never hide/unhide an entity only on the client; do it on the server.** Cutscene timing interplay: [Cutscenes](Cutscenes.md). Nothing extra is needed for new levels.

## Use requests and triggers

- Use requests on all classes route to the server: `coopUseRequest` → `SvUseEntity`, which calls the target's `CoopCanUse` and top-level `OnUsed`. A client-local `OnUsed` never reaches the mission FlowGraph. The generator patches `MakeUsable` classes, `InteractiveEntity` and interaction-key `ProximityTrigger`; **any new usable class must take the same path.**
- Level trigger Lua states (`Inactive`/`Empty`/`Occupied`) are mirrored from server to client, running `OnBeginState` on the client during transitions as well. Client-only state (`OccupiedUse`) is overwritten on the next server state change.
- On the server, spectators and dead players do not trigger `ProximityTrigger`/`AreaTrigger`; once revived they enter if still inside. Team triggers: [Generator](Generator.md).

## Console variables

- The engine sends a joining client every console variable not exempted in `Scripts/Network/cvars.txt`, with the server's value; a headless server's values are raw defaults.
- `KeepSpecSettingsLocal` (`CCoopGame`) marks the members of each `sys_spec_*` group `VF_NOT_NET_SYNCED`; otherwise bloom, color grading, foliage view distance and similar break on clients.
- For a visual setting that looks different on the client, first compare a `coop_effects <name>` dump with single player.
- The server's file probe is disabled (`sv_cheatprotection 0` in `CCoopGame::Init`), so clients with different mod builds are not kicked with `Server probe hash mismatch` (`eDC_PunkDetected`, 16).

## Synchronized properties

Integers in synchronized properties are clamped to about ±2²⁴; never use values outside this range as sentinel flags. Network health compresses 0–100 (`hlth`); health below ~1.5 reads as dead on clients.

## Entities that break streaming

Joining clients disconnect at a fixed delay after joining with `UpdateAspectN`, `EndUpdateObject` or `Malformed packet` when an entity's network state differs between peers. Known causes and their fixes:

- Pre-placed weapons: moved to `items.xml` by the generator and spawned by the server; attached weapons are client-local cutscene props ([Generator](Generator.md)).
- Lua entities initialized only in `Server:OnInit`: `Mine.lua` and `AdvancedDoor.lua` are patched so the client builds the same model and rigid body. The server runs the door; its swing does not reach clients through physics, so `CCoopRules` tracks every `AdvancedDoor`'s transform like `Coop:TrackTransform`.
- Hiding living actors via cutscene events crashes clients ([Cutscenes](Cutscenes.md)).

## Runtime-spawned entities

Entities spawned from a level template (`entity:Grunt` `Spawn`, Lua `MakeSpawnable`) reach clients as net objects with only class and name. `CoopSpawnTemplates` finds the template by naming (`SpawnedEntityName`, `<template>_s`, same name) and applies its archetype and tables; otherwise clients show the class default model (North Korean soldier).

## Entity updates

In multiplayer every level entity has a game object, which re-evaluates its update slots each frame and undoes a Lua `self:Activate(1)`; SP scripts relying on it never get `OnUpdate` (Lightning stayed lit). `CoopEntityUpdate` wraps the global `Entity.Activate` and mirrors it to `IGameObject::ForceUpdate` for scripts without `Client`/`Server` tables that are not actors, items or vehicles. **Do not activate such entities from C++ another way.**

## Vehicles

CryAction deletes destroyed vehicle wreckage after a few seconds via `ScheduleEntityRemoval` on all peers. To reset and reuse a vehicle, prevent this in `CCoopRules::ScheduleEntityRemoval`; `ENTITY_FLAG_UNREMOVABLE` does not preserve the network binding. A reset aircraft starts with a cold engine and falls during the ignition delay (`eVME_WarmUpEngine`).

Server-side seat transfers use `CCoopRules::TransferPlayerSeat` (`Exit`, 0.25 s delay, `Enter`) instead of same-frame `Exit`+`Enter`: `CVehicle::NetSerialize` processes seats in ascending index order, so moving a player from a higher seat index to a lower one in one snapshot runs the new seat's enter before the old seat's exit, unlinking the client while keeping `eAP_Linked` physics. Friendly NPC vehicle enters (`CCoopGrunt`, `SETUP_ENTERING_FAST`) call `CCoopRules::VacateSeatForFriendlyAI` to transfer any player blocking their seat to a free passenger seat first.

A remote shooter's rapid-fire loop (`CRapid`) plays from `ClStartFire` to `ClStopFire`, while its shots land through the client's shot queue (`CoopCombat::QueueRemoteShot`). Keep the two together (`PatchCombat.cmake`), or the sound and tracers drift apart:
- A `ClStopFire` that arrives with shots still queued waits for the last one (`CoopCombat::DeferRemoteStop`).
- Only the owner's client stops a player's weapon on its own checks: the friendly-fire check (`CVehicleWeapon::CheckForFriendlyPlayers`) and overheat (`CSingle::UpdateHeat`) run on every peer. The other peers follow the owner's stop.

`scripts/tank-gun-test.ps1` checks both over a delayed, jittery link.

## Bandwidth and frame cost

- Do not stream continuous motion as samples (a reliable RMI per entity per tick). Send the command once and let each client run it, as the original does: `Coop:RotateRelay` for `RotateEntityTo`; `Coop:TrackTransform` only for one-off moves. `RelayRotation` only suppresses rotation samples, not concurrent translation (`UpdateTracked` still sends position changes when `MoveEntityTo` and `RotateEntityTo` run together, as on Reckoning's reactor control rods).
- Every `CryLogAlways` line stalls the frame it lands on. Anything logged periodically or per network message must be skipped under `CoopMode::QuietLog()` (true for menu games); this includes every `ClFlowEvent` line. Test scripts pass `-coop_quietlog` to run with menu-game logging.
- When a change adds per-frame, per-entity or per-message work, estimate its rate across the whole campaign (e.g. a level with dozens of matching entities) before adding it.

## Internet play

`CCoopMaster` announces hosted servers to the master list (configured via `coop_master_host`, empty by default; `/api/servers`) and queries it for clients. `CCoopNat` handles UPnP port mapping, STUN discovery, UDP hole punching and relay fallback; default port 64087.

- A punched client reaches the headless server through two UDP relays: the client's bridge (`ClientBridgeThreadProc`, game connects to `127.0.0.1`) and the host's per-peer socket (`HostNatThreadProc`). Each side locks onto the other's NAT endpoint by the session token.
- CGNAT hosts get a new public IP or port mid-session or between sessions. When game traffic from the host stops for `RepunchSilenceMs`, the bridge refreshes its STUN endpoint, re-posts `/api/nat/punch` with the same token, and moves to whichever endpoint answers with that token (on TURN: new permission and channel). The host re-punches a connected peer on that post or on its own STUN mapping change, and accepts it from a new IP only after that silence.
- Hosts receive incoming punch requests over a persistent WebSocket (`/api/nat/ws`) with `"ping"`/`"pong"` keepalives (every 30 s) so idle servers incur zero polling requests and joins/remaps push immediately even when full. If the WebSocket cannot connect (e.g. local mock master, proxy or older OS), `HostControlThreadProc` falls back to `/api/nat/pending` polling with master-controlled `poll_ms` (`HostPollIntervalMs` 2 s for 60 s after a punch, `HostPollMaxHintMs` 6 s when idle, `HostPollFullIntervalMs` 15 s when full; legacy hosts stay at 3 s idle). `/api/nat/punch` returns `host_poll_ms` (0 when pushed over WebSocket) so `ClientBridgeThreadProc` delays TURN fallback and timeouts by `host_poll_ms` + margin. `CCoopMaster` sends keepalive announces every 55 s (130 s server TTL) and immediately on player count, max players or map change.
- CONNECT by IP to a public address (`ConnectToAddress`, console `coop_nat_connect`) fetches a fresh master list and matches the master-seen IP or the STUN IP, port optional. An unlisted address is a plain `connect`, without NAT traversal.
- `scripts/nat-test.ps1` covers join and host remap on one machine: a mock master on `127.0.0.1` hands out the host's NAT socket on loopback (routers rarely hairpin UDP to their own public IP), and `-coop_natremaptest <s>` moves that socket. TURN is not covered.
- `CryLogAlways` from a worker thread does not reach the client game's log (the headless server's does). NAT threads log through `NatLog`, which queues the line for `CCoopNat::Update`.
