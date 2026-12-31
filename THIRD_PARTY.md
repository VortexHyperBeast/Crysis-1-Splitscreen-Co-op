# Third-Party Notices & License Scope

## License Scope

- **Original CrysisCoop source code and documentation** are licensed under the [MIT License](LICENSE).
- **CryENGINE 2 Mod SDK-derived files and compiled binaries** are **not** licensed under MIT. They remain subject to the [CryENGINE 2 Mod SDK Limited License Agreement](LICENSE-CryENGINE2-SDK.txt), which permits non-commercial electronic distribution only and requires a licensed copy of *Crysis* (2007). This applies to:
  - Builds compiled against `ccomrade/c1-mod-sdk`
  - Configure-time SDK adaptations in `cmake/Patch*.cmake`
  - Adapted game scripts in `Mod/Game/Scripts/Entities/Triggers/AreaTrigger.lua` and `Mod/Game/Scripts/AI/Behaviors/Personalities/FollowerNPC/FollowerNPCIdle.lua`

---

## Third-Party Sources & Dependencies

### CryENGINE 2 Mod SDK (`ccomrade/c1-mod-sdk`)
- Repository: [ccomrade/c1-mod-sdk](https://github.com/ccomrade/c1-mod-sdk)
- Pinned commit: `af3cb7a01f651b12a70d1917f295000977109f11`
- License: [CryENGINE 2 Mod SDK Limited License Agreement](LICENSE-CryENGINE2-SDK.txt) (ships in built packages as `LICENSE-CryENGINE2-SDK.txt`)
- Original SDK sources and copyright notices are retained unchanged in the dependency checkout. At configure time, `CMakeLists.txt` generates checked adaptations under `cmake/Patch*.cmake` (`PatchActor.cmake`, `PatchAliens.cmake`, `PatchCombat.cmake`, `PatchGruntFactory.cmake`, `PatchGunTurret.cmake`, `PatchLam.cmake`, `PatchMenus.cmake`, `PatchNanoSuit.cmake`, `PatchNavigation.cmake`, `PatchObjectives.cmake`, `PatchShotValidator.cmake`, and `PatchTornado.cmake`), preserving original Crytek notices in every generated unit.
- `Mod/Game/Scripts/Entities/Triggers/AreaTrigger.lua` and `Mod/Game/Scripts/AI/Behaviors/Personalities/FollowerNPC/FollowerNPCIdle.lua` are adapted from the original Crysis game scripts under the same CryENGINE 2 Mod SDK terms.

### Bundled Build Dependencies (Level Generator)
- **[pugixml](https://github.com/zeux/pugixml) 1.14** — MIT License (fetched by SHA-256 hash; ships as `LICENSE-pugixml.txt`)
- **[miniz](https://github.com/richgel999/miniz) 3.0.2** — MIT License (fetched by SHA-256 hash; ships as `LICENSE-miniz.txt`)

### c1-launcher v8 (`ccomrade/c1-launcher`)
- Repository: [ccomrade/c1-launcher](https://github.com/ccomrade/c1-launcher), by ccomrade and contributors
- The split-screen builds include two unchanged files of its official v8 release **with the author's permission**: the 64-bit `Crysis.exe` (renamed to `Bin64\CrysisSplitScreen.exe`) and `Bin64\CrysisHeadlessServer.exe`.
- It has no open licence. All rights stay with its author, and the permission covers this mod only: ask the author before you redistribute it elsewhere.

### Controller pictures
- `Mods/CrysisCoop/Game/Textures/SplitScreen/controller-xbox.dds` and `controller-playstation.dds` show controllers by Microsoft and Sony, supplied by the owner of this project. Rights in the pictures, the product designs and the trademarks stay with their owners; they are not covered by this project's licence.

### External Runtime & Build Tools (Installed Separately)
- **[JPEXS Free Flash Decompiler (FFDec)](https://github.com/jindrapetrik/jpexs-decompiler)** — optional build tool used by `scripts/build-ui.ps1` to rebuild the co-op menu screen from the player's `MultiPlayer.swf` (not bundled).

### Reference Repositories (Discovery Only)
The legacy Crysis-Co-op repository and REA were inspected during discovery; no source code from either repository is included in CrysisCoop. See [research/sources.json](research/sources.json) for recorded reference commits.

---

## Legal Disclaimer

This project is a non-commercial, fan-made modification for *Crysis* (2007).
It is not endorsed by or affiliated with Crytek or Electronic Arts.
Trademarks are the property of their respective owners.
Game content copyright Crytek GmbH.
