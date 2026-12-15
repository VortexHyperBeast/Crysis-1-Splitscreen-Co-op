---
id: ADR-0001
title: Authoritative headless campaign
status: Accepted
date: 2026-12-04
supersedes: null
superseded_by: null
specs: [SPEC-0001]
---

# ADR-0001 — Authoritative headless campaign

## TL;DR

Run the single-player campaign on an authoritative dedicated server in a multiplayer session. DX10 clients render and play the effects of server decisions. Use the original single-player behaviour as the reference for rules and engine paths.

## Context & Drivers

Campaign graphs and AI decide shared outcomes such as mission progress, objectives and cutscene events. One authority gives those outcomes to every player, including the player whose client started the server. The dedicated process lacks a local player, camera, HUD, sound, MovieSystem and character animation clips, even though original campaign systems depend on them.

## Decision

The headless server runs campaign FlowGraphs, AI and mission logic. Client presentation uses generated `ClientOnly` graph copies and explicit replication. Use the single-player engine path when the multiplayer path would change campaign behaviour, including damage, frost, difficulty and AI perception.

Apply adaptations in the layer that owns the behaviour so the same solution applies across the campaign. Keep level-specific handling for cases where the original game already behaves differently for that level.

## Evidence

- `CCoopMenu` starts the separate headless process. `CCoopRules` sends presentation events through `ClFlowEvent`. [Menu code](../../Code/CoopMenu.cpp) · [Rules code](../../Code/CoopRules.cpp)
- The map generator creates `ClientOnly` graph copies. [SPEC-0001](../specs/0001-campaign-flowgraph-placement.md) describes the current split. See the subsystem references for concrete headless adaptations. [Generator](../Generator.md) · [AI](../AI.md) · [Cutscenes](../Cutscenes.md)

## Consequences

The server must supply headless counterparts for rules that depend on client capabilities, such as clip-driven AI actions, visibility-dependent AI sleeping and cutscene timeline events. Clients resolve local presentation such as audio and animation from their own rendering state or assets at the appropriate server-driven point. The current process layout and code map are in [Architecture](../Architecture.md).
