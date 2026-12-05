# NeoBlue accuracy benchmark

Run the benchmark with Python 3.10 or newer and `python-chess` installed.

```powershell
python tests/accuracy_benchmark.py ./neoblue.exe --output cmake-build/accuracy-baseline.json
```

The default run samples every fourth Deep Blue turn in each game, for 67 positions. It asks for depths 1, 3, and 4 with a 500,000 software-visit limit per search and compares candidate scores at depth 3. Each call receives the full move history. The engine uses Deterministic mode and 4 MiB of hash. Independent game replays use separate engine processes. The two published trace positions get one million visits each.

## What to compare

| Result | What it measures |
|---|---|
| **Exact move agreement** | The fraction of completed iterations whose leading move matches Deep Blue's recorded choice. The report shows attempted and completed counts and repeats the comparison on the positions that completed every requested depth. |
| **Candidate score gap** | NeoBlue's score for its first choice minus its score when forced to search Deep Blue's move at the same nominal depth. Ties, gaps up to 15 cp, larger gaps, mate scores, incomplete searches, and restricted scores that exceed the unrestricted result are reported separately. A tie means equal published UCI scores. |
| **Book coverage** | A paired book-off and book-on run at the same depth on each Deep Blue turn through move 30. Immediate book moves are counted explicitly. Game 2 has documented direct-book, automatic extended-book, and bonus categories. Other games' book provenance is left unknown. |
| **Search traces** | For game 2 before `37.Be4` and game 5 before `11...h5`, compare the host and combined depth at overlapping Deep Blue Jr. iterations. The JSON also keeps the separate full-match leaders where documented. It reports when either historical candidate first leads in NeoBlue. |
| **Independent checks** | Known results for a quiet threefold claim, a rook-pawn fortress, mate in one, and a rook underpromotion that avoids stalemate. Use `--require-behavior-checks` to treat a failure as a regression. |

