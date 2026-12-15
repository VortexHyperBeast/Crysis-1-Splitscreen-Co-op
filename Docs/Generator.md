# Map Generator

`Code/Levels/CoopLevels.cpp` builds `Bin64\CrysisCoopLevels.exe`. It creates every co-op map from the player's own licensed Crysis files; no Crytek files or generated maps are committed or shipped.

## Build and regeneration

- The DLL runs it with `--auto` on every start. It returns at once (exit 0) when all maps are up to date and exit 3 after it built them; the DLL then refreshes the level list.
- `Stamp` hashes the generator itself and the sources (`level.pak`, `terraintexture.pak`, `<source>.xml`, and for campaign maps `GameData.pak`, the localized voice pak, `ZPatch1.pak`). Any change regenerates the map.
- The loading screen image and PDA map are copied from the original `<level>.xml`.
- The generator also writes patched copies of original Lua scripts read from `GameData.pak` (`ReadScript` + `Replace`). `Replace` requires the original text to occur exactly once and fails the build otherwise, so an unexpected game version stops generation instead of shipping a broken script.

## Mod file registry (`ModFiles`)

Every file under `Mods\CrysisCoop\Game` (except `Levels`) must be listed in `ModFiles`. On startup the generator moves unlisted files to `Mods\CrysisCoop\Removed`, so stale files from older builds cannot linger; `install.ps1` and `package.ps1` refuse unregistered files, and generating one fails. Register every file you add or generate.

## FlowGraph splitting

The generator keeps mission logic in the server graph and creates `<graph>_Client`, `<graph>_ClientScene`, and `<graph>_ClientFX` copies for presentation. The [placement specification](specs/0001-campaign-flowgraph-placement.md) describes which nodes and edges belong in each copy and when to use a relay.

## Node conversions

`ConvertFlowGraph` swaps nodes that need a local player, a HUD or a sound device for server-side stand-ins implemented in `Code/CoopFlow.cpp`. Its `Classes` table is the source of truth; keep this copy in step with it:

| Original | Co-op |
|---|---|
| `Game:LocalPlayer` | `Coop:FirstPlayer` |
| `Game:PlayerStaging`, `Game:PlayerLink` | `Coop:PlayerStaging`, `Coop:PlayerLink` |
| `Dialog:PlayDialog` | `Coop:PlayDialog` ([Cutscenes](Cutscenes.md)) |
| `HUD:OverlayMsg`, `HUD:HUDControl`, `HUD:InterferenceEffect`, `HUD:ProgressBar` | `Coop:OverlayMsg`, `Coop:HudControl`, `Coop:Interference`, `Coop:ProgressBar` |
| `HUD:AirstrikeControl`, `HUD:RadarControl`, `HUD:RadarJammer` | `Coop:AirstrikeControl`, `Coop:RadarControl`, `Coop:RadarJammer` |
| `Inventory:AddItem`, `Inventory:HasItem` | `Coop:AddItem`, `Coop:HasItem` |
| `Inventory:StorePlayerInventory` | `Coop:StoreInventory` ([Players](Players.md)) |
| `Animations:PlaySequence` | `Coop:PlaySequence` ([Cutscenes](Cutscenes.md)) |
| `Time:TimeOfDay`, `Environment:MoonDirection` | `Coop:TimeOfDay`, `Coop:MoonDirection` ([World](World.md)) |
| `Entity:Material`, `Entity:MaterialParam`, `NanoSuit:FakeMaterial`, `NanoSuit:NanoSuitGet` | `Coop:Material`, `Coop:MaterialParam`, `Coop:NanoMaterial`, `Coop:NanoSuitGet` |
| `Sound:MusicLogicControl` | `Coop:MusicLogic` |
| `System:SaveGame` | `Coop:Checkpoint` ([Players](Players.md)) |
| `CrysisFX:ScreenFader` | `Coop:ScreenFader` |
| `Mission:EndLevelNew` | `Coop:EndLevel` ([Players](Players.md)) |
| `AnimatedCharacter:ColliderMode` | `Coop:ActorColliderMode` |

Targeted rewrites elsewhere in the generator:

