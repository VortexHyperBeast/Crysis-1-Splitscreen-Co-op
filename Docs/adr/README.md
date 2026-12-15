# Architecture Decision Records

Record major architectural choices and why they were made. Use this index to find relevant records. Open superseded or deprecated records when investigating a past decision.

Copy [the template](0000-template.md) to the next `NNNN-kebab-case.md` filename and add an index row with the same status as the record. Keep each ADR within 120 lines, 10 KiB and 600 characters per line. Put `## TL;DR` in the first 25 lines. Link to [evidence](../Research.md) and related [specs](../specs/README.md).

## Lifecycle

- `Proposed` — Awaiting evidence or technical review.
- `Accepted` — Governs current specifications and implementation.
- `Superseded` — Replaced by a newer ADR linked from the record.
- `Deprecated` — No longer applies.

Keep accepted decisions and their rationale intact. Use a new record when replacing a decision and update both records and this index.

## Index

| ID | Title | Status | Summary |
|---|---|---|---|
| [ADR-0001](0001-authoritative-headless-campaign.md) | Authoritative headless campaign | `Accepted` | The dedicated server runs campaign logic. DX10 clients present that state using single-player behaviour as the reference. |
