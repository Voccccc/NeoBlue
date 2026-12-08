# Validation and benchmark report

Run on the supplied Windows workspace using CMake Release and the available Clang 22 C++17 toolchain (`g++` executable name in the local toolchain). The host CPU model is not recorded, so throughput is not presented as portable. The results describe this clean-room implementation only.

## Automated tests

Latest `ctest --test-dir cmake-build --output-on-failure`:

| Test | Result | Coverage |
|---|---:|---|
| `perft` | Passed | Start position d3: 8,902; Kiwipete d2: 2,039; endgame/en-passant position d3: 2,812; promotion/castling position d2: 264. |
| `search` | Passed | Chip thresholds, exact mate and stalemate, selective quiet mating checks with color-specific budgets, rook contact checks, victim-square arbitration, and TT isolation during singularity verification. |
| `rook_files` | Passed | Paired positions for friendly and hostile pawn levers, fixed and pawn-defended blockers, doubled rooks, file centrality, color symmetry, castling history and material-phase scaling. |
| `search_control` | Passed | Match periods, simulated panic and hard stop conditions, one to three chip-root alternatives, seventh-rank extension, mate threat on passing, chip abort and host resplit, and worker TT imports. |
| `draw_endgame` | Passed | Pinned en passant repetition keys, imminent threefold claim, two-knight material, checkmate at the fifty-move boundary, and three-piece conversions, mates and draws. |
| `uci_protocol` | Passed | UCI handshake, readiness, options, deterministic search, bundled/custom repertoire book loading, 3-thread root split, `searchmoves`, asynchronous `go infinite` then `stop`. |
| `deterministic` | Passed | Two repeated start-position searches at a fixed 50,000-node budget produced matching completed depth/score/node/PV/trace/bestmove data. Wall-time and NPS telemetry are intentionally ignored. |
| `opening_import` | Passed | Pre-match cutoff, partial dates, duplicate games, weighted annotations and variations, and rejection of a match-day cutoff. Uses Python 3.12 with `python-chess`. |
| `accuracy_benchmark` | Passed | End-to-end sampled match replay, book on/off comparison, published trace collection, and independent behavior checks. |

Perft values come from the public reference suite linked in [`research.md`](research.md). Passing perft is move-generation evidence, not playing-strength evidence.

## Accuracy benchmark baseline

The [accuracy benchmark](accuracy.md) recorded 27/67 exact matches at depth 3 in the default sample. The separate full replay completed all 260 positions at depth 3 and matched 95. On the 40 sampled positions that completed every requested depth within 500,000 software visits, agreement was 17/40 at depth 3 and 16/40 at depth 4. Of the 40 sampled depth-3 differences, 23 were tied or within 15 cp in NeoBlue's reported scores.

At depth 1, through move 30, the book comparison matched 35/169 with the book disabled and 42/169 with the bundled seed enabled. The seed supplied nine immediate moves, eight of which matched. All four independent behavior checks passed. At one million software visits, the trace searches completed depth 4 in game 2 and depth 3 in game 5. IBM's Deep Blue Jr. reference starts at iteration 6, so this run had no direct iteration overlap.

## Six-game 1997 score replay

Command: `python tests/match_replay.py ./cmake-build/neoblue.exe --depth 1`

* Six games parsed and all 519 plies were legal in python-chess.
* NeoBlue returned a legal move at all 519 queried historical positions.
* Exact move agreement at depth 1 was 134/519 (25.8%).
* Agreement with Deep Blue was 67/260 (25.8%). Agreement with Kasparov was 67/259 (25.9%).

This is a shallow diagnostic across positions for both players, not a match simulation. It does not show Deep Blue's original search behavior or strength; depth-one agreement is not expected to be high, and many other moves may be equally good. The fixture is a third-party PGN transcription. The engine has no special match-position code and does not use these moves as a book.

Before the rook-file table update, we compared chip search settings at iteration 3. We queried only Deep Blue's turns, preserved game history, disabled the book, and used Deterministic mode with a 4 MiB hash. All 260 positions completed the iteration and returned legal moves in each setting. Prior settings and square arbitration alone each matched 91/260 (35.0%). Selective checks alone and both changes together each matched 96/260 (36.9%). At that iteration, the recorded `37.Be4` and `11...h5` trailed NeoBlue's choices by 10 and 33 centipawns respectively in all four settings.

## Opening preparation, draw and endgame update

Both Windows builds matched **95/260** of Deep Blue's moves at depth 3 with the book disabled, full game history, Deterministic mode, and a 4 MiB hash. The depth-1 replay also retained its previous result across the six games.

In independent test positions, NeoBlue played both sides at depth one and converted KQK in 13 plies, KRK in 21 plies, and KPK in 9 plies. It chose `c8=R` in a separate test where `c8=Q` immediately stalemates. The opening tests exercised override and repertoire priority, strong automatic extended-book moves, search-only bonuses, and the PGN importer. A full pre-match grandmaster corpus was unavailable for this run, so these tests measure the book mechanism and importer.

## Rook-file evaluation on game 2

