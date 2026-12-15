# Research Evidence Index

Open the evidence for the relevant subsystem when checking original Crysis behavior, SDK details, binary interfaces, or runtime findings. The [source manifest](../research/sources.json) pins the reference checkouts. See the [architecture overview](Architecture.md) for how the project uses them and the original game archives.

Put new evidence in `Docs/research/<topic>.md` and add one entry here. Identify the source archive, SDK revision or binary examined, and describe how to reproduce or verify the finding. Link to the relevant [ADR](adr/README.md) or [spec](specs/README.md) where applicable. Keep this index within 100 lines, 8 KiB and 600 characters per line.

Temporary handoff trackers can use `specNNNN-progress.md`. Remove the tracker and its index entry when the spec reaches `Implemented`.

## Evidence

| Document | Scope | Summary |
|---|---|---|
| [CryPhysics delayed load](research/cryphysics-delayed-load.md) | CryPhysics 1.2.1 x64 | Short ragdoll steps, unordered cache comparisons and patch application checks |
