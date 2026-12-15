---
id: SPEC-XXXX
title: Subsystem Name
status: Draft
updated: YYYY-MM-DD
adrs: []
code: []
---

# SPEC-XXXX — Subsystem Name

## TL;DR

Describe the subsystem and its role in campaign co-op in two or three sentences.

## Scope

Define the behavior covered. Record any user-approved player-facing choices that shape this contract.

## Authority Split

| Responsibility | Server | Client | Sync mechanism |
|---|---|---|---|
| Relevant state | … | … | … |

## Engine Behavior & Evidence

Identify the original scripts, FlowGraphs or SDK symbols that establish behavior. Link to findings in the [research index](../Research.md).

## Design & Protocol

Describe the lifecycle and relevant interfaces. List exact RMI names and directions, cvars or FlowGraph ports where applicable.

## Edge Cases & Failure Modes

Cover applicable cases such as join in progress, death and revive, checkpoint reload, level transition, and disconnect or reconnect.

## Verification Criteria

- [ ] Define a reproducible check and the expected evidence for each behavior.
- [ ] For multiplayer behavior, define checks for the headless server and two or more clients.