Using the same book-off settings, preserving the moves and varying only `Deep Blue Rook Files`, agreement at depth 3 went from 11/45 to 12/45. NeoBlue chose `39.Qa7` with the table enabled, matching the recorded move. It also changed its choice on move 30, where both settings disagreed with Deep Blue.

| Depth at White's move 37 | Best with flat bonuses | Be4 gap | Best with table | Be4 gap |
|---:|---|---:|---|---:|
| 3 | `Ra6` | 10 cp | `Ra6` | 8 cp |
| 4 | `Ra6` | 2 cp | `Ra6` | 4 cp |

Each gap compares the unrestricted best move with a separate search of `Be4` as the only root move at the same nominal depth. At 500,000 nodes, the highest completed iterations remained 4 for game 2 and 3 for game 5, with best moves `Ra6` and `Qd4` in both settings.

## Extension, clock and scheduling update

At depth 3, with game history, the book off and a 4 MiB hash in Deterministic mode, both settings matched **95/260** of Deep Blue's moves. The comparison kept the rook-file table enabled on both sides and disabled only `Historical Extensions` and the chip job cap for the baseline.

At one million software nodes per position, the new settings completed iteration 4 in game 2 before `37.Be4`, with five chip aborts and a maximum host depth of three plies. The baseline also completed iteration 4, with a maximum host depth of one ply. In game 5 before `11...h5`, the new settings completed iteration 3 and the baseline completed iteration 4. Both settings chose `Ra6` and `Qd4` respectively at this budget. For the baseline, add `--legacy-extensions --chip-job-nodes 0` to the trace command.

A separate three-thread 1997 run on an independent king-and-pawn position completed depth 6 and returned a legal move. UCI tests also cover normal and hard time allocation and fixed `movetime` after `ponderhit`.

## Published Deep Blue Jr. positions

We compared three chip settings at 500,000 software nodes per position in Deterministic mode with a 4 MiB hash, legacy rook-file bonuses and the book disabled. The first group of columns compares work at a common completed iteration.

| Position | Chip settings | Shared iteration | Max combined ply | Cumulative software nodes | Max completed iteration at budget | Best move at budget |
|---|---|---:|---:|---:|---:|---|
| Game 2, before White's 37th move | Previous ordering, checks off | 4 | 16 | 196,597 | 4 | `a2a6` |
| Game 2 | Square arbitration, checks off | 4 | 16 | 185,211 | 4 | `a2a6` |
| Game 2 | Square arbitration, checks on | 4 | 18 | 195,405 | 4 | `a2a6` |
| Game 5, before Black's 11th move | Previous ordering, checks off | 3 | 19 | 75,760 | 4 | `d8d4` |
| Game 5 | Square arbitration, checks off | 3 | 18 | 77,733 | 3 | `d8d4` |
| Game 5 | Square arbitration, checks on | 3 | 22 | 116,311 | 3 | `d8d4` |

Run `python tests/deep_blue_traces.py ./cmake-build/neoblue.exe --nodes 500000 --legacy-rook-files --legacy-extensions --chip-job-nodes 0` to reproduce the table's checks-on row. To isolate square arbitration, add `--chip-mating-checks 0 --chip-singular-checks 0`. To reproduce the prior settings, also add `--legacy-chip-order`.

### Previous minimum-window build

Command: `python tests/deep_blue_traces.py ./cmake-build/neoblue.exe --nodes 200000`. The script replays the position history, disables the book, and uses Deterministic mode with a 4 MiB hash. Results below are from the last completed iteration on each position.

| Position | Iteration | Max host ply | Max combined ply | Cumulative chip probes | NeoBlue move | Recorded move |
|---|---:|---:|---:|---:|---|---|
| Game 2, before White's 37th move | 4 | 1 | 16 | 328 | `a2a6` | `c2e4` |
| Game 5, before Black's 11th move | 3 | 1 | 19 | 264 | `d8d4` | `h7h5` |

With `--nodes 12000000` per position, the last completed iterations were:

| Position | Iteration | Max host ply | Max combined ply | Cumulative software nodes | Cumulative chip probes | Deep Blue Jr. max software / estimated combined ply |
|---|---:|---:|---:|---:|---:|---|
| Game 2, White to move | 6 | 7 | 21 | 7,481,934 | 1,446 | 5 / 11–21 |
| Game 5, Black to move | 5 | 1 | 24 | 5,356,525 | 390 | No published iteration 5 row |

The published Deep Blue Jr. rows begin at iteration 6. The script displays them beside any overlapping NeoBlue iterations. The paper reports measured software depth and estimates combined depth by simulating the hardware tail. NeoBlue measures both from its own software search visits, including any repeated probes. Each row describes the completed iteration, while the visit and probe counts accumulate over the search. [Campbell, Hoane & Hsu, Tables 2 and 3](https://doi.org/10.1016/S0004-3702%2801%2900129-1)

## Not validated here

No original Deep Blue executable/logs, 1997 chess ASIC, or licensed 1990s reference engine was available. No Crafty/Fritz-era tournament suite, statistically controlled Elo match, exact book test, endgame-tablebase coverage test, or historical node-by-node trace comparison was run. Linux compilation was documented but not executed from the original Windows host; it has since been built and the full CTest suite passes 19/19 on Linux. The remaining items in this list are open validation tasks, not implied successes.
