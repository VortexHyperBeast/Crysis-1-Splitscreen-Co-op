# AI on the Headless Server

Only the server runs AI. It has no character animations (`numAnimations()=0`), no camera, no local player and no sound, so every AI feature that depends on one of these is replaced here. `Grunt` and `Civilian` are both `CCoopGrunt` (`IsCoopGrunt`).

## Animation-dependent behaviour

- **Animated actions.** Animation graphs cannot play clips on the server. AI tasks that need animation targets (smart-object links such as jumping or vaulting logs; AI actions) are simulated in `CCoopGruntMovementController::TickAnimatedAction`: signals/actions go to clients, the actor teleports to the link's exit point, and the AI query is satisfied. The smart-object library is loaded during multiplayer AI bootstrap (`InitSmartObjects`, `AIProbe`). This is systemic: **do not handcraft jumps in Lua.**
- **One-shot animation signals.** The server's graph never leaves the state of a one-shot signal. Non-signal-2 `AI:AIAnim` nodes become `Coop:AIAnim` across all levels: the client reports the clip's end (`SvAnimationDone`) and the node outputs `succeed`.
- **Vehicle enter/exit** (`SetupVehicleTransitions`, `AIProbe`; `CCoopGrunt` vehicle transition state machine). `SETUP_ENTERING` and `VehicleBase:LeaveVehicle` are orchestrated via `eFlow_VehicleTransition` (`ClFlowEvent`) and `SvAnimationDone` (`kVehicleTransDoneOffset`).
  - Enter: the server approaches `enterHelper` (exempting `eAGTU_VehicleSystem` from `CCoopGruntMovementController::RequestMovement`, falling back to `coop_veh_walk` when the door sits against the hull), holds `eAP_Linked`, lets clients play the `Vehicle`/`VehicleSeat` graph clip and `VehicleAnimation` door outputs, then completes `seat->Enter(id, false)`. Boardings are spaced 0.25 s apart so FlowGraph `Math:Counter` counts simultaneous ones; `Fast=1` enters stay instant, spaced 0.4 s.
  - Exit (slow, intact vehicle near a player): the server frees the seat at once so sibling or player exits cannot relink the NPC via `CVehicleSeat::Serialize`, and holds `eAP_Linked` + `HolsterItem(true)` + a delayed `exited_vehicle`. Clients teleport the graph to the seated pose for 3 ticks, then set `Vehicle="none"` **without** clearing `VehicleSeat` (clearing it to `0` first skips the `VehicleTransition` exit states; `VehicleSeat` resets to `0` when the clip finishes).

## Idle check and movement

- No entity is "visible" on a headless server, so `CPlayer`'s idle check (`g_enableIdleCheck`) would freeze the movement controller of vehicle crew and stationary gunners holding aim (the gunner cannot see or fire). `CCoopGruntMovementController::GetStats` exempts them, and also awake/alerted NPCs (`CCoopAIActivation::IsAwake`, within 100 m of a player, or requesting velocity toward a movement target). Otherwise `AI:AILookAt` never finishes, distant awake soldiers freeze their aim, and walking NPCs stop after 3 s.
- **Fire gate.** SP AI can always fire. `CCoopGrunt::CanFire` only waits while the server's turn-limited aim (180°/s) still lacks more than 10° to the AI's aim target (`AimTurnRemaining`). Never compare the aim with the fire direction: the AI's fire point lies off its aim (misses, point-blank weapon offset), and such soldiers stood aiming without ever shooting.
- Crew have no stance (`STANCE_NULL`) but their aim is synchronized; the client forwards it to the seat controller, which rotates the turret.
- `CoopNavigation` restricts infantry movement via engine `IsSegmentValid` queries and water boundaries, but not steps along the AI's own path. `IsSegmentValid` rejects valid steps during indoor (waypoint) navigation and at room entrances; restricting there makes NPCs stick at doors and drops AI speed to ~0.6 m/s (slow-motion running on clients).
- The engine's follow tactic crashes the server when the first player's AI is disabled (`GN_NOTIFY_ADVANCING`); followers do not use the original tactic.

