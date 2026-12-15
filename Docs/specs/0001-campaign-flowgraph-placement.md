---
id: SPEC-0001
title: Campaign FlowGraph placement
status: Approved
updated: 2026-12-04
adrs: [ADR-0001]
code: [Code/Levels/CoopLevels.cpp, Code/CoopFlow.cpp, Code/CoopRules.cpp, Code/CoopVisibility.cpp]
---

# SPEC-0001 — Campaign FlowGraph placement

## TL;DR

The server runs campaign graphs and owns shared outcomes. Generated client graphs run presentation locally, using each client's movie clock in cutscenes and local inputs for player-specific effects elsewhere. Relay the output of a server-only dependency when a client graph needs it.

## Scope

This specification records existing placement and timing behaviour from the source code. The runtime checks listed below are pending. The [authority decision](../adr/0001-authoritative-headless-campaign.md) explains the process split. See the [generator reference](../Generator.md) for map generation and node conversions, and [Cutscenes](../Cutscenes.md) for sequence playback, visibility, camera, and dialog mechanics.

## Authority Split

| Responsibility | Server | Client | Sync mechanism |
|---|---|---|---|
| Campaign logic and shared world state | Runs the level graph, including mission consequences of scene triggers and tracks | Applies replicated outcomes | Flow events and normal state replication |
| Cutscene playback and triggers | Advances the authoritative sequence timeline and publishes start and stop | Runs `<graph>_Client` for scene visuals and `<graph>_ClientScene` for effects driven by scene tracks | `eFlow_SequenceStart` and `eFlow_SequenceStop` with local playback aligned by `UpdateSceneClock` |
| Local presentation outside cutscenes | Runs any shared dependency and sends the output needed by the client graph | Runs `<graph>_ClientFX` for sounds, screen shakes, screen filters, and their local inputs | `Coop:ClientRelay` for server-owned inputs |

## Engine Behavior & Evidence

- `SplitSceneGraph`, `SplitSceneTimedGraph`, and `SplitClientPresentation` put the three presentation copies in generated `ClientOnly` graphs. [Generator source](../../Code/Levels/CoopLevels.cpp)
- `CCoopPlaySequenceNode` drives `CCoopSceneEvents` on the headless server and publishes the sequence start time. `CCoopClientRelayNode` sends `eFlow_Relay` from `In` on the server and fires `Out` on clients with the matching relay ID. [Flow nodes](../../Code/CoopFlow.cpp)
- A scene effect follows the client's movie cue so the effect and the picture share the same timing after a hitch. `CCoopVisibility::Receive` can defer applying the matching server visibility update until the client's upcoming scene key. [Scene clock](../../Code/CoopRules.cpp) · [Visibility](../../Code/CoopVisibility.cpp)

## Design & Protocol

- Preserve server consumers, including cross-entity edges needed by mission logic. Keep original edges marked `enabled="0"` disabled. If split presentation answers an output the server graph waits for, preserve the server-side cause. For example, `SplitSceneGraph` bridges the `Hidden` or `Shown` output of a moved `Animations:AttachmentControl` from the corresponding `Hide` or `Show` cause so the downstream AI action still fires.
- Put effects driven solely by a cutscene trigger, such as music, audio, or particles, on the local movie clock. A server-timed relay for the same cue can get ahead of the client's movie.
- Move eligible local-player sounds (`Sound:PlaySoundEvent`, `Sound:Dialog`), screen shakes (`Camera:ViewShake`, including earthquakes), and screen filters (`Image:*`, `CrysisFX:PostFX*`) into `_ClientFX`. Relay server-owned cues such as a mission trigger, a token change, or a scene ending from the corresponding server graph output.
- Move a `Math:*`/`Vec3:*` chain over `Entity:EntityPos` of a placed entity or the local player into `_ClientFX` when the client can compute the whole chain. Onslaught's waterfall spray then follows each client's own distance. A server-fed computation stays with the server and relays its output rather than its inputs. Avoid per-frame relays, which flood the reliable channel.

## Edge Cases & Failure Modes

- Keep sequence completion and skip outputs on the server. Skipping applies the final scene state. See [the skip output order](../Cutscenes.md#skipping) for the signals sent to dependent graphs.
- Preserve every connected port of a replacement FlowGraph node. See the [port rule](../Generator.md#node-conversions) for the map-load failure mode.

## Verification Criteria

- Inspect the generated server graph and its `ClientOnly` copies for retained server consumers, original disabled edges, and expected relay endpoints.
- Use [spray-test.ps1](../../scripts/spray-test.ps1) with a headless server and two DX10 clients to check that waterfall spray follows each client's player and walking near the spray generates no per-frame flow stream.
- For cutscene changes, verify that a late client plays effects on its own movie cue and that voting to skip releases the shared state with the expected output order. If there is no matching script, follow the [in-game verification workflow](../Playbooks.md#in-game-verification).
