# Contributing to CrysisCoop

Thank you for your interest in contributing to **CrysisCoop**!

Please read our [Code of Conduct](CODE_OF_CONDUCT.md) before participating in discussions, issues, or pull requests.

## Documentation First

Before making code changes, start at [Docs/README.md](Docs/README.md):
- Live subsystem docs cover architecture, levels, level generation, networking, AI, cutscenes, players, and UI.
- Architectural decisions (`Docs/adr/`) and subsystem specs (`Docs/specs/`) document design constraints and authority boundaries.

## Development Setup

### Prerequisites
- **Visual Studio** with x64 MSVC C++ build tools
- **CMake** (>= 3.24) and **Ninja**
- **Git** and **PowerShell** (5.1 or 7)
- **Java** and **JPEXS FFDec** (`runtime\tools\ffdec\ffdec-cli.jar` or `-Ffdec`) for building UI/HUD `.gfx` assets
- **Crysis (2007) 1.2.1 64-bit** with **C1-Launcher v8 64-bit** for local runtime testing

### Local Workflow

Run from the repository root:

```powershell
.\scripts\prepare-runtime.ps1    # Links runtime\game\Game to your source Crysis install
.\scripts\build.ps1              # Builds CrysisCoop.dll, CrysisCoopLevels.exe, UI/HUD, and checks docs
.\scripts\install.ps1            # Installs into runtime\game\Mods\CrysisCoop
.\scripts\package.ps1            # Packages build\x64-Release\dist\CrysisCoop-<version>.zip
.\scripts\check-docs.ps1 -Strict # Validates documentation consistency
```

Enable the pre-commit documentation check hook locally:

```powershell
git config --local core.hooksPath .githooks
```

## Contribution Guidelines

1. **Zero Crytek Assets in Git**: Never commit game files (`.pak`, `.cry`, `.gfx`, `.swf`) or unmodified CryENGINE 2 SDK files. Changes to SDK units must be expressed as CMake patch scripts under `cmake/Patch*.cmake`.
2. **Engine Allocator Safety**: Inside `CrysisCoop.dll`, do **not** use `std::ifstream` or `std::istringstream` (their destructors mismatch CryEngine's allocator). Follow the file/string helpers used in the existing codebase.
3. **Keep Documentation in Sync**:
   - Any new source file in `Code/` or `cmake/` must be listed in `Docs/Architecture.md`.
   - Any new FlowGraph node conversion in `Code/Levels/CoopLevels.cpp` must be listed in `Docs/Generator.md`.
   - Run `.\scripts\check-docs.ps1 -Strict` and ensure it exits with 0 errors and 0 warnings.
4. **License Scope**: Original CrysisCoop code and docs are licensed under the [MIT License](LICENSE). Files derived from `c1-mod-sdk` (`cmake/Patch*.cmake` and `Mod/Game/` Lua overrides) are governed by the [CryENGINE 2 Mod SDK Limited License Agreement](LICENSE-CryENGINE2-SDK.txt). See [THIRD_PARTY.md](THIRD_PARTY.md) for details.
5. **Security**: Do not report security vulnerabilities in public issues. Follow [SECURITY.md](SECURITY.md).

## Submitting a Pull Request

1. Fork the repository and create a topic branch from `main`.
2. Keep commits focused and clear.
3. Run `.\scripts\check-docs.ps1 -Strict` and build the `x64 Release` target locally.
4. Open a pull request against `main` and complete the checklist in the PR template.
