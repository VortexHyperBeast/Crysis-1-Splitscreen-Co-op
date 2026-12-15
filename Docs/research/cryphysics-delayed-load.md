# CryPhysics crash during delayed level loads

## Recorded incident

The Onslaught report removed in commit `0c44cc3` records an intermittent client crash while loading over a delayed relay during `tank-gun-test.ps1`. The [troubleshooting table](../Troubleshooting.md) records the stack and log marker. The separate `StandUp` failure guarded by `CoopSleep` is covered by `transition-test.ps1`.

## Engine evidence

The source notes beside `FixCryPhysics` trace the failure to two defects in CryPhysics 1.2.1 x64. [GameDll.cpp](../../Code/GameDll.cpp)

1. `ae_joint::ae_joint` leaves `rotaxes` and `quat` uninitialized. A `CArticulatedEntity::Step` shorter than 1 ms can return before calculating the axes. `RegisterContacts` then consumes the uninitialized axes and produces `NaN` velocities and bounds.
2. `CPhysicalWorld::GetEntitiesInBox` checks its cached query with a floating-point comparison that omits the unordered case. The `NaN` bounds can match a stale `CheckAreas` entry, so the physics scheduler treats a `CPhysArea` as a `CPhysicalEntity`.

## Startup checks

`FixCryPhysics` checks the expected binary bytes for each patch. The joint patch initializes the quaternion and axes to identity. The query patch rejects unordered comparisons as cache misses. Check the server and client startup logs for `CryPhysics fixes applied`. `CryPhysics fixes partial/skipped` reports each patch's application status, and `CryPhysics fixes skipped` means the DLL was unavailable. These messages record patch application status.
