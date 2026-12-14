# Historical reconstruction benchmarks

## Sleepwalker 2.2.0

[2.1.1 release replay](data/release-211.json.gz) and [2.2.0 release replay](data/release-220.json.gz) use the actual Windows executables, one UCI process per game and profile, full PGN prefixes, no live pondering, depth three and a three-million-node ceiling per turn. These are named presets with books enabled. The legacy 97/260 control disables books and uses different settings.

| Preset and sample | 2.1.1 | 2.2.0 | Gained | Lost |
|---|---:|---:|---:|---:|
| Closest Parity, 1997 rematch | 100/260 | 110/260 | 11 | 1 |
| Most Faithful, 1997 rematch | 106/260 | 114/260 | 11 | 3 |
| Closest Parity, Junior | 35/101 | 37/101 | 2 | 0 |
| Most Faithful, Junior | 34/101 | 32/101 | 1 | 3 |

Closest Parity moved from 8/9 to 12/16 direct book matches and from 92/251 to 98/244 searched matches. Changes to book coverage also change the search cohort. Most Faithful held the same 16 direct choices and 12 matches. Searched matches rose from 94/244 to 102/244. In Game 1 move 21 the new preset returned a legal fallback before finishing depth three. Both versions missed that move. On the 259 mutually completed decisions the comparison is 106 versus 114. All other profile runs completed every decision.

Most Faithful gained 1, 0, 3, 0, 3 and 1 net matches in game order. Its exact move plus predicted reply agreed with 40 then 51 historical pairs out of 254 turns with another machine turn. Both plies must match. This includes changes to the first move. The previous [combined experiment](AGREEMENT.md) reproduced all 361 new Most Faithful decisions without memory. Do not attribute the move gain to memory. The three extra chip extensions have a cost in visits and the Junior result regressed. Junior used different hardware. Both samples informed earlier research and neither establishes general strength or blind accuracy.

[IBM book starts](SEARCH-STARTS.md) give a separate behavioral check. On 59 archived opponent roots the engine produced 36 forecasts. Of those, 31 matched IBM’s guess and 23 matched the reply played. The offline direct-only proxy produced 10 guesses and matched 10 IBM predictions. Actual GUI opportunities depend on the move chosen, existing search line and ponder settings. These misses can cost time. The engine reads no historical game records for play.

From the source root with Python 3.12 and python-chess, substitute paths to the two unpacked releases.

    python tests/release_replay.py OLD data/release-211.json.gz
    python tests/release_replay.py NEW data/release-220.json.gz
    python tests/release_report.py data/release-211.json.gz data/release-220.json.gz
    python tests/book_forecast.py NEW


The frozen search reference is [Milestone 1](MILESTONE-1.md). It adds exhaustive legal-move rankings at depths 2 and 3, an original-log PV comparison, separate book and search cohorts, and a repeated run over all 260 positions.

The tagged baseline recorded 97/260 rematch, 33/101 Junior, 106/287 Deep Blue I, and 38/89 prototype exact matches at completed depth 3, book off. The prototype had one incomplete position. The two Junior depth anchors completed iterations 5 and 4 respectively at five million software visits each. The published comparisons start at iteration 6.

Run `python tests/accuracy_benchmark.py ./neoblue.exe --reference-games --stride 1 --depths 3 --score-depth 3 --book-through 0 --trace-nodes 5000000 --output report.json` for the full software replay. Use `--compare` with a prior report from identical limits. Use `ctest --test-dir <build> --output-on-failure` for legality, protocol and search unit checks.

Report completed depths, candidate comparisons, independently sampled games and operation counts alongside exact moves. Keep clocks, historical chip positions and NeoBlue software visits distinct. [Benchmark guide](docs/accuracy.md)

## Milestone 2 opening preparation

The new opening code reproduced the frozen book-off move, score, PV and software node count in all 260 rematch positions at completed depth 3, with 97/260 exact agreements. The legacy curated default recorded 100/260. The two new books together recorded 110/260, including 12/16 immediate book decisions and 12/18 offset-assisted searches. The 1997 Game 2 replay matched six of eight moves IBM played automatically via NeoBlue search. It assigned neither published Game 2 bonus. The 1996 statistics-only replay matched 6/13 opening turns. [Milestone 2 methodology and Game 2 results](MILESTONE-2.md) · [Full rematch replay](data/milestone-2-match.json.gz)

