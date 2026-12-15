# CrysisCoop

[![CI](https://github.com/Kroniver/CrysisCoop/actions/workflows/ci.yml/badge.svg)](https://github.com/Kroniver/CrysisCoop/actions/workflows/ci.yml)

An open-source 1–4 player co-op mod for **Crysis (2007)**, running all 11 campaign chapters on an authoritative headless server with DirectX 10 clients.

## Features

- **Full 11-chapter campaign**: Play from Contact through Reckoning, with level transitions carrying the team and its inventory across chapters. Solo players can also start alone from the lobby.
- **Cutscene & dialog sync**: Original cutscenes and dialog stay synchronized across all clients, with a team vote to skip.
- **Revive & checkpoints**: Lethal hits down players instead of killing them outright; teammates see downed players on their HUD and can revive them. Checkpoints use the original campaign save points.
- **Shared vehicles**: Tanks seat driver and gunner in Onslaught, the team rides together in Exodus, and every player pilots their own VTOL in Ascension.
- **Host options**: Configure starting chapter, difficulty (*Easy*, *Normal*, *Hard*, *Delta*), friendly fire, optional kill feed, and server password.
- **11-language localization**: Localized in all 11 languages supported by the game.
- **Zero Crytek assets distributed**: Co-op map files are generated locally on each player's machine from their own copy of Crysis.

### Campaign Chapters

| # | Chapter | Map Name |
| - | ------- | -------- |
| 1 | Contact | `CoopIntro` |
| 2 | Recovery | `CoopVillage` |
| 3 | Relic | `CoopRescue` |
| 4 | Assault | `CoopHarbor` |
| 5 | Onslaught | `CoopTank` |
| 6 | Awakening | `CoopMine` |
| 7 | Core | `CoopCore` |
| 8 | Paradise Lost | `CoopIce` |
| 9 | Exodus | `CoopSphere` |
| 10 | Ascension | `CoopAscension` |
| 11 | Reckoning | `CoopFleet` |

## How It Works

- **`CrysisHeadlessServer.exe`** runs the authoritative game simulation: campaign logic, FlowGraphs, AI, and physics.
- **DX10 clients** connect to the server and handle presentation.
- **`CrysisCoopLevels.exe`** builds the co-op maps locally on first start from the player's own game files (and rebuilds automatically after mod updates or game file changes).

## Requirements & Installation

### Requirements

- **Crysis (2007) 1.2.1 64-bit** (build 6156; Steam, GOG, or EA App)
- **[C1-Launcher v8 64-bit](https://github.com/ccomrade/c1-launcher/releases)** (provides `Crysis.exe` and `CrysisHeadlessServer.exe` in `Bin64`)
- **DirectX 10** (`-dx10`)

### Install

1. Build `CrysisCoop-<version>.zip` from source (see below) or obtain a release archive.
2. Install **C1-Launcher v8 64-bit** into your Crysis `Bin64` directory.
3. Extract `CrysisCoop-<version>.zip` into your Crysis root directory (the folder containing `Bin64`).
4. Verify that `Mods\CrysisCoop` and `PlayCrysisCoop.cmd` sit next to `Bin64`.
5. Launch the game with `PlayCrysisCoop.cmd` (or `Bin64\Crysis.exe -mod CrysisCoop -dx10`).

On first launch, `CrysisCoopLevels.exe` generates the co-op maps from your local game files. If Crysis is installed under `Program Files`, Windows may prompt for administrator permission.

### Uninstall

Delete `Mods\CrysisCoop` and `PlayCrysisCoop.cmd` from your Crysis root directory.

## Playing

- **Host (LAN / Direct IP)**: Open **Multiplayer > LAN Game > Create Game**, choose the chapter, difficulty, and options, then click **CREATE GAME**. A headless server starts in the background and you join its lobby. All players in the lobby click **READY** to begin (1 player can start alone).
- **Join (Direct IP)**: Open **Multiplayer > LAN Game** and use **CONNECT** with the host's IP address (or the `coop_nat_connect` console command).
- **Port forwarding**: The mod attempts UPnP port mapping automatically; if an internet connection fails, the host can forward **UDP port `64087`** on their router.
- **Optional master server (`coop_master_host`)**: Empty/disabled by default. When configured, the server announces to `/api/servers` and enables **Multiplayer > Internet Game** along with NAT hole punching and TURN relay support.

## Building from Source & Development

### Prerequisites

- **Visual Studio** with x64 MSVC build tools, **CMake** (>= 3.24), and **Ninja**
- **Git**
- **PowerShell** 5.1 or 7
- **Java** and **JPEXS FFDec** (`runtime\tools\ffdec\ffdec-cli.jar` or passed via `-Ffdec`)
- **Crysis 1.2.1 64-bit** source installation with **C1-Launcher v8 64-bit** (for `prepare-runtime.ps1`, resolved via `$env:CRYSIS_SOURCE_GAME`, `runtime\game\source-installation.json`, or `C:\Program Files (x86)\Electronic Arts\Crytek\Crysis`)

### Build & Development Workflow

Run the scripts in order from the repository root:

```powershell
.\scripts\prepare-runtime.ps1   # Links runtime\game\Game to source game without modifying source Game
.\scripts\build.ps1             # Builds CrysisCoop.dll, CrysisCoopLevels.exe, UI/HUD, and runs check-docs.ps1 -Strict -Quiet
.\scripts\install.ps1           # Installs the build into runtime\game\Mods\CrysisCoop
.\scripts\package.ps1           # Creates build\x64-Release\dist\CrysisCoop-<version>.zip
.\scripts\check-docs.ps1 -Strict # Validates documentation
```

To enable the pre-commit documentation check hook locally:

```powershell
git config --local core.hooksPath .githooks
```

## Repository Layout

| Path | Purpose |
| ---- | ------- |
| `Code/` | C++ mod source (`CrysisCoop.dll`) and `Code/Levels/` (`CrysisCoopLevels.exe`) |
| `cmake/` | CMake build configuration and toolchain helpers |
| `Mod/` | Mod configuration, localization, scripts, and runtime assets |
| `UI/` | Flash/ActionScript menu and HUD sources |
| `scripts/` | PowerShell scripts for runtime setup, building, installing, packaging, and doc checks |
| `Docs/` | Contributor and technical documentation |
| `research/sources.json` | Research reference index |
| `.github/` | GitHub Actions CI, issue templates, and PR template |
| `.githooks/` | Local Git hooks (pre-commit documentation check) |

## Documentation

Contributor and architecture documentation starts at [Docs/README.md](Docs/README.md).

## Contributing

Contributions are welcome! Please read [CONTRIBUTING.md](CONTRIBUTING.md) and our [Code of Conduct](CODE_OF_CONDUCT.md) before opening an issue or pull request.

## License & Credits

- Original CrysisCoop source code and documentation are licensed under the [MIT License](LICENSE).
- Files derived from or compiled against [ccomrade/c1-mod-sdk](https://github.com/ccomrade/c1-mod-sdk) (`cmake/Patch*.cmake`, `Mod/Game/` Lua overrides, and compiled binaries) are governed by the [CryENGINE 2 Mod SDK Limited License Agreement](LICENSE-CryENGINE2-SDK.txt) (non-commercial, electronic distribution only; requires a licensed copy of *Crysis*) — not MIT.
- Third-party components and their licenses are documented in [THIRD_PARTY.md](THIRD_PARTY.md), including **c1-mod-sdk**, **C1-Launcher**, **pugixml** 1.14 (MIT), **miniz** 3.0.2 (MIT), and **JPEXS FFDec**.
- Security reporting instructions are in [SECURITY.md](SECURITY.md).

### Legal Disclaimer

This project is a non-commercial, fan-made modification for *Crysis* (2007). It is not endorsed by or affiliated with Crytek or Electronic Arts. Trademarks are the property of their respective owners. Game content copyright Crytek GmbH.
