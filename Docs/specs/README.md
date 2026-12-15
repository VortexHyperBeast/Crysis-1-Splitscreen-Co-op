# Subsystem Specifications

Write a focused specification before implementing a new subsystem. Read this index first and open only the relevant specs. Keep the behavior contract, server and client responsibilities, edge cases and verification criteria here. Link architectural rationale to [ADRs](../adr/README.md) and engine evidence to the [research index](../Research.md).

Copy [the template](0000-template.md) to the next `NNNN-kebab-case.md` filename and add an index row with the same status as the spec. Keep each spec within 200 lines, 18 KiB and 600 characters per line. Put `## TL;DR` in the first 25 lines, followed by the scope and authority split.

List the new subsystem's repository-relative source directory (such as `Code/<Subsystem>`) or flat source files in the `code` frontmatter list. An `Approved` or `Implemented` spec must claim each new top-level source directory under `Code/`. The existing Levels directory is covered by the live [generator](../Generator.md) document. Record the user's agreed player-facing choices that affect the specification.

## Lifecycle

- `Draft` — Design or engine evidence is under review.
- `Approved` — Passed independent audit and is ready to implement. The spec can name planned code paths.
- `Implemented` — The code exists, verification criteria have passed, and the result passed independent audit.
- `Deprecated` — Replaced or retired.

## Index

| ID | Subsystem | Status | ADRs | Summary |
|---|---|---|---|---|
| [SPEC-0001](0001-campaign-flowgraph-placement.md) | Campaign FlowGraph placement | `Approved` | [ADR-0001](../adr/0001-authoritative-headless-campaign.md) | Existing authority and timing contract for generated campaign and presentation graphs. |