## Milestone 3 chip evaluation

On 227 paired IBM static evaluations, the mean absolute difference under the White score convention went from 41.99 to 40.56 printed points. On the separate 260-position book-off move replay at depth 3, the reconstructed profile matched 90 moves versus 97 for the default profile. Both cohorts used full game histories. The new evaluator is opt-in. [Milestone 3 results and scope](MILESTONE-3.md) · [Static score report](data/milestone-3-evaluation.json.gz) · [Move replay](data/milestone-3-chip-replay.json.gz)

## Milestone 4 standalone ASIC

The standalone chip completed 29 of 36 commands on the two published Junior positions at its 50,000-visit cap. Seven commands stopped at the cap and returned no bound. Book-off integrated replay at depth 3 reached 91/260 with the experimental ASIC and Milestone 3 evaluation, versus 90/260 with that evaluation and the preceding chip loop. The default recorded 97/260. The benchmark retains the underpromotion scoring discrepancy and the attacking-mask bound disagreement. [Milestone 4 validation](MILESTONE-4.md)

## Milestone 5 host search

At five million visits per published position, the reconstructed host reached iteration 7 on Game 2 move 37 and iteration 6 on Game 5 move 11. Its measured software maxima were 4 and 5 plies, respectively, against IBM's reported 6 and 5. Its main combined depths of 28 and 38 exceeded the printed Junior ranges of 12–22 and 11–21. In the depth-3 rematch replay it matched 89/260 recorded moves and 34/86 original on-clock leaders. [Structural comparison and paired logs](MILESTONE-5.md)

## Builds and matched samples

The independent milestone reports are in `cmake-reference/milestone-{1..8}.json`. Each samples every 16th recorded turn, with 4 MiB hash, deterministic mode, up to 500,000 visits, and depths 1–3. The rematch sample was 9/19 at depth 3 in all builds. The evaluation-image stage changed the Deep Blue I sample from 7/21 to 6/21. That shallow workload does not exercise the host credit or parallel dispatcher at depth.

| Full book-off comparison at depth 3 | Baseline | Reconstruction |
|---|---:|---:|
| May 1997 rematch | 97/260 | 97/260 |
| 1997 Deep Blue Jr. | 33/101 | 33/101 |
| 1996 Deep Blue I | 106/287 | 105/287 |
| 1995 prototype | 38/89 | 38/89 |

One prototype position reached the visit cap before completing depth 3. The two Junior traces again reached iterations 5 and 4 at five million visits. The original IBM full-system logs offer a separate comparison. The importer and benchmark paired 87 on-clock, recognized coordinate PV leaders at completed iteration 3, with 34 agreements. Ponder context and book offsets can still differ between IBM and the deterministic book-off replay.

The curated seed plus optional statistical book matched 29/72 opening turns at depth 3 compared with 22/72 with both off. The pair includes eight direct book agreements and does not measure the statistical book's incremental benefit over the seed.

## Independent sensitivity

Run `python tests/historical_sensitivity.py ./neoblue.exe --output sensitivity.json`. The legal synthetic positions contain no recorded match move targets. The runs observed a five-centipawn score change from the root image, 934 modeled extension visits when the optional opponent-hung rule was enabled, 12 dispatched root jobs with one bound raise in the three-thread case, and a change in credited re-search activity at iteration 8. The expected result is operation-level evidence. None of these fixtures measures historical accuracy by itself.

## Clock fit from original IBM alarms

The estimator uses the remaining clock and moves-to-control from the previous IBM move marker and the first parsed on-clock normal alarm on the next turn. Fit games 1–4, then evaluate games 5–6 without refitting. Median inferred reserves were rounded to 50 seconds in four move ranges ending at 13, 20, 40, and 60. The resulting reserves are 900, 1,050, 1,500 and 1,650 seconds. The cap at half the balance handles short clocks.

