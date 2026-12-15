# CrysisCoop Documentation

Start with the hot tier. Open individual warm documents for the subsystem in scope and consult cold evidence when checking original-game or engine behavior.

## Hot tier — Live documentation

| Document | Covers |
|---|---|
| [Architecture](Architecture.md) | Process model, who owns what (server vs. client), code map, SDK patches, glossary |
| [Levels](Levels.md) | Campaign table (chapter → map → source → flag), how a level is wired in, level-specific behaviour |
| [Generator](Generator.md) | `CrysisCoopLevels.exe`: map build, FlowGraph splitting, node conversions, `ModFiles` |
| [Cutscenes](Cutscenes.md) | Scene clock, server-side scene events, camera, skip vote, dialogs |
| [Networking](Networking.md) | Server authority, visibility, use requests, cvars, streaming, performance and logging |
| [AI](AI.md) | Headless-server AI: animations, vehicles, activation/sleep, perception, navigation, readability, radar |
| [Aliens](Aliens.md) | Alien hit/death relay, Hunter, Warrior, freezing beams |
| [Players](Players.md) | Revive, checkpoints, difficulty and damage, start hold, level end and inventory |
| [World](World.md) | Immersive physics, time of day and sky, HUD breaking, rendering quirks |
| [Menu](Menu.md) | Co-op menu, lobby, localization, UI build, launcher, packaging, master server |
| [Playbooks](Playbooks.md) | Step-by-step recipes for recurring changes and in-game verification |
| [Troubleshooting](Troubleshooting.md) | Symptom → cause index |
| [KnownIssues](KnownIssues.md) | Open issues; read before working on a level |

## Warm tier — Decisions and specifications

Read the [ADR index](adr/README.md) and [spec index](specs/README.md) first. Open only the decisions and specifications relevant to the work.

## Cold tier — Research evidence

Use the [research index](Research.md) to find targeted evidence and pinned references. Validate documentation changes with `scripts/check-docs.ps1 -Strict`.

The build runs the same validator. Enable the Git pre-commit check in a new checkout with `git config --local core.hooksPath .githooks`.
