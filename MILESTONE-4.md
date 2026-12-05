# Milestone 4 · Functional chess ASIC emulator

## Audit and separation

The frozen Milestone 3 engine already modeled victim/attacker ordering, capture-and-promotion filtering, limited quiescence checks, a pawn extension, single-threshold search and the two-stage evaluator. Its recursive chip loop lived inside the host Searcher. It could use host draw tie scores, whole-game repetition detection, general check and recapture extensions, and software endgame tables. The new `neoblue_asic` library and `neoblue-asic` executable share only position and evaluation code with the host. The default UCI engine continues to use the preceding path for reproducible comparison.

Campbell, Hoane and Hsu distinguish hardware fixed-depth minimum-window search from host iterative deepening, transposition tables and delayed extensions. The standalone loop has a move stack and local path state. The host alone reevaluates a score through repeated commands, schedules work, manages the clock, maintains search tables and makes any synthetic pass used for a host threat test. [System paper, Table 1 and §5](https://www.sjeng.org/ftp/deepblue.pdf#page=7) · [Search Control Methods in Deep Blue](https://cdn.aaai.org/Symposia/Spring/1999/SS-99-07/SS99-07-004.pdf#page=2)

## Chip behavior and evidence

| Feature | Functional implementation and remaining uncertainty |
|---|---|
| Move generation and priority | All legal moves, captures and promotions, checking moves including discoveries, check evasions, and a near-quiescence attacking mask. Repeated selection is reproduced by victim piece and victim square, then least valuable attacker and attacker square. Quiet destinations use centrality. Exact square ties, promotion ordering and the attacking mask are reconstructed. The mask keeps captures, promotions, checks and moves threatening a sufficiently valuable or visibly undefended piece. |
| Minimum-window search and precision | One signed 16-bit threshold. Equality passes. A child is queried at \(1-t\), using wider arithmetic for the endpoint complement. The local score domain uses integer centipawns, bounded static values and a separate mate-distance range. Hsu establishes the datapath width. The original score codes, overflow handling and draw constants remain unrecovered. The host adapter preserves mate-distance ordering and translates its eighth-centipawn ordinary thresholds by rounding upward. |
| Quiescence | Stand pat after the terminal check, followed by captures, promotions and separately budgeted mating or singular quiet checks for each color. Checked positions generate legal evasions. The class tests use king escape squares, the documented contact checks and a reconstructed hung-piece signal. Captures stay in the tactical move set independently of the quiet-check budgets. |
| Local extensions | Root-only singular, binary and trinary offset tests use the command's offset depth and optional threshold. A fallback of full static minus 32 is a model choice. First-quiescence options cover seventh-rank pawns, a reconstructed sixth-rank passer case, multiple or pinned hung pieces, a persistently hung piece on that color's successive turns, and an opponent hung piece. A branch may take one such boundary extension. The exact 1997 enable settings and hung-piece circuit remain unrecovered. |
| Repetition | Up to 32 prior half-moves are compared using position keys. A legal reversible move can establish a near-repetition bound at draw score. Commands can select one prior match, two prior matches or disable the detector. One match is the modeled search-cycle default. This captures the observable equality and legal-continuation behavior without modeling individual displacement cells. |
| Endgame assertions | Separate rule and ROM switches. The modeled ROM path uses the shared KPK win/draw solver and can assert a draw. Winning patterns are reported and left to normal evaluation because the original score codes are unrecovered. Other ROM families and fortress bit patterns also remain open. The debug stalemate option substitutes static evaluation at one ply above quiescence. |
| Fast and slow evaluation | Reuses the shared configuration from Milestone 3. Each command starts a new per-chip estimate of the slow term from observed differences between full and fast scores. A configurable margin allows a fast threshold decision. The default zero margin computes slow evaluation for every static test. The smoothing coefficient, initial estimate and cutoff margin are reconstructed. |
| Limits and counts | A 64-slot move stack, modeled 16-bit score path, 32-ply repetition window, optional software visit budget and a host cancellation callback. Stack and budget failures carry no search bound. The stack depth limit is a model choice. The 17-bit address and 19-bit move buses are described in the protocol version for reference. Logical writes avoid assuming the unpublished physical address map. Visits count emulated search nodes, including offset tests. |

[Hsu's chip paper, Figs. 3–5 and 7–9](https://s3data.computerhistory.org/chess/ibms-deep-blue-chess-grandmaster-chips.hsu-fh.1999.ieee.062303055.pdf#page=7) · [System paper, §§3 and 5](https://www.sjeng.org/ftp/deepblue.pdf#page=14)

## Standalone protocol

Build with CMake, then run `neoblue-asic.exe` on Windows or `neoblue-asic` on Linux. The executable reads one line at a time. Probe controls belong to the command and reset to defaults on each new probe. A `position` command replays moves and uploads a newly generated configuration. Use `board` with the same arguments to change the current position while retaining a previously uploaded image.

```text
version
position startpos moves e2e4 e7e5
config
reg side_to_move 0 5
ram piece_placement 0 76 100
moves checks
probe depth 4 threshold 15 nodes 50000 root_extensions 7 offset_depth 1
quit
```

- `position` and `board` accept `startpos` or `fen` followed by six FEN fields, plus optional `moves` in UCI notation.
- `reg FAMILY BANK RAW` and `ram FAMILY BANK INDEX RAW` write unsigned decimal words with width checks. `config` dumps the logical image. The two 32-bit pawn-family tables retain every raw bit and clamp decoded scalar adder input to the signed 16-bit range pending recovery of their packed fields.
- `moves` accepts `all`, `captures`, `checks`, `evasions` or `attacks`. Capture mode includes promotions.
- `probe` accepts `depth` (0–63), `threshold` (−32768 to 32767), `nodes` (zero for unlimited), `ply` (absolute mate-distance origin), `stack` (1–64), `fast_window` (zero for full static evaluation), `attacks` (0–2 full plies near quiescence below the command root), `offset_depth`, `offset_threshold`, and `root_extensions` (bitmask 1 singular, 2 binary, 4 trinary).
- `local_extensions` uses bits 1 seventh rank, 2 sixth rank, 4 multiple or pinned hung, 8 consecutive hung, and 16 opponent hung. Each check setting accepts 0–15. Use `mating_white`, `mating_black`, `singular_white` and `singular_black`. `rules`, `rom`, `near_repetition`, and `ignore_stalemate` are binary flags. `repeat_matches` accepts 0–2.
- Results report `at_least`, `below`, `node_limit`, `stack_limit`, `cancelled` or `invalid`, with threshold, counters and an optional cutoff witness. Only the first two states represent usable bounds. A cutoff witness shows a line supporting the lower bound rather than an exact-best PV. The synchronous CLI supports visit budgets and the C++ interface also accepts a cancellation callback.

The C++ entry points are in [asic.h](src/asic.h). The host uses `Experimental ASIC=true` to route its chipset commands through this interface and preserves the preceding evaluator for host-side heuristics unless `Chip Evaluation=true` is also selected. `ASIC Attack Plies` opts into the reconstructed attacking mask. `Chip Fast Window` sets the fast decision margin. The experimental defaults use unrestricted legal full-width generation and the complete two-stage evaluation.

## Validation

The core checks the generation modes, exact bounds, mate-distance neighbors, repeatable witnesses, per-side checking budgets, raw writes, pruning filter, exact and near repetitions, both sides of the 32-ply limit, KPK assertions, local extensions, diagnostic counters and the absence of a bound after cancellation or a resource stop. A separate protocol test checks malformed input and persistence of configuration writes.

The historical benchmarks use both published Deep Blue Jr. reference positions with complete game histories. IBM reports host-to-combined depths for the complete Junior system. A standalone ASIC command's threshold, witness and visits are independent measurements and carry no historical chip trace equivalence. [Published Junior depth data](data/ibm-junior-depths.json) · [Standalone probe results](data/milestone-4-asic-reference.json.gz) · [Integrated rematch replay](data/milestone-4-chip-replay.json.gz)

| Standalone reference | Completed commands | Hit 50,000-visit ceiling |
|---|---:|---:|
| 1997 Game 2, move 37 | 18/18 | 0 |
| 1997 Game 5, move 11 | 11/18 | 7 |

Every repeated command returned the same result, witness and counters. The 80-point fast window skipped 140,273 slow evaluations across the reference commands. On Game 5 move 11 at depth 4, the full generator returned a lower bound at zero and the reconstructed two-ply attacking mask returned an upper bound below zero. These outcomes keep the attacking filter opt-in.

The integrated experimental ASIC with the Milestone 3 evaluation matched 91/260 rematch moves at completed depth 3 and with books disabled. The same evaluation with the preceding chip loop matched 90/260. The default reproduced the frozen moves, scores, principal variations and node counts on all 260 positions, including 97 exact historical moves. On the 500,000-visit Junior replay the experimental engine reached completed iteration 4 on each position. The published Junior comparison starts at iteration 6. All 13 Windows CTest checks passed.

The experimental replay passed three of four independent behavior checks. It chose the correct rook underpromotion on the remaining fixture and returned +514 cp at depth 1, while the legacy check expects a mate score. The exact KRK table remains a host-side facility. [Integrated rematch replay and checks](data/milestone-4-chip-replay.json.gz)

```sh
python tests/asic_benchmark.py ./cmake-reference/neoblue-asic.exe --output data/milestone-4-asic-reference.json.gz
python tests/accuracy_benchmark.py ./cmake-reference/neoblue.exe --stride 1 --depths 3 --score-depth 0 --book-through 0 --nodes 500000 --trace-nodes 500000 --hash 4 --jobs 3 --option "Chip Evaluation=true" --option "Experimental ASIC=true" --output data/milestone-4-chip-replay.json.gz
```