The visit limit uses NeoBlue's software counts. The Deep Blue Jr. combined-depth figures are estimates, and the benchmark only compares them at matching iteration numbers. The report includes how often host search, chip jobs, threat probes, near draws, and endgame probes were active. Book coverage depends on the supplied sources. Match-move agreement is evidence about this set of positions and is separate from the chess-rule checks and search traces. [IBM system paper, tables 2–3](https://doi.org/10.1016/S0004-3702%2801%2900129-1) · [Campbell on game 2's book](https://s3data.computerhistory.org/chess/knowledge-discovery-in-deep-blue.campbell-murray.1997.acm.062303048.pdf) · [Game 5 match-log excerpt](https://en.chessbase.com/post/komodo-8-deep-blue-revisited-part-three)

## Historical rankings and PVs

`--rank-depth DEPTH` runs a separate book-off search for each legal root move from the full game history. Tied scores have a best and worst possible rank. Top-1/3/5 counts therefore show a lower and upper bound. A ranked position contributes only if every legal candidate completed the requested depth. This diagnostic is distinct from the unrestricted top-one move. The report shows how often the unrestricted leader scored highest under the separate searches.

`--repeat` checks two unrestricted searches for identical completed depths, moves, scores, PVs, diagnostics, and visit counts. Timing and NPS stay outside the reproducibility check. Depth sensitivity compares only positions completing both iterations. Book reporting isolates direct NeoBlue book moves, search with book offsets, and search without offsets, and separates the paths Campbell identifies in the match from unknown historical paths.

`--ibm-telemetry data/ibm-1997-history.json.gz` pairs the replay with the archive. It requires matching played positions, compares the leading move and common PV prefix at overlapping nominal iterations, and omits provisional, timed-out and discarded-ponder scores from that comparison. The JSON also retains the unmerged IBM score and NeoBlue score where paired. The archive work counters remain distinct from software visit counts. [Milestone 1 protocol and audit](../MILESTONE-1.md)

## Reference games by revision

`--reference-games` adds three book-off comparisons. Each uses the same NeoBlue settings and visit caps as the primary replay. Reports retain full replay positions, PGN checksums, per-game counts, the first completed iteration led by the recorded move, candidate score comparisons where requested, and a separate summary from move 13 onward. Move 13 is a reporting cutoff. The engines' actual book exit varied by game.

| Corpus | Coverage | Interpretation |
|---|---|---|
| 1997 Junior | Vallejo Pons game 1, Soltis and Wang. 101 turns. | Contemporary hardware-derived comparison across three opponents. Exhibition clocks and exact chip settings differ or are unknown. [Vallejo score](https://elpais.com/diario/1997/10/08/deportes/876261607_850215.html) · [Soltis contemporary report](https://www.chesscomputeruk.com/SS_71.pdf#page=7) · [Soltis score transcription](https://gambitchessplayer.com/page/3/) · [Wang score and correction](https://theweekinchess.com/html/twic133.html#10) |
| 1996 Deep Blue I | All six Philadelphia games. 287 turns. | Same opponent with a different machine, evaluation and preparation. [US Chess match records](https://uschess.org/archive/results/tnmt/96kdb/index.html) |
| 1995 prototype | Hong Kong rounds 1 and 5, versus Star Socrates and Fritz. 90 turns. | Earlier lineage and contemporary engine opponents. [Contemporary tournament scores](https://chesscomputeruk.com/Computer_Chess_Reports_Vol5_No2_-pgs_1-36-.pdf) |

The replay PGNs are validation fixtures. They are separate from the packaged repertoire. The three additional scores stay independent of each other and of the May 1997 rematch total.

Add `--option "Chip Repetition Lookahead=false"` to isolate the modeled successor-repetition bound added to the 1997 chip. Keep the same executable, positions, and limits to compare that switch. Ordinary repetition adjudication and the score's draw tie-break are independent of this option. This comparison isolates one chip feature inside NeoBlue. The 1996 and 1995 scores are cross-version comparisons against the 1997 implementation.

### Measured behavior

The runs used all reference positions, deterministic single-thread search, a 4 MiB hash, a 500,000-software-visit cap per move, and depth 3 with books off. The table pairs only positions that completed depth 3 in both builds.

| Corpus | Before | After |
|---|---:|---:|
| May 1997 rematch | 95/260 | 97/260 |
| 1997 Junior | 34/101 | 33/101 |
| 1996 Deep Blue I | 104/287 | 106/287 |
| 1995 prototype | 39/89 | 38/89 |

Both additional rematch matches came in the opening. Game 2's `14.Bc2` was in IBM's documented extended-book interval. The Junior comparison from move 13 onward was 29/65 in both builds. One 1995 Fritz position exhausted the cap before completing depth 3 in both builds. [Campbell's extended-book paper](https://s3data.computerhistory.org/chess/knowledge-discovery-in-deep-blue.campbell-murray.1997.acm.062303048.pdf)

Disabling the repetition shortcut preserved every completed depth-3 move and changed the work on five positions. For example, before Deep Blue's 47th move in May 1997 game 4, replay used 15,033 software visits with the shortcut and 27,618 without it. The two published Junior trace positions reached iterations 5 and 4 at five million visits each, below the first historical iteration available for comparison.

## Repeatable runs

Run every Deep Blue turn at depth 3 to compare with the historical 95/260 replay baseline.

```powershell
python tests/accuracy_benchmark.py ./neoblue.exe --stride 1 --depths 3 --score-depth 0 --output cmake-build/accuracy-all-d3.json
```

Use the same PGN, stride, node cap and hash when comparing builds. `--compare` counts gains and losses only on positions where both builds completed the specified iteration.

```powershell
python tests/accuracy_benchmark.py ./neoblue.exe --compare cmake-build/accuracy-baseline.json --output cmake-build/accuracy-current.json
```

Pass `--extended-book PATH` for a book generated from independent pre-match games, and `--override-book PATH` for an override repertoire. Use `--option "Chip Job Nodes=0"` to isolate a search change. Increasing `--nodes` or `--trace-nodes` allows more iterations to complete. The JSON records input hashes, settings, per-position moves and scores, completed iterations, and diagnostic counters.
