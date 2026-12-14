# Persistent search memory

## Evidence and reconstruction

[IBM transcript analysis](SEARCH-STARTS.md) compared 133 hash predictions with usable preceding principal variations. All agreed with the predicted reply. Starting three iterations below the last logged depth, with a minimum of three, explained 106 starts exactly and 122 within one. This relationship is descriptive. The archive does not identify the original cache policy or prove that formula. An interrupted iteration can appear in the IBM log.

NeoBlue snapshots the reconstructed host's 4,096 move-order slots and principal variation after each complete iteration. Only the latest snapshot is eligible, and its move and reply must still agree with the final result. It lives in the engine process for one continuation. The full starting position and move list must match through the engine move and predicted reply. A FEN alone cannot recover prior play. No historical moves or transcript values enter the search.

- **Off** starts fresh. This remains the Custom default.
- **Hints** restores move ordering. The remaining principal variation is replayed on a copy of the board. A legal first move takes priority and provides a fallback if interrupted.
- **Resume** also starts at max(3, completed depth minus 3), capped at the requested depth, when a legal root hint exists. Depth one and two retain normal behavior. Most Faithful (formerly Historical Match) selects Resume.

All scores, bounds, evaluation images and extension credits are computed anew. A prediction can match without a usable root hint. Diagnostics report this as hit=1 with hint=-. The first field gives the starting iteration. A ponder search can read the snapshot, but only ponderhit permits it to replace the snapshot. Infinite, mate and restricted searches bypass this mechanism. A divergent ordinary search, a new game, profile change, Clear Hash or changed Custom search settings clear the prior continuation. There is no disk persistence.

## Paired experiments

Use Python with python-chess from the repository root and replace ENGINE with the executable path.

```
python tests/search_memory.py ENGINE
python tests/memory_study.py ENGINE data/memory-study.json.gz
python tests/memory_pairs.py ENGINE data/memory-pairs.json.gz
```

The [six-game replay](data/memory-study.json.gz) uses one process per game per arm, complete played histories, deterministic reconstructed host, no book, depth three and a 500,000-node ceiling. Off and Resume each scored 90/260 with identical decisions. There were 32 exact continuation matches and zero usable root hints. This control measures shallow search only. It cannot be compared directly with book-enabled scores.

The [deeper probe](data/memory-pairs.json.gz) selects the final three machine turns per game, follows NeoBlue's own first two predicted plies, then compares Resume and Off at depth seven with a 250,000-node ceiling. One root had no reply. Of 17 follow-ups, seven supplied root hints. Across these seven, cumulative nodes at the last completed iteration fell from 959,334 to 926,792 (3.4%). Five improved and two regressed. All 17 reached identical completed depths and decisions. None started above three. This deliberately forces prediction matches and cannot estimate their natural rate. Counts exclude unfinished work and do not measure elapsed time or IBM chip operations.

In the synthetic pawn ending in the regression test, the preceding depth-eight search enabled a restart at five. Off, Hints and Resume reached the same depth-eight move in 70,927, 52,590 and 49,986 nodes respectively. This verifies the mechanism on one example. A gain in historical move agreement remains unproven.