- `Inventory:RemoveAllItems` in graphs that do not restore inventory → `Coop:RemoveAllItems` (disarms the team).
- Non-signal-2 `AI:AIAnim` → `Coop:AIAnim` ([AI](AI.md)).
- Trigger-based `Game:DamageActor` on the local player → `Coop:DamageEntered`: the player in the trigger's Lua `Who` field who is still inside takes the damage, inside `CCoopRevive::ForceDeath`.
- An `ActorSensor` `ItemPickedUp` compared with a placed item whose match completes a `MissionObjective` (Reckoning's TAC gun) also feeds `Coop:TeamItem`: every player gets that item ([Players](Players.md)).
- Placed `RotateEntityTo` targets get a `Coop:RotateRelay`, so each client runs the rotation itself ([Networking](Networking.md)).
- `Weapon:FireWeapon` in client cutscene copies → `Coop:SceneFire`, which finds the client-local prop weapon by GUID.
- Cutscene Hide/UnHide events on living actors are withheld from clients (`Coop:Disable`): hiding a living actor crashes clients, so the server disables its AI and clients only stop rendering it.
- A `Sound:Dialog` whose end the server graph waits for becomes `Coop:Dialog`. Keep its voice length in the loose `dialogs.xml` so the mission inside `level.pak` is identical across installed voice packs.
- `Vehicle:VehiclePassenger` and `Vehicle:VehicleSeat` nodes checking or seating the local player → `Coop:TeamPassenger` and `Coop:TeamSeat` (waits for every living player; any player may take the gunner seat). `Input:ActionFilter` (`vehicle_no_seat_change_and_exit`) → `Coop:ActionFilter` (relayed to clients, active only while seated).

**Port rule.** A `Coop:*` replacement must declare every port that is connected in the original graph (original Lua nodes: `GameData.pak` `Scripts/FlowNodes`). A missing port makes FlowSystem discard the graph, and the headless server stalls without CPU use on a hidden "FlowSystem Warning" dialog during map load; the log stops at `AI bootstrap`.

## Entity and script rewrites

- **Pre-placed weapons** move to `items.xml` and are spawned by the server (placed weapons break streaming for joining clients). Weapons attached to another entity are cutscene props: each client spawns them locally with their original GUID and binds them to the parent.
- **Usable entities**: `MakeUsable` classes (`EntityUtils.lua`), `InteractiveEntity` and interaction-key `ProximityTrigger` are patched to route use to the server (`coopUseRequest` → `SvUseEntity`, `CoopCanUse`, top-level `OnUsed`). A new usable class needs the same patch ([Networking](Networking.md)).
- **Server-init-only scripts**: `Mine.lua` and `AdvancedDoor.lua` are patched so clients build the same model and rigid body.
- **Team triggers** (`bCoopTeam`): a player trigger whose `Enter` (also through delays, game tokens, dialogs, beams, an entity node's echoed event or `EnableUsable` → `Used`, or a `MoveEntityTo` door's arrival) closes an `AnimDoor`/`Door`, rotates a static `BasicEntity` door to a `*close*` tagpoint (`RotateEntityTo`: Reckoning's reactor room door), unhides a hidden static wall (`objects/nodraw`, `objects/invisible_box`, a force field, or a solid the same graph moves or beams into place: Reckoning's island cabinet), or starts a sequence (also via a stopped loop's `Done`) that moves a `BasicEntity` platform lying under a `ProximityTrigger`'s box (Reckoning's deck lift and weapons elevator), is flagged. A damaged model merely swapped in is not a wall. A one-shot `ProximityTrigger` then fires once every living player has reached it; an `AreaTrigger` is occupied only while every living player is inside, and left when one leaves. This stops one player from locking teammates out.
- **Spawn points**: the `SpawnPoint` graph, nodes that spawn a start point in levels without an active spawn point, and the `Start` that triggers the intro are fired by `Coop:TeamStart` once everyone has joined.
- **Spec-gated entities (`MinSpec`)**: `MinSpec` is stripped from placed entities in all builders (`BuildBase`, `IntroBuilder`, `CampaignBuilder`) so low/medium-spec clients spawn the same network-bound entities as the server instead of disconnecting with `Failed ReconfigureObject`.
- `HUD:RadarTexture` graphs run on the client and check only the local player.
