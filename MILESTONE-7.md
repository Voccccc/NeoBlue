# Milestone 7 historical match controller

Set **Mode** to **1997** and **Historical Match** to **true** to enable persistent match play. The option defaults to false so earlier benchmark profiles and general UCI callers keep their behavior. **Deterministic** remains the reproducible fixed-budget research mode. **Unrestricted** uses the standard UCI depth, time and node controls. Either can still use the separate cluster simulator.

## Clock and search behavior

- The clock starts with two hours per player. Each side independently receives one hour after completing move 40 and thirty minutes after completing move 60, provided it has time left. The final period has no fixed move count. There is no automatic increment. [Official 1997 rules, section 3](https://d1yx3ys82bpsa0.cloudfront.net/chess/acm-brochure-1997-deep-blue-vs-kasparov.062303050.pdf#page=20)
- The normal search target divides the usable balance among moves to the next control after reserving time. The hard target uses roughly one third of the available balance. The reserve uses the prior documented reconstruction fitted on Games 1–4. The final period uses an adjustable GUI moves-to-go input or a reconstructed 30-move planning horizon. [Campbell, Hoane and Hsu, §8.4](https://www.mimuw.edu.pl/~ewama/zsi/deepBlue.pdf#page=23)
- A potential fail-low of the incumbent, a potential fail-high of a challenger, or a decline of at least 15 score points can extend search beyond normal time. Resolving the uncertainty or completing the iteration can return it to the normal stop rule. The hard target still stops search. [Campbell, Hoane and Hsu, §8.4](https://www.mimuw.edu.pl/~ewama/zsi/deepBlue.pdf#page=23)
- Clock checks use wall time in the ordinary engine. When virtual cluster scheduling is enabled they use the master’s virtual elapsed time. A positive **Match Clock Rate** selects a reproducible visit-based clock instead. The visit clock is a research proxy defined in software visits per simulated second. It is independent of historical positions per second.
- A ponder hit continues the same search with its table and completed iterations. It credits ponder work against the normal target and starts the hard target on the player's clock. Stopping an unconfirmed guess keeps its work separate. Actual historical ponder traces expose the time spent and the lower normal allowance on hits. The hard-target treatment is reconstructed. [IBM search-log archive manifest](data/ibm-1997-archive.json)
- The pregame repertoire, extended book, and override are selected from explicit UCI settings at the first playing search and held for that game. Book moves can bypass search. A predicted book move is held until ponder hit. The engine reports book decisions separately from search-based moves. IBM describes pregame repertoire selection and a small override book. Original files and the exact six selections remain unavailable. [Campbell, Hoane and Hsu, §§8.1–8.2](https://www.mimuw.edu.pl/~ewama/zsi/deepBlue.pdf#page=21)

## UCI and archive replay

Send **ucinewgame** at each game boundary. It clears the controller clock, tentative search, and selected game repertoire. **position startpos moves ...** stages the exact game history. A normal playing **go** accepts that history, while **go ponder** treats the position as hypothetical until **ponderhit**. **stop** returns UCI bestmove and does not promote a stopped ponder branch. Use a complete move list to preserve repetitions and castling history. Changing to an unrelated position opens a new branch. A standalone FEN contains only its own recorded position. The diagnostic reports a claimable draw without deciding for the GUI or arbiter.

Use ordinary **go wtime … btime …** to supply authoritative clock balances. The controller debits its confirmed moves when the next authoritative move history arrives. Opponent thinking time requires another observation. A GUI observation takes precedence over any local projection. Standard UCI **movetime** remains a separate explicit limit.

For archive drivers, these extensions keep clock evidence independent of engine moves.

| Command | Behavior |
|---|---|
| matchclock WHITE BLACK | Supply a balance in milliseconds after position and before go or ponderhit. Use -1 for an unavailable balance. |
| matchclock WHITE BLACK NORMAL HARD CREDIT | Also supply targets and a prior ponder credit in milliseconds. Targets belong to the upcoming search or hit. Explicit clocks can reproduce logged allowances without injecting a historical move or PV. |
| matchcommit | Confirm the staged position without searching, such as after the final recorded ply. |
| matchstate | Report game, history, repetition, pending prediction, accepted book moves, ponder counts, control phase and known balances. |

The replay reads the six IBM game records and verifies each recorded move and move prefix against the PGN. It uses the preceding IBM Deep Blue clock marker as a proxy for the next pre-search balance and uses the official initial allocation for move one. The marker at move 40 already includes the period award. The archive does not provide a corresponding complete Kasparov clock series. For the ponder comparison, a recorded hit contributes credit only when the parsed normal-alarm arithmetic independently agrees with the logged credit. The replay uses archived moves to advance the validation board outside the engine. It does not supply them as answer candidates or book entries.

IBM team member Murray Campbell described a timeout fallback defect in Games 1–2 and its correction after Game 2. The original trigger, source and fallback state are unavailable, so NeoBlue uses safe timeout handling throughout. No game-specific evaluation weights, opponent interventions, or move exceptions are applied. [Campbell’s interview](https://www.computerworld.com/article/1680254/twenty-years-after-deep-blue-what-can-ai-do-for-us-2.html)

    python tests/match_controller_replay.py neoblue.exe --depth 4 --visits 15000 --rate 45 --jobs 4 --output match-control.json
    python tests/match_controller_replay.py neoblue.exe --books --depth 1 --visits 1800 --rate 45 --profiles sequential clock ponder --output match-books.json

## Benchmark results

The search ablation processes all 260 Deep Blue turns in each profile. It holds the reconstructed host and ASIC options and the master hash size constant. The replay caps each search at iteration 4 or 15,000 software visits and maps each archival second to 45 software visits. The scheduling arm enables the deterministic SP cluster with a shortened two-iteration warm-up. This compressed experiment exercises the controller. It cannot reproduce the minutes of original full-machine search.

| Change from the preceding profile | Different selected moves | Agreement with the record |
|---|---:|---:|
| Isolated FEN | — | 38/260 |
| Full move history from a fresh state | 4 | 38/260 |
| Persistent sequential state at the same search limit | 0 | 38/260 |
| Historical clock balances and stop policy | 80 | 38/260 |
| Validated recorded ponder credit | 21 | 33/260 |
| Deterministic SP scheduling with equal master table size | 113 | 16/260 |

Two sequential replay positions recurred in the game history. Keeping the controller alive alone changed no moves at matched fixed limits. Clock handling changed the completed depth on 52 positions. The archive contains 113 recorded hits and 108 aborts. Eighty-nine hit turns satisfied the credit check and received credit in the ablation. Those runs replay the credited allowance only. The separate protocol check verifies live ponder search continuation, discard of an incorrect guess, and book behavior on a hit.

Of the 113 changes after enabling cluster scheduling, 97 occurred on turns where neither profile completed an iteration. The agreement numbers are therefore sensitive to the compact visit cap and the first verified candidate. The low-cap sample does not estimate how many historical moves native time controls or the original machine would reproduce.

The separate book-enabled replay made nine immediate reconstructed book choices, of which eight matched the recorded moves. The available IBM logs show five first-period transitions. Protocol tests verify both sides at moves 40 and 60, including the latter boundary that the 1997 games did not reach. All 17 Windows CTest checks passed. With the controller off, all 260 depth-three records matched Milestone 6 exactly, including moves, PVs, scores and visits. Linux remains unverified.

[Full paired results](data/milestone-7-match.json.gz)
