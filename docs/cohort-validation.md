# Out-of-sample cohort validation of the Deep Thought ancestor-prior arms

The Deep Thought material values and passed-pawn shape were derived and
measured against 1997 data (IBM's 227 published evaluations and the 1997
rematch replay). Before either could be considered for a profile, both were
replayed against the two cohorts nothing was fitted on: the 1996
Philadelphia match (287 Deep Blue turns) and the 1997 Deep Blue Jr. games
(101 turns).

Method: identical settings to the 1997 shallow replay — depth 3,
180,000-node cap, Hash 4, Deterministic mode, one thread, book off, chip
evaluator on. Full per-position results:
`cohort-validation.json` (research archive).

## Results (exact-move agreement, completed depth-3 positions)

| Arm | 1996 Philadelphia | 1997 Junior | Combined |
| --- | --- | --- | --- |
| Defaults | 112/280 | 30/98 | 142/378 |
| DT material only | 112/279 | 29/97 | 141/376 |
| DT passed-pawn only | 112/280 | 31/96 | 143/376 |
| DT material + passed-pawn | 112/279 | 32/98 | 144/377 |

On ~378 turns the 95% confidence band on a difference is roughly
±4–5 moves. Every difference here (−1, +1, +2) is inside noise.

## Verdict

No DT arm beats the defaults out of sample. The static-evaluation gains
(MAE 40.56 → 39.74 material, → 37.38 passed-pawn shape, measured on IBM's
published evaluations) are real as evaluation measurements but do not
measurably change which moves the chip configuration chooses at depth 3
on unseen games.

Behavior was clean in all arms: 1,552 position analyses, zero crashes,
zero illegal moves, and an identical small set of tactically suspect
disagreements (6 of 173 in 1996, 2 of ~70 on Junior) under defaults and
DT arms alike.

Consequently the DT values are **not** a parity improvement and do not
belong in Closest Parity. Their only justification is archival: they are
Deep Thought's actual 1988 parameters, and any future adoption belongs in
Most Faithful, labeled as provenance rather than performance.
