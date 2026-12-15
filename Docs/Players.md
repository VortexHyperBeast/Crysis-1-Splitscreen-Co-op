# Players: Life Cycle, Damage and Progress

## Start hold

At level start (except the intro), the server holds every connected player, including the host, in fixed-camera spectator mode and spawns them together once all have finished loading (`CCoopRules::UpdateStartHold`, max 180 s). During the hold the player actor exists but is a spectator: **any new system that counts players must also check `GetSpectatorMode()`.** Spawning the whole team at once can disturb setups scripted for sequential spawns (ASCENSION VTOLs exceeded the altitude ceiling).

The level's team start (`SpawnPoint` graph, start-point spawning nodes, the `Start` that triggers the intro) is fired by `Coop:TeamStart` once everyone has joined.

## Damage and difficulty

- Difficulty is loaded on the server from the original `diff_*.cfg` (`-coop_difficulty 1..4`, default Normal). The menu passes the host profile's campaign choice (`Singleplayer.LastSelectedDifficulty`).
- Player damage takes the SP path (`CoopCombat.cpp`, Lua `ProcessActorDamage`): AI hits use `ProcessBalancedDamage` (which runs only when `bMultiplayer=false`) and the SP armor formula.
- Network health compresses 0–100 (`hlth`), so player health cannot be 200; damage scales by `100/g_playerHealthValue`.
- Freezing: [Aliens](Aliens.md).

## Revive (`CCoopRevive`)

A lethal hit through Lua `ProcessActorDamage` downs the player while a teammate still stands:

- health 5 (network health below ~1.5 reads as dead on clients); no movement or items; unseen by AI (cloak scale); further damage absorbed;
- a living ragdoll on every peer: the networked `eAP_Sleep` physics profile, as in fall-and-play. Returning to `eAP_Alive` plays the stand-up on revive. The headless server has no stand-up animation, so `CCoopPlayer::SetAspectProfile` stands it upright with living physics at once; otherwise the server keeps its own sliding ragdoll's position for that player.
- A player killed while asleep is woken before the death ragdoll; otherwise the skeleton stays in fall-and-play through the respawn and others see them bent over.
- `CSkeletonPose::StandUp` revives the raw-pointer living entity the skeleton fell from. A peer can reach `eAP_Sleep` without it (a loading client applying `eAP_Ragdoll` then `eAP_Sleep`) or rebuild the body while asleep; StandUp then reads freed memory in CryPhysics. The patched `CActor::SetAspectProfile` checks this through `CoopSleep` and wakes such an actor (player or NPC) like a revive from a ragdoll. `scripts/transition-test.ps1` runs this order on every level.

A teammate holding the use key beside them revives them. After the bleed time they die through `KillPlayer` and respawn at the checkpoint. Once nobody stands, the downed die and the team wipe follows. Seats, scene links and water kill outright. **Scripted damage meant to kill (`Coop:DamageEntered`) runs inside `CCoopRevive::ForceDeath`; any new one must too.**

## Checkpoints

The generator turns every `System:SaveGame` into `Coop:Checkpoint` (Island: `SavePoints` graph, zones Save01–Save11). On save, the server stores the position of the player who last entered a trigger or used an entity (`coopLastEnter`, set by `AreaTrigger` and `ProximityTrigger` entries and uses) and the inventory of each living player. A position on a kinematic platform (`PE_STATIC` ground collider with an entity: Reckoning's Bravo Mag elevator) is stored relative to it (`SavedPosition`), since nothing rolls the platform back. On a single death and on a team wipe, players respawn there with that inventory. A campaign level never calls `Restart()` (which would replay the intro): the world stays as it is; there is no full state rollback. So the ground at a save can be gone by the respawn (Reckoning's Warrior blows the deck apart under its mid-fight save, leaving a burning pit): `CCoopRules::PlaceSpawn` takes only a spot with a floor under it, within 4.5 m of the save, then up to 15 m in view of it, then beside a standing teammate; a spot without a floor is the last resort. Nothing extra is needed for new levels.

## Inventory and level end

- `Coop:EndLevel` (from `Mission:EndLevelNew`): the server stores each player's inventory by name (`Coop:StoreInventory`) and transitions with `map <next>`. Clients stay connected; the lobby opens only on the first level. A missing next map shows "not ported yet". RECKONING's empty next level means campaign completion (`COOP campaign complete`).
- `Coop:TeamItem` (an objective's pickup, [Generator](Generator.md)): `CCoopRules::ShareItem` gives every living player who lacks it the item and adds it to every saved inventory.
- Outside the start, `Inventory:RemoveAllItems` in graphs that do not restore inventory disarms the team (`Coop:RemoveAllItems`). Players who die before the next checkpoint respawn only with items granted afterwards.
- Pickup and exchange run the SP offhand reach on the client (`PatchCombat.cmake`, `CoopCombat`). The reached-for item keeps its physics disabled until `ClPickUp`; a dropped item ignores player collision while flying and until no player's physical bounds overlap it, since a living entity inside an item is shoved out of it. This runs on the server too: the server moves the players (clients send only input), so a client-only guard still lets the server shove them. An exchange leaves the old weapon before the reach holsters the hand (`CoopCombat::DropExchangeItem`): the server drops it a round trip later, and unholstering an ownerless item hides it (`CItem::Select`).
- `PatchActor.cmake` deselects items before the network inventory clear, so a revive cannot leave the old fists rendering beside the new weapon.