| On-clock alarms | Samples | Legacy 10% mean absolute error | Fitted mean absolute error |
|---|---:|---:|---:|
| Games 1–4 used in the fit | 75 | 138.9 s | 42.2 s |
| Held-out games 5–6 | 24 | 131.9 s | 39.9 s |

These errors compare the full normal targets before crediting ponder time. They do not establish IBM's exact reserve algorithm, simulate the panic alarm, or measure playing strength. The raw and cleaned extractors each verified the 260 move markers. [Archive manifest and calibration inputs](data/ibm-1997-archive.json)

Windows CTest passed all nine checks. The Linux build has since been exercised (GCC, CMake Release): the full suite passes 19/19 on Linux, including the six python-chess-dependent tests that skip when python-chess is not installed.

## Milestone 6 virtual cluster

The paired search benchmark holds the book, host and ASIC algorithms fixed and times serial execution, timing instrumentation and full virtual scheduling separately. The two published search positions exercise the deterministic and seeded asynchronous policies. Both policies reproduced their own event summaries on repeat. At Game 2 iteration 6, modeled elapsed time decreased from 382 ms to 280 ms with the same completed PV, while this PC took 12.22 s to run the cluster model versus 7.07 s for the serial engine. Game 5 reached the physical-visit cap during iteration 6 even in the extended eight-million-visit sample. Cluster-off replay matched the frozen Milestone 5 results in all 260 positions. [Milestone 6 validation and reproduction](MILESTONE-6.md) · [Benchmark data](data/milestone-6-cluster.json.gz)

## Milestone 7 historical match controller

Replayed all six games with isolated FENs, complete move histories, persistent state, historical clocks, recorded ponder credit, and deterministic cluster scheduling. Full history changed four of 260 choices. At the same search limit, persisting the controller changed zero choices, clock limits changed 80, ponder credit changed 21, and cluster scheduling changed 113. The compact cap left both profiles without a completed iteration on 97 of the scheduling changes. A separate book-enabled run matched eight of nine direct book choices. The default profile matched all 260 frozen Milestone 6 records. [Method and limits](MILESTONE-7.md) · [Paired data](data/milestone-7-match.json.gz)

## Milestone 8 inverse reconstruction

The capped training sweep favored a 24 cp fast-filter window, with penalized loss 0.49984 against 0.52458. Games 5–6 reversed that ordering. The full two-game holdout scored 23/68 on the prior and 21/68 on both fitted alternatives. The release retains the prior and distributes the two alternatives for research. Default replay matched the frozen result at all 260 positions. [Method and variance](MILESTONE-8.md) · [Calibration data](data/milestone-8-calibration.json.gz)

## Chip no-progress and host extension probe experiment

The comparison enables each option independently and together, with books off and full game histories. The deterministic runs stop at iteration 6 or 1.6 million physical visits for Game 2 move 37 and 5.5 million for Game 5 move 11. Software and main combined plies are measured separately. Auxiliary visits can change the visit budget without contributing to main combined depth. IBM's combined depths are estimates from Junior. [Published search characteristics](https://www.sjeng.org/ftp/deepblue.pdf#page=13)

| Position | Prior and combined host / main depth | Chip-only shortcut count | Prior / experimental offset probes | Prior / experimental awarded quarters |
|---|---:|---:|---:|---:|
| Game 2 move 37 | 3 / 25 | 0 | 40 / 346 | 2 / 5 |
| Game 5 move 11 | 5 / 38 | 1 | 4 / 412 | 3 / 10 |

Game 5's chip-only arm used 195 fewer physical visits after one shortcut. The combined arms reached the same completed moves as their prior arms and cashed no delayed credit. The experiment increased host evidence without closing the depth gap. A depth-seven independent rook fixture produced matching bounds across five thresholds. At threshold 410 the pruning arm fired seven times and reduced visits from 3,145 to 3,110. All 17 Windows tests passed. With the experiment off, the reconstructed build matched all 260 compatibility replay records from v2.0.0. [Paired traces and fixture](data/structural-search-experiment.json.gz)

    python tests/structural_search.py cmake-reference/neoblue.exe --asic cmake-reference/neoblue-asic.exe --jobs 4 --output structural-search.json.gz

