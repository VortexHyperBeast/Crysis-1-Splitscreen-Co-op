# Levels

## Campaign

All eleven missions are ported. Each co-op map is generated from the original level folder (`Game\Levels\<source>`).

| # | Chapter | Co-op map | Source | Server flag | `EndLevel` key |
|---|---|---|---|---|---|
| 1 | Contact | `CoopIntro` | `island` | `-coop_island -coop_intro` | — (first level) |
| 2 | Recovery | `CoopVillage` | `village` | `-coop_village` | `village` |
| 3 | Relic | `CoopRescue` | `rescue` | `-coop_rescue` | `rescue` |
| 4 | Assault | `CoopHarbor` | `harbor` | `-coop_harbor` | `harbor` |
| 5 | Onslaught | `CoopTank` | `tank` | `-coop_tank` | `tank` |
| 6 | Awakening | `CoopMine` | `mine` | `-coop_mine` | `mine` |
| 7 | Core | `CoopCore` | `core` | `-coop_core` | `core` |
| 8 | Paradise Lost | `CoopIce` | `ice` | `-coop_ice` | `ice` |
| 9 | Exodus | `CoopSphere` | `sphere` | `-coop_sphere` | `sphere` |
| 10 | Ascension | `CoopAscension` | `ascension` | `-coop_ascension` | `ascension` |
| 11 | Reckoning | `CoopFleet` | `fleet` | `-coop_fleet` | `fleet`; empty next level = campaign complete |

`CoopIsland` (Island without the intro) and `CoopAI` are additional generator targets for development; they are not in the menu.

## Where a level is wired in

A level appears in exactly these places; keep them consistent:

1. Generator: default map list and `SourceName` in `Code/Levels/CoopLevels.cpp`.
2. Menu list: `CCoopMenu` table (chapter, map, server flags). Unported entries show "COMING SOON".
3. Mode switches: `CoopMode::SetLevel` (`g_<name>Level`) for client features chosen by map.
4. Transitions: `CCoopRules::EndLevel` maps the original `Mission:EndLevelNew` next-level name to the co-op map. A missing map shows "not ported yet".

Everything else (checkpoints, team start, inventory, cutscenes, triggers, weapons, visibility) is derived by the generator and the server from the original data. If a new level needs more than the four entries above, first look for the missing systemic rule.

## Level-specific behaviour

Only where the original game is itself special. Systems documented elsewhere use levels as examples only.

- **Contact (Island)**: the opening airdrop and freefall run under one server timeline (`CCoopIntro`); the Island graph `SavePoints` holds Save01–Save11.
- **Core, Reckoning**: no `terrain/cover.ctc`; triggers the black vegetation workaround ([World](World.md)).
- **Onslaught**: starts in a tank; tanks seat players as driver and gunner (up to 4 players in 2 tanks). The earthquake's blur and brightness ramp sit behind disabled edges (`enabled="0"`) in the original graph and do not play in SP either.
- **Ascension**: every player flies their own VTOL (`CCoopVTOL`); the simultaneous team spawn can disturb setups scripted for sequential spawns.
- **Reckoning**: the `Warrior` boss is mirrored by `CCoopWarrior` ([Aliens](Aliens.md)); water and jet-exhaust damage use `Coop:DamageEntered`; `HUD:RadarTexture` (deck-relative PDA map) runs on clients ([Generator](Generator.md)).
