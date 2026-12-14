# Reconstruction milestones

Keep each behavioral change independently switchable or committable. Compare like-for-like runs against the preceding build and preserve the audit baseline. Keep archival evidence and game fixtures out of the engine’s decision path.

| Milestone | Acceptance evidence |
|---|---|
| 1. Historical evidence and diagnostics | Inventory primary publications and surviving log fragments. Distinguish played move, iteration leader and inferred depth. Preserve a versioned baseline and reproducible report. |
| 2. Opening preparation | Curated repertoire, override and independently derived statistical book with checksummed inputs. Restrict search offsets to current root candidates. Audit automatic versus searched decisions and prove corpus separation from validation. |
| 3. Root evaluation generator | Generate a reproducible per-root image once, share it across workers and chip jobs, and expose its identity. Separate static values from dynamic board-dependent tables. Original parameter contents need independent evidence. |
| 4. ASIC | Model move arbitration and specialized generation, fast/slow thresholds, hardware repetition, parameterized quiescence and endgame assertions. Verify against independent cases and characterize modeled work by operation. |
| 5. Host search | Implement and test expectation-dependent forcedness, delayed paired credits, threat and influence tests, and envelope reuse. Original thresholds remain uncertain. Compare at overlapping published iterations. |
| 6. SP scheduling | Reconstruct centralized master/worker ownership, split policies, per-node chip queues and abort/resplit. Make timing assumptions explicit and compare quiet and forcing search workloads. |
| 7. Match state and time | Distinguish UCI session behavior from historical clock and match policy. Check predicted reply, ponder hit/miss and both time targets. Match-time operator decisions require records. |
| 8. Calibration | Choose parameter ranges from evidence and synthetic fixtures. Freeze them before held-out testing. Report match, Junior, earlier hardware, tactical and timing measurements separately. |

## Current coverage

The reconstructed host can now dispatch sixth-rank pawn, multiple or pinned hung, and consecutive hung extensions. Their individual match settings and the exact chip detectors remain open. [Extension evidence](RESEARCH.md#chip-extension-controls)

The baseline and audit are versioned. Use `git --git-dir=.neoblue-history --work-tree=. log --oneline` from the workspace. The separate metadata directory was used because the managed workspace reserves `.git` as read-only.

1. **Evidence baseline.** Primary-source audit and both IBM log variants for all six games. The new importer verifies every ply against IBM's PGNs and stores the log events alongside each full move history. Ranked move agreement, PV comparison, depth sensitivity, book attribution and repeatability form the validation baseline. Some original trace field meanings remain unresolved. [Milestone 1 report](MILESTONE-1.md)
2. **Opening reconstruction and validation.** The curated profile, operator override and independently derived GM extended book are separately configurable and traceable. Published decisions from both Game 2 examples are measured by source on full move histories. IBM's original preparation, corpus and numerical selection formula remain open. [Milestone 2 report](MILESTONE-2.md)
3. **Evaluation reconstruction and validation.** One immutable image describes the 54 logical registers and 8,096 table entries. The fast and slow profile exposes root parameters and leaf contributions, with paired comparisons to original static evaluations. Physical register addresses, per-game weights, and circuit-accurate indexing remain open. [Milestone 3 report](MILESTONE-3.md)
4. **Functional ASIC reconstruction.** A standalone chip executable exposes configuration writes, generation modes and minimum-window jobs. Experimental UCI dispatch shares the core. The exact pruning mask, hardware register encodings, additional ROMs and physical timing remain open. [Milestone 4 report](MILESTONE-4.md)
5. **Host reconstruction and structural validation.** The searchable profile implements fractional delayed credit, graded offset tests, threat and influence evidence, a history-aware table, envelope reuse, no-progress and ASIC handoffs. The historical credit schedule, exact windows and deeper trace matching remain open. [Milestone 5 report](MILESTONE-5.md)
6. **Virtual SP cluster and structural validation.** Optional discrete-event model with 30 SP nodes, 480 chip lanes, root and interior splits, bounded queues, cancellation, and simulated operation time. Exact split heuristics, command latencies and sustained full-system timing remain open. [Milestone 6 report](MILESTONE-6.md)
7. **Persistent match control and archival replay.** Implements per-side controls, clock observations, committed history, ponder continuation, and per-game book selection. Measures these features across the six archived games. Original operator decisions and exact private game settings remain open. [Milestone 7 report](MILESTONE-7.md)
8. **Bounded inverse reconstruction and 2.0 release.** Screens evaluation and search settings on Games 1–4, freezes candidates for Games 5–6, and runs independent period positions and structural ablations. Retains conservative settings after the held-out fit regresses. Exact IBM values and full-machine scheduling telemetry remain unrecovered. [Milestone 8 report](MILESTONE-8.md)

The experimental evaluation and score profiles now connect rook-file pressure to castling-aware king safety and carry draw and endgame tie-breaks across the host and ASIC boundary. Exact numerical weights and raw hardware score codes remain open. [Evidence](RESEARCH.md#evaluation-interactions-and-two-part-scores) · [Paired benchmark](BENCHMARKS.md#evaluation-and-score-experiment)

The pregame review tool now produces a searched repertoire from independent period lines. The optional endgame pack adds separate four- and five-piece software probes and chip draw assertions, with six-piece host imports supported. The original reviewed repertoire, exact ROM bits and full disk coverage remain open. [Endgame evidence](RESEARCH.md#endgame-databases-and-chip-roms) · [Opening evidence](RESEARCH.md#pregame-repertoire-review)

## Next controlled search experiment

Use [the sibling-position study](AGREEMENT.md) to test quiet decisions on unplayed IBM ponder branches before and after the host handoff. Keep early leader agreement separate from final decisions.

[The completed boundary study](BOUNDARY.md) found no credit cash events on its completed iterations. Next test forced single replies and repeated forcing paths through the host handoff.

[Forced-reply testing](FORCED.md) now covers synthetic single responses, repeated credit and the four-ply boundary. The remaining Junior discrepancy is excessive combined depth even when no forced reply activates.

[Search-start priorities](SEARCH-STARTS.md) include safe continuation hints across turns, separate opponent forecasts and measured worker occupancy.

## [Persistent search memory](MEMORY.md)

Implemented move hints and optional higher restarts. Next measure clock-limited starts and natural prediction hits at deeper budgets.

## Sleepwalker 2.2.0

Shipped named-profile preparation, chip extensions, legal search memory and speculative book replies. Next measure full clock-limited ponder misses and the distribution of restart depths. Keep the sole-reply experiments off by default pending stronger evidence.