## Historical parallel job policy experiment

The matched Junior replays use full move histories, one physical search thread, a 30-node virtual cluster, a four-iteration master warm-up, and a ceiling of iteration 6 or 1.5 million visits. Legacy, Historical deterministic, and seeded Historical asynchronous policies each ran twice. The timing samples are diagnostic. Incomplete iterations can contribute jobs and visits to their final telemetry.

In Game 2 the Legacy policy completed iteration 6. The Historical policy reached the visit cap during iteration 6 and started 165 full-depth offset jobs, of which 95 returned usable results. A supplementary Game 2 run with five master warm-up iterations and a six-million-visit cap completed iteration 6 at 3,737,172 visits. It returned the same move, score and PV as the Legacy run and started 297 full-depth offset jobs. The policies searched different amounts of work under these caps.

On Game 5 the Legacy and Historical deterministic policies finished iterations 5 and 4, respectively. Both returned Qd4. The Historical policy started 38 full-depth offset jobs and completed 20.

Independent tests exercised first-move fail-high, confirmed late fail-high, and expected all-fail-low behavior. An independent scheduler test checked that a mixed evidence wave could report an inconclusive mate probe without counting it as completed. The capped Junior runs primarily expose PV evidence and parallel chip thresholds. The independent fixtures supply coverage for the rarer phases. The 260 cluster-off replay records remained identical to the frozen 2.0 build. All 17 Windows tests passed.

## Evaluation and score experiment

| Test | Previous settings | Experimental settings |
|---|---:|---:|
| Mean absolute static error on 227 IBM evaluations, in printed points | 40.564 | 40.555 |
| Matches among 254 completed depth-3 rematch searches | 87 | 88 |
| Matches from move 13 onward among 183 completed searches | 68 | 68 |

The static test uses the White-score convention and compares the evaluation interaction alone. It changed 25 of the 227 static scores. The move replay used the reconstructed host and chip evaluator in both arms, full move histories, a visit cap of 180,000 per position, 4 MB hash and no book. Both arms completed the same 254 of 260 positions. The only changed move at completed depth 3 was `...Bb4` on Game 5 move 10, which matched the archive. This shallow replay shows little change in move agreement. The two-part ordering was checked separately at adjacent ASIC thresholds for a drawn and a won endgame, and on a threefold repetition with opposing preferences through the UCI host. [Paired records](data/eval-score-interactions.json.gz)

With both options off, all 260 book-off depth-3 records reproduced the frozen v2.0 build at a 500,000-visit limit, including moves, scores, PVs and work counts. All 17 Windows tests passed.

Reproduce the static comparison with `python tests/evaluation_benchmark.py cmake-reference/neoblue.exe --output prior.json.gz` and add `--interactions` with a separate output path for the second arm. Run the move replay with the following command. For the previous settings omit the last two `--option` arguments and choose a separate output path.

```text
python tests/accuracy_benchmark.py cmake-reference/neoblue.exe --stride 1 --depths 3 --score-depth 0 --rank-depth 0 --book-through 0 --nodes 180000 --trace-nodes 1 --match-log-nodes 0 --hash 4 --option "Reconstructed Host=true" --option "Chip Evaluation=true" --option "Historical Evaluation Interactions=true" --option "Historical Two Part Scores=true" --output experiment.json
```

## Pregame review and endgame knowledge

The pregame tool checked 98 candidate moves across the 79 positions in the independent period-theory book. At depth 4 with a 180,000-visit cap and a 35 cp review margin, it approved 83, flagged 11 for review and excluded 4 whose searches did not reach depth 4. Both the reviewed and unreviewed books, each paired with the statistical book, matched 35 of 72 turns through move 12. Game 2 move 4 still played `Ba4`, with the decision switching from the curated book to automatic statistical selection. The paired book-off control matched 22 of those 72 turns. [Validation records](data/endgame-opening-validation.json.gz)

