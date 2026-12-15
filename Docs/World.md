# World: Physics, Time, HUD and Rendering

## Immersive physics

Physics and destruction depend on "immersive" mode, as on the original DX10 server: the server loads the map with `map <map> x` (in menus, level transitions and scripts: `+map "<map> x"`). Without the flag, original scripts (`BasicEntity`, `RigidBodyEx`, `DestroyableObject`, `ExplosiveObject`, `InteractiveEntity`) initialize entities as static with `Physics_DX9MP_Simple`, disabling breakability and destruction. Clients inherit the flag from the server and must run DX10 (DX9 clients are kicked with `eDC_NotDX10Capable`). **Always pass `x` in new scripts.**

`FixCryPhysics` (`GameDll.cpp`) patches the CryPhysics 1.2.1 x64 ragdoll and query-cache defects at server and client startup. [Delayed-load evidence and startup checks](research/cryphysics-delayed-load.md)

## Time of day and sky

- Level FlowGraphs run only on the server, so mission time is the server's (`Coop:TimeOfDay`, `Time:TimeOfDayTrigger`, comparisons via `Math:Less`).
- The server sends time, speed and range via synchronized properties; the client runs the same clock in its own engine and corrects drift (`UpdateTimeOfDay`). `UpdateClientTimeOfDay` re-anchors its target timestamp on speed/range changes too; otherwise idle time spent at speed `0` extrapolates forward at the new speed and snaps back on the next sample (causing sudden sky/fog jumps after cutscenes). The sun position derives from time; the moon is synchronized via `Coop:MoonDirection` (`IslandMoon.h` keeps SP's latitude/longitude conversion).
- The multiplayer day cycle (`sv_timeofdayenable`) would override mission speed and range at game start; the co-op server disables it.

## Local-player effects

Screen shake, filters and local sounds outside cutscenes run in the generator's `<graph>_ClientFX` copies ([Generator](Generator.md)). Moving entities whose transform does not arrive through their own aspect (tornadoes, `PatchTornado.cmake`; one-off moves) follow the server's `Coop:TrackTransform`.

## HUD

`CHUD::BreakHUD` does not affect the Flash animations of an unrendered (hidden) HUD. Break and reboot the HUD through `CCoopRules::BreakHud`/`RebootHud`; the break is reapplied when the HUD becomes visible. Objectives are server-owned and drawn by the original HUD (`CCoopObjectives`).

## Rendering quirks

- CryEngine bug (SP too): after a process loads a level without `terrain/cover.ctc` (Core, Fleet), the alpha-tested pass draws far vegetation sprites black in every later level of that process; `-devmode` hides it. Menu games host any level in one process, so `TerrainSprites.cpp` switches the client to `r_VegetationSpritesAlphaBlend 1` (kept local) once that happens.
- Every flashlight lights the world (`PatchLam.cmake`); MP otherwise makes non-local lights `DLF_FAKE`.
- `-dx9` may report "Unsupported video card!" on Intel Arc B580; use `-dx10`.
- Settings that look different from SP: compare `coop_effects <name>` dumps; cvar sync rules are in [Networking](Networking.md).
