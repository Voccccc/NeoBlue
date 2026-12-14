# Fidelity register

**Verified** denotes a behavior or configuration explicitly described by a primary source. **Reconstructed** denotes a clean-room implementation based on published behavior, with differences stated. **Speculative** denotes an unsupported numeric setting or mechanism kept visible as an approximation.

| Feature | Evidence classification | Implementation status |
|---|---|---|
| Curated, override and statistical opening layers | Verified behavior, reconstructed repertoire and corpus, speculative numeric constants | Selectable period profiles, operator overrides and an independent, dated GM corpus. Statistical offsets apply once at the current root. Import rejects computer names and exact held-out scores. Diagnostics identify direct decisions by layer. Original book contents, weights and thresholds remain unavailable. [Milestone 2](MILESTONE-2.md) |
| Pregame review of curated lines | Verified workflow, reconstructed approval criteria | Deterministic search reviews every candidate with its line history and exports completed results within a configurable score margin. Original overnight runs and the match team's privately selected lines remain unavailable. |
| Root-only evaluation generator and runtime material scaling | Verified architecture, reconstructed values | The opt-in chip profile shares a logical image of 54 registers and 8,096 table words. It generates static values once and applies material-selected scaling at the leaf. Original weights, physical addresses, and unpublished output lanes remain unrecovered. [Milestone 3](MILESTONE-3.md) |
| Fast and slow evaluation | Verified architecture, reconstructed thresholds | Fast material, placement and pawn-race terms precede slow attack, safety and interaction terms. The opt-in threshold window uses a per-probe slow-term estimate. The filter coefficients, original ROMs and control bits remain unrecovered. |
| Rook files and king safety | Verified feature interaction, reconstructed arithmetic | The opt-in evaluator separates the base file bonus from safety pressure, blends the current square with available castling destinations, and scales the safety terms by remaining material. Original weighting and rounding remain unrecovered. [Evidence](RESEARCH.md#evaluation-interactions-and-two-part-scores) |
| Two-part search scores | Verified score semantics, reconstructed encoding and draw preference | The experimental host and ASIC preserve the primary score and tie-break when comparing bounds. Draws have a zero primary word. The available endgame tables contribute a game-theoretic result and a positional tie-break. The original numeric codes and contempt table contents remain unrecovered. [Evidence](RESEARCH.md#evaluation-interactions-and-two-part-scores) |
| Endgame host probes and chip assertions | Verified split and ROM families, reconstructed coverage | The optional host probes a local WDL index with score tie-breaks. The virtual chip uses the existing KPK model and draw-only records for KRPKR, KQKP and KRKP. Covered records are independently checked. Exact ROM contents and full historical database coverage remain unrecovered. [Evidence](RESEARCH.md#endgame-databases-and-chip-roms) |
| Null-window ASIC, limited depth, host score recovery | Verified architecture, reconstructed numeric interface | Standalone chip jobs return bounds or explicit stop states. Host bisection stays outside the experimental core. Native score codes, physical addresses and cycle behavior remain open. [Milestone 4](MILESTONE-4.md) |
| 32-ply hardware repetition, generation, quiescence and local extensions | Verified feature classes, reconstructed detectors | Experimental chip jobs use a bounded repetition window, legal near-repeat witnesses, attacker/victim arbitration, configurable check budgets, root offsets and first-quiescence extensions. The experimental chip no-progress flag checks reversible displacements against the local command stack. Exact move masks, register bits and ROM patterns remain open. |
| Delayed extensions and dual credit | Verified accounting and feature classes, reconstructed trigger settings | The host swaps and debits quarter-ply accounts, preserves earlier awards, and can carry credit across the ASIC boundary. Graded offsets, influence and threat thresholds use documented mechanisms with reconstructed parameters. An experimental probe profile brings reduced-depth offset tests forward and isolates threat commands from main-search state. [Milestone 5](MILESTONE-5.md) |
| Host windows, order and transposition behavior | Verified architecture, reconstructed details | The opt-in host uses iterative windows, position hints, contextual bounds, and narrow-window no-progress detection. Pass probes supply credit evidence. Match-specific ordering, offset thresholds and some trace field meanings remain open. |
| 30 SP nodes, 480 ASICs and central control | Verified topology, reconstructed scheduler | Optional master/worker discrete-event cluster with one on-deck job per worker, root and interior split points, per-card chip command arbitration, bounds, cancellation, and redistribution. The Historical policy schedules full and reduced offset probes, threat tests, all-fail-low batches and parallel ASIC thresholds. Exact prediction, preemption, nested splits, and service times remain open. [Milestone 6](MILESTONE-6.md) |
| Match clock, history, book selection and ponder | Verified periods and panic conditions, reconstructed policy details | The opt-in controller tracks both period transitions, committed move histories, per-game repertoire selection, and live ponder hits and misses. Serialized clock observations support all six games. Original reserve logic, full opponent clock series, and private selections remain open. [Milestone 7](MILESTONE-7.md) |
| Original feature weights and repertoire choices | Unrecovered | No historical settings inferred from exact-move agreement. IBM's published logs are recovered for all six games. They expose some clock, book and scheduling decisions without supplying the complete machine state. |

[Evidence and audit](RESEARCH.md) · [Detailed implementation notes](docs/fidelity.md)

## Calibration status

Three additional first-quiescence chip controls are available from the reconstructed host. IBM documents the triggers. Their precise detectors and match-time settings remain uncertain, so the switches default to off. [Extension controls](RESEARCH.md#chip-extension-controls)

NeoBlue 2.0 preserves verified mechanics and exposes estimated parameters explicitly. The 24 cp filter passed the training threshold and failed the held-out gate. Selected variants remain research profiles, with no change to the reconstructed or compatibility priors. The evidence does not identify a unique set of evaluation, extension, ordering or scheduling values. [Milestone 8](MILESTONE-8.md)

## Scope of the depth-three result

[Paired experiments](AGREEMENT.md) show that the highest rematch count depends on opening preparation and fails to transfer consistently to Junior. The three additional chip controls are documented capabilities with uncertain match settings.

[The optional pin model](BOUNDARY.md) uses speculative net pressure and geometric defense. Its game-split results are mixed. The check-budget ablation is diagnostic only.

[Host forced replies](FORCED.md) remain experimental. The enabled quiet filter preserves the reconstructed search tree in paired tests.

## [Persistent search memory](MEMORY.md)

Cross-turn prediction is evidenced. The move-only cache, exact history gate and restart formula are reconstructed. Prior numeric bounds are discarded.

## Sleepwalker 2.2.0

IBM logs show book and hash predictions. A unique positive statistical leader is a reconstructed fallback when direct book choices and an existing search line cannot supply a reply. Its bonus never authorizes automatic play. The three extra chip triggers model a sixth-rank passer, multiple or pinned hanging pieces and a piece hanging on consecutive turns. Their exact original thresholds and activation masks remain uncertain. See [chip protocol](MILESTONE-4.md), [search starts](SEARCH-STARTS.md) and [paired evidence](BENCHMARKS.md#sleepwalker-220).