The endgame pack contains 444,433 position records after color and file reflection, including 215,432 chip draw assertions. Independent tests cover the three added chip families, symmetry, controls, separate host and chip outcomes, a decisive lookup after a pawn reset, and the fifty-move guard. A three-piece probe after promotion selects `c8=R` and reports the known win through the two-part score. A checkmate already reached remains a UCI mate score. [Pack manifest](data/period-endgames.json) · [Endgame protocol test](tests/endgame_knowledge.py)

The depth-3 book-off rematch replay with historical endgame knowledge reproduced the preceding paired-score profile on all 260 records. Both completed 254 positions and matched 88 reported moves. The shallow replay reached no positions that activated an endgame lookup, including in Game 4. With both new features off, all 260 default replay records again matched the frozen v2.0 build. All 19 Windows tests passed.

    python tests/sp_benchmark.py cmake-reference/neoblue.exe --profiles cluster-legacy cluster async --depth 6 --visits 1500000 --warmup 4 --repeats 2 --output parallel-search.json

[Raw search and cluster telemetry](data/parallel-search-policy.json.gz)

## Chip extensions and runtime

IBM's Game 2 reference reports a maximum of five software plies and an estimated 11–21 combined plies at iteration six. Enabling all three additional chip extensions brought NeoBlue's software maximum from three to four plies, while combined depth went from 25 to 26. Visits rose from 900,852 to 1,965,534. The choice changed from g4 to Qb6. Deep Blue played Be4. [Published reference](https://www.sjeng.org/ftp/deepblue.pdf#page=13)

Both Game 5 searches completed iteration five under a three-million-visit cap, one iteration short of IBM's first published comparison. Both chose Qd4, while Deep Blue played h5. These experiments used one serial reconstructed host, chip evaluation, no book and a two-megabyte hash. The published depth measurements came from Deep Blue Jr.

Separately, precomputing the existing position keys and reusing move buffers reduced median elapsed time by 17–26% on this Windows machine. Each row compares four alternating runs per build at a 250,000-visit cap, with the additional extension switches off. The comparison used the historical evaluation interactions and two-part scores. Captured moves, scores, PVs, visit counts and simulated scheduling summaries agreed across builds.

| Reference | Execution | Previous median | Optimized median |
|---|---|---:|---:|
| Game 2 | Serial | 1.94 s | 1.53 s |
| Game 2 | Virtual cluster | 2.02 s | 1.67 s |
| Game 5 | Serial | 2.88 s | 2.12 s |
| Game 5 | Virtual cluster | 2.83 s | 2.14 s |

All 36 standalone ASIC probe records matched, including seven visit-limit stops. The default depth-three replay reproduced all 260 frozen records, with 97 matching moves. All 19 Windows tests passed.

With historical evaluation interactions, two-part scores and historical endgames enabled, the book-off depth-three control completed 254 of 260 positions at 180,000 visits each. Enabling all three extra extensions completed 235. On those same 235 positions, agreement rose from 82 to 89, gaining ten matches and losing three. The results support further testing of the switches individually. The exact 1997 settings remain unknown. [Paired replay, timings and depth traces](data/chip-extension-comparison.json.gz)

## Agreement investigation on 2.0.2

[Controlled replay and failed experiments](AGREEMENT.md) reproduce 97/260. Reviewed and statistical books yield 110/260 and 37/101 on Junior. The combined experimental settings yield 114/260 and 32/101 after retrying incomplete searches. The release defaults remain unchanged.

[Host boundary and pin trials](BOUNDARY.md) compare 82 sibling pairs, 361 depth-three decisions and three deeper arms on the same 30 roots, followed by ten higher-budget searches.

[Forced replies and quiet filtering](FORCED.md) preserve the 361 shallow reconstructed records with filtering enabled. The host experiment activated on one sampled root and cost one completed iteration.

## [Persistent search memory](MEMORY.md)

Both no-book depth-three arms scored 90/260. Seven deeper predicted continuations with legal hints took 3.4% fewer nodes in aggregate through their last completed iterations. Decisions were unchanged.
