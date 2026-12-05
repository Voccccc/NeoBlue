# Milestone 1 evidence and discrepancy report

## What was already in place

The primary-source audit, recovery of all twelve IBM full and cleaned logs, initial clock extraction, two published Deep Blue Jr. reference positions, full-history PGN replay, fixed-depth top-one agreement, and recorded-move score comparisons existed before this milestone. This pass leaves the engine source, weights, search policy and executable unchanged. [Original audit](RESEARCH.md)

## Historical dataset

The [historical dataset](data/ibm-1997-history.json.gz) contains 260 decisions in game order, with 44, 45, 47, 56, 49 and 19 per game. The importer validated the move and printed post-move clock against both original log variants. It independently compared all 519 plies and all six results to IBM's published PGNs. Every decision includes the initial board, complete move list up to that turn, and the position used for matching the two log versions.

Each log event retains a source line number. Search rows preserve printed scores, nominal iteration labels, other depth fields, logged time, work-counter labels and rounded values, candidate changes, and the PV text with its replayable legal prefix. Clock and match events include alarms, elapsed fields, guesses, aborts, and the received moves. Separate sections preserve the independently published Deep Blue Jr. depth estimates and Campbell's game 2 book attribution. [Archive manifest](data/ibm-1997-archive.json) · [Technical reference](data/ibm-junior-depths.json) · [Campbell's book report](https://s3data.computerhistory.org/chess/knowledge-discovery-in-deep-blue.campbell-murray.1997.acm.062303048.pdf#page=3)

To regenerate the dataset from the archive, download the three files for each game using the manifest URLs and check their SHA-256 hashes. Supply each group in game order. Existing downloads in this workspace use the names below.

```powershell
$raw = 1..6 | ForEach-Object { "cmake-reference/ibm-game$_-archive-raw.log" }
$clean = 1..6 | ForEach-Object { "cmake-reference/ibm-game$_-clean.log" }
$pgn = 1..6 | ForEach-Object { "cmake-reference/ibm-game$_-match.pgn" }
python tools/import_ibm_logs.py @raw --cleaned @clean --archive-pgn @pgn --output data/ibm-1997-history.json.gz
```

The full and cleaned transcripts are parallel sources. Their events should not be added together. An aborted ponder can emit one last score, so position attribution is tracked separately from when an event is printed. The published three-part depth fields, named counters and certain annotation flags lack a complete legend. Their original labels remain in the data. Displayed counts such as `ni88.91M` are rounded and have no assumed arbitrary mapping to NeoBlue visits. Truncated or ambiguous PVs retain their available text and legal prefix. Some games expose book candidates while pondering without identifying the source of the eventual played move. The actual book-selection categories are available from Campbell for game 2; remaining undocumented decisions stay unknown.

## Frozen baseline

The [baseline JSON](data/milestone-1-baseline.json.gz) includes the engine and input hashes, full per-position results and both exhaustive ranking passes. Git tag `milestone-1-baseline` pins the executable, harness, dataset and report together. The book comparison used the existing curated seed. Each search call had a 500,000 software-visit cap and a 4 MiB hash. Individual archived trace probes had a five-million-visit cap. Repeated unrestricted searches agreed on scores, PVs, visits and diagnostics on all **260/260** positions.

| Book-off benchmark | Depth 1 | Depth 2 | Depth 3 |
|---|---:|---:|---:|
| Unrestricted move agreement | 65/260 | 74/260 | 97/260 |
| Fully ranked positions | — | 260/260 | 252/260 |
| Historical move in top 1 | — | 72–79 | 86–98 |
| Historical move in top 3 | — | 136–143 | 146–157 |
| Historical move in top 5 | — | 183–188 | 175–186 |

Ranges are the certain and possible counts when equal scores straddle the cutoff. The two ranking depths have different completion cohorts. At depth 3 the median gap between the recorded move and the highest separately scored candidate was **5.5 centipawns**. There were 183 completed rows within 15 centipawns, including ties, and 16 with a gap of at least 50 centipawns. Increasing unrestricted depth from 1 to 2 changed 95 leaders, with 19 agreements gained and 10 lost. From 2 to 3 it changed 105 leaders, with 33 gained and 10 lost.

At the same nominal iteration, **34/86** eligible on-clock IBM leaders matched. The common PV prefixes covered **52/174** comparable plies. With the curated book enabled, agreement was **100/260**, compared with **97/260** with it disabled. Three matches came exclusively from enabling the book. NeoBlue's nine immediate book replies matched eight, and its 251 remaining search-only turns matched 92. Within the 26 turns Campbell specifically identified as search after leaving the extended book in game 2, NeoBlue matched six.

To reproduce the measurements, run this once with `--rank-depth 3` and again with `--rank-depth 2`. The two passes were verified to have identical unrestricted and book results before the separate rank data was combined.

```powershell
python tests/accuracy_benchmark.py neoblue.exe --stride 1 --depths 1 2 3 --score-depth 0 --rank-depth 3 --repeat --book-depth 3 --book-through 126 --nodes 500000 --trace-nodes 5000000 --ibm-telemetry data/ibm-1997-history.json.gz --require-behavior-checks --output benchmark.json.gz
```

All ten Windows tests passed, including the archive fixture and the existing UCI and search checks.

## Prioritized discrepancies

| Priority | Discrepancy | Evidence and impact |
|---|---|---|
| 1 | Search coverage, extension depth and chip dispatch | The original two Junior test positions still reach only NeoBlue iterations 5 and 4 under the five-million-visit limits. IBM's published comparison starts at 6. The largest unresolved structural differences are interior split points, chip queues and the graded host extension envelope. Instrument and compare those stages at the same iteration before using exact-move totals to diagnose them. [IBM system paper, §§4–6](https://doi.org/10.1016/S0004-3702%2801%2900129-1) · [Search control paper](https://cdn.aaai.org/Symposia/Spring/1999/SS-99-07/SS99-07-004.pdf) |
| 2 | Evaluation and candidate ordering | IBM's 8,150 adjustable parameters and separate fast/slow ASIC stages exceed NeoBlue's root image and single-stage evaluator. The original settings, including between-game adjustments, are unavailable. The 183 small depth-3 gaps warrant investigating depth and ordering alongside evaluation. The 16 large gaps offer a separate cohort for feature and tactical analysis. [IBM system paper, §7](https://doi.org/10.1016/S0004-3702%2801%2900129-1) · [Hsu’s ASIC account](https://s3data.computerhistory.org/chess/ibms-deep-blue-chess-grandmaster-chips.hsu-fh.1999.ieee.062303055.pdf) |
| 3 | Opening coverage and attribution | The official logs display candidate offsets in ponder and live searches, and Campbell identifies all three decision paths in game 2. The original curated repertoire, per-game selections and full statistical corpus are unavailable. Book-on improvement is measured separately from book-off search. [Campbell's book report](https://s3data.computerhistory.org/chess/knowledge-discovery-in-deep-blue.campbell-murray.1997.acm.062303048.pdf#page=3) |
| 4 | Ponder state and clock | The log records distinct alarms, correct guesses and aborts. NeoBlue models the normal target and grants ponder credit, while the benchmark sends each full game history in a fresh fixed-budget search. Comparisons of played-root PVs exclude canceled guesses. Exact per-search clock logic and cross-move worker state remain unknown. [IBM archived game 2 log](https://web.archive.org/web/20080418224511id_/http://www.research.ibm.com/deepblue/watch/html/game2.log) |
| 5 | Endgame and hardware work accounting | Board-tested rule behavior is available, but the original ROM contents, precise counter meanings and original per-chip timing traces are unavailable. Game 4 is a source-backed endgame lead. [IBM system paper, §8.3](https://doi.org/10.1016/S0004-3702%2801%2900129-1) |