## Sleep and wake-up (`CCoopAIActivation`)

In SP, soldiers allowed by `bAutoDisable` (default 1), `AI.AutoDisable` and `AI:AutoDisable` sleep when not near the local player or off-screen (`CGameObject` `eGOAIAM_VisibleOrInRange`). The headless server has neither, so `ai_UpdateAllAlways 1` disables the engine rule and `CCoopAIActivation` reproduces it:

- distance to any living player: 1.5× live `sightRange`/`sightRangeVehicle`, clamped to 100–300 m;
- an unobstructed sightline to a player (up to 300 m, piercing foliage and glass);
- combat stimuli: gunshots, bullet passes/impacts, explosions, hits, plus the local group.

Levels place soldiers hidden and reveal them via triggers; if revealed distant soldiers do not sleep, half the level charges the players on alert. **Do not bulk-set `bAutoDisable` to 0 in the generator and do not delete `AI:AutoDisable` nodes.**

## Perception

An unalerted soldier sees the player only within ~80% of `sightRange` (Island soldiers: 70 m → ~56 m; indoors ~1.5 s); full range only when alerted. This is an engine rule; `ai_SightRange*IllumMod` and `ai_SOMSpeed*` do not change it. A player standing farther away goes unnoticed for minutes. `CCoopPlayer` keeps remote players' server-side perception in step with their replicated suit (cloak).

## Actors and equipment

- **Hidden actors** placed in levels must keep AI disabled (`BasicAIEvent:Event_Disable`); `RegisterActorAI` sends `AIEVENT_DISABLE` to hidden NPCs. If enabled, pathfinding routes vehicles around them. AI enables automatically on unhide.
- **Spawned actors** (`MakeSpawnable`, `Spawn`) get their AI inside the spawn call (`CSpawnRegistration`), as SP's `Server:OnInit` does, so graph AI nodes wired to `Spawned` act on that AI immediately. Client models: [Networking](Networking.md).
- **Equipment** follows `SinglePlayer:EquipActor` (`AIProbe`): the pack is given, then a soldier without `bGunReady` holsters (aliens keep theirs out); behaviours and `AI:AIWeaponDraw` draw it. Archetype `eiColliderMode` is applied on every peer.
- **Nanosuits.** `BasicAI:OnReset` activates `CNanoSuit` on the server only when `bNanoSuit` is `1`. `CCoopGrunt::EnsureClientNanoSuit` creates the matching client suit after the character model loads (and in `CoopSpawnTemplates` for non-archetype spawns) so `CPlayer::NetSerialize` stays aligned and `Precache` picks the US/Asian materials; `CCoopGrunt` replicates the active mode on `eEA_GameServerDynamic` (`PatchNanoSuit.cmake` skips client-aspect `SetMode` for non-players and restricts the cloak sound mood to the local client). NPC damage uses `SinglePlayer:GetDamageAbsorption` (`CoopCombat.cpp`) and keeps SP's headshot protection (`bNanoSuit == 1`).

## Readability (`CCoopReadability`)

The headless server plays no AI readability (combat calls, remarks, pain) and never reaches `PlayReadabilitySound`. `CCoopReadability` intercepts it at `IPuppetProxy` vtable slot 46 (`GetReadabilityBlockingParams`), keeps the packs' group blocking and relays the sound to clients. **Hooking `IAIActor::SetSignal` does not catch readability and breaks AI; do not use it.** Alien readability packs name sound events, not `.mp2` files.

## Radar (`CCoopRadar`)

Clients have no AI; radar queries (hostility, alert status, threat meter, jammer) are answered by the server via `CCoopRadar`, and the `HUDRadar` patch draws them with SP rules. `IAISystem::GetDetectionLevels` ignores its player-entity argument and returns only the first player's value; each player's value is read from raw `CAIActor` fields (x64 offset 502).
