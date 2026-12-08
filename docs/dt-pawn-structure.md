# Deep Thought pawn-structure conversion

Companion to [the ancestor-prior mapping](dt-ancestor-prior.md). Source:
`eval.c` / `eval.h` / `ev_fit.h` and `USO.par` from Tim Mann's Deep
Thought tuning release. Test harness: `tools/dt_pawn_test.py`.

## How DT computes pawn structure (`pawneval` in eval.c)

DT builds two 8,192-entry pawn tables (white/black) indexed by a 13-bit
per-file descriptor: `pmap` (own pawns on the file, ranks 2–6, 5 bits),
`padjmap` (bitmap of pawns on adjacent files, ranks 2–5), `popp` (1 if
**no enemy pawn on the file**), and the file number. Every term below is
a penalty **subtracted once per file** whose descriptor matches — not
per pawn. The black table stores the negated value, so one parameter set
serves both sides.

- `pcount` = pawns on the file (1, 2, or ≥3). `isolated` = `padjmap == 0`.
  "Open" below means `popp` set (no enemy pawn on the file); "Closed"
  means an enemy pawn is present on the file.
- Exactly-1 + isolated → `SingleIso{Open,Closed}`. A single **non-isolated**
  pawn pays nothing — DT has no standalone isolated-pawn penalty.
- Exactly-2: isolated → `DoubleIso{Open,Closed}`, otherwise
  `Double{Open,Closed}`. Doubled-and-isolated is one combined term, not
  a sum of two penalties.
- ≥3: `Triple{,Iso}{Open,Closed}`, same pattern.
- `backward(index)`: `popp` set **and** a precomputed `back[pmap][padjmap]`
  table says the file's pawn configuration is backward. Added on top of
  the count term, once per file. DT backward pawns exist only on open
  files by construction.
- `No{Rook,Knight,Bishop}Pawn`: penalties when the pawn shelter in front
  of a castled king is missing specific files (h/g/f or a/b/c). These are
  king-shelter terms, not pawn structure; listed for completeness.

Material scaling: each feature is `X1 * material/62 + X0`, where
`material` counts **non-pawn material only** (Q=9, R=5, B=N=3, both
sides; the starting position is exactly 62). Passed pawns (`ppeval`) use
a separate formula, below.

Unit conversion follows the material-prior anchor: every table passes
through the same `<<8` accumulation and `unscale` (/4096), and the pawn
base register 2208 corresponds to 100 cp, so **cp = raw / 22.08**.

## Conversion table (penalties in cp; negative = a bonus)

| DT feature | full mat. | half | quarter | NeoBlue counterpart |
|---|---:|---:|---:|---|
| SingleIsoOpen (1, 183) | 8.33 | 8.31 | 8.30 | isolatedPawn (part) |
| SingleIsoClosed (−121, 109) | −0.54 | 2.20 | 3.57 | isolatedPawn (part) |
| DoubleOpen (−59, 421) | 16.39 | 17.73 | 18.40 | doubledPawn |
| DoubleClosed (−193, 465) | 12.32 | 16.69 | 18.87 | doubledPawn |
| DoubleIsoOpen (−47, 690) | 29.12 | 30.19 | 30.72 | doubled + isolated |
| DoubleIsoClosed (−237, 668) | 19.52 | 24.89 | 27.57 | doubled + isolated |
| TripleOpen (−480, 1280) | 36.23 | 47.10 | 52.54 | — none — |
| TripleClosed (−640, 1280) | 28.99 | 43.48 | 50.72 | — none — |
| TripleIsoOpen (−512, 2048) | 69.57 | 81.16 | 86.96 | — none — |
| TripleIsoClosed (−1024, 2048) | 46.38 | 69.57 | 81.16 | — none — |
| Backward (135, 64) | 9.01 | 5.96 | 4.43 | backwardPawn |
| NoKnightPawn (358, 0) | 16.21 | 8.11 | 4.05 | — shelter, not structure — |
| NoBishopPawn (71, 0) | 3.22 | 1.61 | 0.80 | — shelter — |
| NoRookPawn (179, −114) | 2.94 | −1.11 | −3.14 | — shelter — |

Notes on the shapes: the doubled/isolated penalties are dominated by
their `X0` constants and *grow* slightly as material drops (negative
`X1`); Backward is the opposite (positive `X1`, worth ~9 cp with full
material, ~4.4 in sparse endgames). SingleIsoClosed is ≈0 at full
material — a least-squares artifact or a real judgment that an isolated
pawn facing an enemy pawn on its file is not yet a weakness while
pieces remain; either way it does not transplant into a single flat
NeoBlue number.

## Passed pawns: a different formula entirely

