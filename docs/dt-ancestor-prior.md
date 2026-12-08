# Deep Thought ancestor prior: first mapping and test

Companion to [the archival inventory](archival-sources.md). Source: Tim
Mann's release of the Deep Thought evaluation tuning program
(https://www.tim-mann.org/DT_eval_tune.tar.gz), which contains Murray
Campbell's original `eval.c` and five parameter files. `USO.par` is
described in the release as the tabelized US Open 1988 parameter set
("bug fixed").

## How DT parameters work

Each named feature has two registers: `X1`, scaled by remaining material
(`X1 * material / 62`), and `X0`, a constant. The hardware tables (four
8,192-entry pawn tables, a 2,048-entry rook table, a 1,024-entry
piece-placement table) are *generated* from the ~89 base parameters at the
root — the same generator architecture NeoBlue reconstructs for Deep
Blue, one hardware generation earlier.

## Material values: the unit-free mapping

Material registers are marked `off` in `USO.par` (they were not tuned by
the least-squares fit), so these are the team's hand-set 1988 values.
Ratios to the pawn are independent of DT's internal units:

| Piece | DT register | Ratio to pawn | NeoBlue default (pawn=100) | DT scaled (pawn=100) |
|---|---:|---:|---:|---:|
| Pawn | 2208 | 1.00 | 100 | 100 |
| Knight | 6274 | 2.84 | 320 | 284 |
| Bishop | 6528 | 2.96 | 335 | 296 |
| Rook | 10240 | 4.64 | 500 | 464 |
| Queen | 18432 | 8.35 | 975 | 835 |

Deep Thought valued the queen at ~8.3 pawns and the rook at ~4.6 —
materially below the modern conventional values NeoBlue ships with.

## First test (2026-12-08, Linux build)

`tools/dt_prior_test.py` replays the 227 paired IBM static evaluations
from the 1997 archive and reports mean absolute error in printed points,
White perspective. The harness reproduces the published default numbers
exactly (legacy 41.99, chip 40.56), which validates the comparison.

| Arm | Legacy MAE | Chip MAE | Chip bias |
|---|---:|---:|---:|
| NeoBlue defaults | 41.99 | 40.56 | -2.26 |
| DT material ratios only | 41.58 | **39.74** | -1.97 |
| DT material + shelter/rook terms | 41.20 | 39.73 | -1.14 |

Five hand-set 1988 material values, never fitted to any Deep Blue data,
cut the chip evaluator's error by ~0.8 points. The additional mapped
terms (king shelter ~16 cp at full material, rook open ~12, rook seventh
~22, converted at 22.08 raw units per centipawn) added nothing further
on this cohort — the material values carry the gain. This is evidence
the ancestor prior points the right way, not a fitted result: the values
were not tuned on these positions, and 227 scores cannot validate more
than a handful of parameters (see Milestone 8 on identification).

## Mapping candidates not yet converted

DT features with NeoBlue counterparts whose conversion needs the
material-scaling curve resolved per position, or whose sign/table
conventions differ: doubled/isolated pawn table terms (Single/Double/
Triple, Open/Closed), passed-pawn advancement (`PPAdvance` 1553, plus its
placement table), bishop pair (`TwoBishop` 52/-19 — implausibly small
under the naive conversion, so its table path needs reading first),
backward pawns, knight/bishop tropism and centrality, king centrality.
DT has **no mobility term** (a documented deficiency), so NeoBlue's
mobility weight has no ancestor and stays a modern prior.

## Next steps

1. Resolve DT's raw-unit conversion exactly by running the released
   `texam` evaluator on known positions and matching its printed scores.
2. Convert the pawn-structure family next; it is the largest feature
   group in both evaluators.
3. Validate any adopted prior on the untouched 1996 / Deep Blue Jr.
   score cohorts before trusting it on 1997.

## Move-agreement follow-up (2026-12-08)

Static-score gains do not automatically become move gains, so the same
two value sets were replayed at depth 3, book off, 180,000-visit cap
(identical limits for every arm; the frozen canonical run under heavier
limits scores 97/260):

| Configuration | Default values | DT material values |
|---|---:|---:|
| Legacy evaluator (Closest Parity shape) | 95/252 completed | 93/251 |
| Chip evaluator on | 89/252 completed | **91/251** |

The DT prior helps exactly where it should: inside the chip evaluator
it descends from, it improves both static scores (above) and move
agreement (+2). In the unrelated legacy evaluator it costs 2 moves.
Both deltas are within noise for ~250 positions — directionally
consistent, not conclusive — and the DT values remain an experiment,
not a shipped profile. If adopted, they belong to the chip/faithful
configuration, not to Closest Parity.
