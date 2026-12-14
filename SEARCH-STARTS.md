# Cross-turn search evidence

The next experiments should measure how a new search begins and what the master assigns to workers. These signals can be validated without rewarding the final move. No engine option, weight or book was changed in this investigation.

## 1. Reuse a continuation across consecutive searches

The [full transcripts and checksums](data/ibm-1997-archive.json) contain 354 iteration starts. Two are initial-position probes between machine startup and reloading the game. Excluding these leaves 193 hash-based predictions, 59 book-based predictions and 100 other starts. These count searches, not distinct turns. Among the hash predictions 175 started above three. Among the other starts 90 began at three.

Pair the hash guess with the preceding turn only if its last usable labelled score has a replayable PV beginning with the move actually played and including the opponent reply. Allow a timeout line, exclude provisional or discarded branches, and require that a ponder branch correspond to the reply actually received. For 133 of 193 hash guesses we could make this comparison. All 133 guesses agreed with the prior PV's second move. This is a substantial selection constraint. The remaining 60 are unknown under this test.

| Predicted nominal start | Games 1–4 (97) | Games 5–6 (36) | All (133) |
|---|---:|---:|---:|
| Always three | 6 | 6 | 12 |
| Always eight | 45 | 7 | 52 |
| Prior logged iteration minus three, minimum three | 78 | 28 | 106 |

The last rule is within one iteration on 122/133. This is a descriptive hypothesis derived from the same archive. The split checks consistency and is not blind validation. The last printed label can include an interrupted iteration. Three explicit timestamp-overflow hash clears precede starts at three (Game 1 line 2920, Game 3 line 3705, Game 5 line 2930). A clear does not explain all resets.

In [Engine::go](src/main.cpp) a ponder hit preserves work within that search, and bestPv already supplies a reply. A new go creates fresh searchers, new tables and an empty previous score. Reconstructed searches normally start at three. The missing transition is from our completed move to the next ponder search. First carry only the engine's own remaining PV as a legal move-order hint when both plies match. Test a higher start separately, keeping an affordable fallback on short clocks. Never import old numeric bounds across changed evaluation images or history. Compare identical visit and clock ceilings, time to a first usable PV, prediction hits, restart depths and final decisions. A cold depth-three benchmark cannot evaluate this feature.

## 2. Use a separate opponent prediction book

All 59 logged book predictions picked the first listed maximum-weight candidate, including 27 multi-candidate cases. The predicted reply occurred 41 times. The original tie rule is unknown. NeoBlue's bookGuess calls the same direct-play logic used for its own move. That requires much more confidence than a speculative prediction.

[Offline comparison](tests/forecast_study.py) on these 59 pre-reply roots uses the existing reviewed and period GM books. It scores answers only after generating the forecast. The direct proxy accepts a unique curated leader or a qualifying automatic statistical choice and abstains on curated ties. The experimental fallback permits a unique positive statistical leader for prediction only. Neither proxy models an existing search PV or all GUI ponder opportunities.

| Proxy | Forecasts | Same as IBM forecast | Same as Kasparov reply |
|---|---:|---:|---:|
| Direct play | 10 | 10 | 6 |
| With statistical fallback | 36 | 31 | 23 |

The fallback reproduced 22 IBM predictions in games 1–4 and 9 in games 5–6. It also made five forecasts different from IBM's and abstained on 23 roots. These are coverage results, not additional matches by NeoBlue. Test only on the opponent's turn and measure time wasted on misses.

## 3. Validate the cluster against actual queue records

[The IBM paper, §6](https://www.sjeng.org/ftp/deepblue.pdf#page=16) describes nominal hardware. [The simulator](src/sp_sim.h) defaults to 30 nodes with 16 chips each. The new parser paired 3,638 printed occupancy vectors with the immediately preceding jobs field. Every vector summed to that field. Each component is 0, 1 or 2. In 2,897 samples all components were two. Game 3 has 27 entries per vector and a maximum of 54 jobs. All five other games have 28 entries and a maximum of 56. Sampling is intermittent and biased toward long iterations. The vectors are consistent with one running and one queued job per worker. They do not measure chip utilization.

[Game 3 lines 599–679](https://web.archive.org/web/20080418224511id_/http://www.research.ibm.com/deepblue/watch/html/game3.log) report 28 resource entries summing to 437. [Game 4 lines 3272–3352](https://web.archive.org/web/20080418224511id_/http://www.research.ibm.com/deepblue/watch/html/game4.log) report 29 summing to 453. Both show 16 devices discovered locally but the enabled list omits device 10. Node 24 reports 12 in both. Treat these as restart snapshots, not proof of match-wide physical totals. Test per-node availability masks and compare queue occupancy at matching search phases before changing timing constants.

## 4. Recover root evaluation and credit semantics

Both restart dumps print initial-position fields for pawn width, open and opposing files, empty regions, closed center, pawn tension, bishop configurations, root material levels 15/15 and mobility reductors 8/16. These are direct evidence for diagnostic variables. Their effects on table generation are unknown. NeoBlue's current mobility table varies by control level and square but lacks an explicit per-side root reductor. Instrument these inputs, then vary one factor at a time on symmetric synthetic boards. Do not halve all mobility scores on this evidence.

The same dumps show MAX_SUBCREDIT=15, MAX_HASH_SUBCR=64, SUBCR_ADJ_STORE=32 and mask(SUBCR_BITS)=63. The new experimental 16-quarter balance is an inferred implementation of the [two-ply extension discussion](https://www.sjeng.org/ftp/deepblue.pdf#page=12). The logs do not establish that MAX_SUBCREDIT limits that balance. Distinguish a move award, an accumulated balance and a stored hash encoding before imposing a cap. Under the existing strict threshold both 15 and 16 buy two plies, leaving different residuals.

## Data integrity and reproduction

The extra startup guesses are at Game 3 line 683 and Game 4 line 3355. The score reloads begin at 720 and 3400. Game 3 line 779 follows manual input after the reload and is counted as another start, even though the older parser still labels it guess. The new analysis excludes the two startup guesses. It leaves the original archive and all previous study results untouched.

    python tests/search_starts.py
    python tests/forecast_study.py

To regenerate the [derived observations](data/search-starts.json.gz) use Python 3.12 and run the following with the six raw logs named as in the historical dataset. The extractor checks every SHA-256 against both the manifest and the dataset. The forecast study requires python-chess.

    python tests/search_starts.py --logs cmake-reference