DT has **no flat passed-pawn bonus**. The passed-pawn table pays, once
per file, for the **most advanced** pawn on the file:

    bonus = C(material) * gradient[advancement] + centrality term
    C(m)  = 39 − 16m − 8m²   (raw units, m = material/62)
    gradient = 1, 2, 4, 8, 20, 40  for advancement levels 0–5
               (most-advanced pawn on relative ranks 2–7; the level-5
               entry also feeds 7th-rank pawns through the piece table)

Converted bonus (cp) for the most advanced pawn, before the small
centrality add-on (≤ ~4 cp for central files at full material, ≈0 at
half material):

| material | adv 0 | 1 | 2 | 3 | 4 | 5 |
|---|---:|---:|---:|---:|---:|---:|
| full | 0.68 | 1.36 | 2.72 | 5.43 | 13.59 | 27.17 |
| half | 1.31 | 2.63 | 5.25 | 10.51 | 26.27 | 52.54 |
| quarter | 1.56 | 3.12 | 6.25 | 12.50 | 31.25 | 62.50 |

The curve is multiplicative (doubling per rank, then ×2.5 steps) and
*steepens as material falls* — the opposite emphasis from a flat bonus.
NeoBlue's linear `passedPawn + rank * passedAdvance / 2` (chip table)
cannot reproduce the shape; a least-squares fit at half material gives
intercept −8.1 (clamped to 0) with slope 11.6, or intercept 0 with
slope 7.1. The test arm uses **Passed Pawn = 0, Passed Advance = 7**.

## What resisted conversion

- **pawnAdvance**: DT's pawn advancement value lives inside `PawnPlace`,
  a 72-slice table over (material × advancement × centrality). The
  `USO.par` dump for it is fit-mode accumulator data, not the runtime
  table, so no per-rank gradient can be separated without running the
  original fit code. No conversion attempted.
- **pawnMajority**: no DT counterpart exists. DT simply has no
  wing-majority term; NeoBlue's is a modern invention.
- **Triple terms**: NeoBlue charges linearly per extra pawn
  (`(count−1) * doubledPawn`); DT's separate triple penalties (up to
  ~87 cp for tripled-isolated-open) have no NeoBlue knob.
- **PawnValue1 (−160, scaled by own pawn count / 8)**: DT pawns get
  cheaper the more of them you have (−7.3 cp per pawn at 8 pawns). No
  NeoBlue counterpart.
- **No{Pawn} shelter terms**: king-safety family; NeoBlue's flat
  per-shelter-pawn `kingShelter` is a different mechanism.

## Test (2026-12-08, Linux build, 227 IBM static evaluations)

Arms change only the named UCI options; material and everything else
stay at NeoBlue defaults. Flat conversions use the half-material point,
averaging DT's open/closed variants where NeoBlue cannot distinguish
them (doubled 17, isolated 5, backward 6).

| Arm | Legacy MAE | Chip MAE | Chip bias |
|---|---:|---:|---:|
| NeoBlue defaults | 41.99 | 40.56 | −2.26 |
| DT structure only (dbl 17, iso 5, bwd 6) | 44.22 | 42.22 | −3.09 |
| DT passed only (passed 0, adv 7) | 39.77 | **37.38** | −2.35 |
| DT full pawn family | 41.36 | 38.67 | −3.19 |

Reading:

1. **The passed-pawn conversion is a clear win** — chip MAE 40.56 →
   37.38, larger than the material-prior gain (39.74), and it improves
   the legacy evaluator too (41.99 → 39.77). IBM's 1997 evaluations
   apparently also price passed pawns as ~nothing until they advance,
   then steep — DT's shape, not the modern flat 18 + 3/rank.
2. **The structure conversions hurt** (chip 40.56 → 42.22 alone; they
   drag the full arm back to 38.67). Likely causes, in order: DT's
   penalties are per-file events while NeoBlue's detectors fire on
   different event sets (NeoBlue charges isolation on doubled files
   too, where DT's combined terms are far larger; NeoBlue's backward
   detector is per-pawn and not open-file-gated); and the three terms
   were changed together, so the arm cannot attribute the damage among
   doubled 14→17, isolated 12→5, backward 8→6.
3. Nothing here was fitted to the 227 scores — every number comes from
   the 1988 parameter set — but 227 middlegame roots contain few
   extreme structures, so the triple/shelter terms are effectively
   untested by this cohort.

## Recommendation

Adopt the passed-pawn shape (Passed Pawn 0, Passed Advance 7) as a
research profile for the chip evaluator, pending cohort validation on
1996 / Deep Blue Jr. games. Do **not** adopt the flat structure
conversions; if the structure family is revisited, port DT's per-file
combined terms (especially DoubleIso and the triples) as actual
detector logic rather than rescaling NeoBlue's per-pawn knobs.
