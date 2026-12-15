# Aliens

## Hits, deaths and movement

- Alien classes (`isAlien`) react to hits in `Client:OnHit` (the `OnEnemyDamage` their behaviours dodge and hide on) and play their death burst in `Kill`; neither reaches clients from a headless server. `CCoopAliens` (Lua `CoopAliens`) runs the hit handler on the server with local-only effects stubbed, and relays hits, kills, sounds and Trooper effects to clients (`ClAlienEvent`).
- Clients replay the vulnerable spots and Hunter plates a server hit reached (`ProcessVulnerableSpots`, `ProcessDetachableSpots`).
- `CCoopAlienT` (factories `Aliens/Alien`, `Trooper`, `Scout`, `Hunter`) syncs the AI's movement input and view. Without it, clients' aliens brake and stop turning between snapshots, and a Hunter's beam fires straight ahead.
- A replicated Trooper's landing notification stays on the server (`PatchAliens.cmake`); CryAISystem dereferences a null sender otherwise.

## Trooper jumps and animation-driven clips

The headless server has no clips, so whatever a Trooper's clip or its events do in SP is reproduced from the original data (`trooper.dba` clip lengths and root speeds, `trooper_eventdatabase.animevents` event times, `Animations/graphs/Trooper.xml` state selection):

- **Jumps.** `CTrooper::SetParams` (`jumpTo`) runs only on the server's AI. `CCoopAlienT::SetParams` sends the jump to clients (`jump`/`jumpend` alien events, `ReceiveJump`); each client's Trooper plays the start, fly and land clips and jumps at its own clip's Jump event. Without it clients' Troopers stood still while the server's flew, then snapped to it.
- **Position.** A client's Trooper walks by the server's request, but the server's brakes or is blocked where the client's walks on. The server also sends its position and the speed it really moved (`alienAt`, `m_moved`: a blocked Trooper's physics velocity stays at the AI's request; resent once a client's extrapolation is 0.5 m off) and `Steer` walks the client's Trooper at the server's speed, pulled toward that position; snapshots put it back in one frame otherwise.
- **Landing.** CTrooper's landing branch (Action back to `idle`) needs `gEnv->bServer` and the AI. The server sends it as `jumpland` (`CCoopAlienT::ProcessMovement`) and a client also lands its own Trooper's falls (`Land`; CTrooper's free fall sets `flyNoStart` on clients too); without it a client's graph kept Action `fly` and started a new jump-start clip after every melee, drifting away until snapshots snapped it back.
- **Jump-start Jump event.** CTrooper jumps at the start clip's `Jump` event or after a 0.9 s fallback; `Trooper_x:AnimationEvent("Jump")` also restarts a double jump's second-leap timer. The headless server gives the event itself at the time of the clip `x_JumpStart[Direction]` would pick (`JumpStartEvent`, `UpdateJumpEvent`).
- **AI signal clips** (`AlienSignals`, via `CoopAlienAnimation`): melee and dodges go to clients as `signal` events. A jump melee's leap (`JumpMeleeGround`) waits for the graph's lead-in state (`VertToJumpMeleeGround`, `lead`); fired at once, the server's Trooper landed before the clients' took off. A dodge's state moves the alien by its clip (AlienMovementHAnimation): the server and each client (`ReceiveSignal`) apply the clip's sideways root speed until the state leaves (0.9); a client's clip and the server's snapshots otherwise pushed it back and forth. Animation-driven states hand movement back to physics when their clip ends (`SetMovementControlMethods`), as the headless graph has no clip to leave.
- **Smart-object links** (`Libs/SmartObjects.xml` navigation: 12 m jumps, vaults, doorways) use exact positioning, which completes at once on the headless server and dropped the Trooper at the exit. `CCoopTrooperMovementController` keeps the link's graph queries; `UpdateNavJump` carries the Trooper from entry to `GetLastSOExitHelperPos` over the clip's time (`NavClips`) with an arc, then answers the queries as `TickAnimatedAction` does for soldiers. Clients get `navjump`, play the clip's signal or action and follow the same path (`ReceiveNavJump`).
- **Carried by a Scout.** The `TrooperGrabbedByScout` behaviour sets `overrideFlyAction` on the server only; `CCoopAlienT::NetSerialize` syncs it as an index into `FlyActions`, so clients play `GrabbedByScout` and the tumble out of it (`GrabbedByScoutToFly`). Only the server's grab handler holds the carried Trooper at the Scout's bone; a client's fell between snapshots, so it follows the server's position while carried (`FollowCarry`), extrapolated no further than the server's own prediction (0.5 s), or it overshoots and jumps back.
- Not reproduced: `trooper_jumpMeleeAttack_01`'s root motion; `trooper.dba` keeps only its root speed, not its direction.
- Test: `scripts/trooper-test.ps1` (Exodus hillside, `-coop_trooperprobe` places the team and kills the first wave so Scouts drop the second; `-coop_alienpos` logs `ALIEN snap`/`ALIEN state`).

## Hunter

- Its AI timers (`isPlayingAnimation`, `pissedOffTime`) live in its `Client:OnUpdate`, which the headless server runs through `CoopAliens.ClientUpdate`; without it the Hunter attacks once and stays in its high pose.
- The server's Hunter collision skeleton stays in one unanimated pose metres from the drawn model. The shooter's client reports its rocket's impact on it (`CoopCombat::RocketCollision` → `SvRocketImpact`), and the server explodes the rocket there.

## Warrior (RECKONING)

`Warrior` is a plain Lua entity the network does not carry; each client spawns its own cannons (`SC_0`, `SC_1`) and Interior. `CCoopWarrior` (Lua `CoopWarrior`) mirrors it:

- animations, sounds, hides, part deaths, TAC target tokens and the server's transform go to clients as `w:` alien events; server/client part ids are mapped (`CoopWarriorMap.h`);
- the headless server never calls the Warrior's `OnUpdate`, so its hover `Move` is driven from `CoopWarrior`;
- the TAC gun's lock RMIs serialize ids with the `eid` policy, which turns a non-net entity into 0; such a lock travels as entity 0 with the server id in `partId` (`PatchCombat.cmake`);
- its parts' geometry is 60–80 m from their origin, so only an impact explosion (`SetImpact`) damages them, as with the original homing missile;
- `CGunTurret::ServerUpdate` reads `bEnabled`/`bVulnerable` on every update (`PatchGunTurret.cmake`) because the Warrior's script toggles its turrets while the level runs.

## Freezing beams

`FreezingBeam` fire modes (Hunter, MOAR Troopers/Scouts, Warrior freeze turret): multiplayer applies frost only on the owner's own client, so NPC and turret beams apply it on the server (`PatchCombat.cmake`). Players freeze by SP rules (`FrostScript` in `CoopCombat.cpp`): frost builds up with screen frost (Patch 1.2 has no health threshold; `ZPatch1.pak` overrides `GameData.pak` scripts); a frozen player's next damaging hit shatters them; downed players are not frozen.
