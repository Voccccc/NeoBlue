# Depth-profile diagnostic: where the combined depth actually comes from

Route 3 diagnostic, 2026-12-08. Question: on the two published Deep Blue
Jr. positions, NeoBlue's reconstructed host reaches software (host) depth
maxima of 4–5 plies against IBM's reported 6 and 5, while its combined
(host + chip) depths run 25–38 against Junior's printed ranges of 12–22
and 11–21. The working hypothesis was that the host extension /
dual-credit system fires too often or too cheaply. **The traces refute
that hypothesis. The combined-depth inflation is generated inside the
chip's quiescence search, not by host credit.**

## Reproduction

Command (the frozen Milestone 4 baseline executable is not present in
this workspace, so the current build served as its own baseline arm; the
reconstructed-host arm is the measurement of interest):

```sh
python tests/host_search_benchmark.py ./build/neoblue \
    --baseline ./build/neoblue --output depth-repro.json
# 5,000,000 visits, depth cap 7, Hash 4, Deterministic, books off,
# Chip Evaluation + Experimental ASIC on; full move histories.
```

Reproduced exactly the Milestone 5 figures:

| Position | Iteration | IBM Jr. host / combined | NeoBlue host / main combined |
|---|---:|---:|---:|
| Game 2 move 37 | 6 | 5 / 11–21 | 3 / 25 |
| Game 2 move 37 | 7 | 6 / 12–22 | 4 / 28 |
| Game 5 move 11 | 6 | 5 / 11–21 | 5 / 38 |

Returned moves: Game 2 `f2b6` (Qb6), Game 5 `d8d4` (Qd4) — the same
choices as the frozen reports (Deep Blue played Be4 and h5).

## What the counters say

Cumulative host-trace counters through the final completed iteration:

| Counter | Game 2 (iters 3–7) | Game 5 (iters 3–6) |
|---|---:|---:|
| Quarters awarded | 23 | 3 |
| **Cash events** | **0** | **0** |
| **Quarters spent** | **0** | **0** |
| Offset commands | 341 | 4 |
| Threat tests / awards | 11 / 4 | 1 / 0 |
| Auxiliary visits (structural run, iter 6) | 4,225 | 4,419 |

Three facts follow:

1. **Dual credit never cashes in on either position.** Not one ply of
   the combined depth on these positions was bought by credit. Awards
   are rare (23 and 3 quarters total) and no award ever reached the
   cash-in rule in `host::cash` (`src/host_search.h`: a node consumes
   `ceil((hisCredit − 8) / 4)` plies once the opponent's account exceeds
   8 quarters = the 2-ply threshold). The component fixture verifies
   cash-in works; it simply never fires here.
2. **Offset probes are auxiliary and excluded from main combined
   depth.** Game 2 runs many (341 cumulative; 301 in iteration 7 alone),
   Game 5 almost none (4), yet Game 5 has the *larger* combined depth —
   so offsets cannot explain the inflation either. They cost visits
   (auxiliary visits are only ~4k per run at iteration 6 in the
   structural benchmark, a rounding error against millions of total
   visits).
3. **The combined depth is already present before the host goes
   anywhere.** At iteration 3, with `max_host_ply = 1`, main combined
   depth is already 23 (Game 2) and 21 (Game 5). A single chip command
   issued from host ply 1 produced a 20+-ply chip-internal line.

## The actual mechanism: chip quiescence depth

`main_combined` is raised in `Searcher`'s ASIC dispatch
(`src/main.cpp`, the `asic::execute` PermitVisit callback) with
`absolutePly = plyBase + chip level` for *every* chip visit, including
quiescence visits. The chip's nominal full-search depth is only 4 plies
(`host::ChipDepth`), but its quiescence search (`src/asic.cpp`,
`atLeast` with `depth <= 0`) has **no ply cap of its own**: it is
bounded only by the 64-slot command stack (`asic::StackSlots`, clamped
to `MAX_PLY − ply` for the reconstructed host), the command node limit,
and its move generation — captures, check evasions, quiet checking
moves while mating/singular check budgets remain, and near-repetition
lines. Capture/check chains therefore run 20–35 plies below the
handoff.

Node shares confirm the tail is quiescence, not full search:

| Iteration | Chip quiescence nodes / total nodes |
|---|---:|
| Game 2 iter 7 | 2,494,895 / 2,887,909 (86%) |
| Game 5 iter 6 | 4,696,095 / 4,887,402 (96%) |

The boundary pawn/hung extension (`boundaryExtension` in `asic.cpp`)
can restore one full-search ply at the quiescence boundary, once per
branch, but the default mask is `PawnSeventh` only and it is not the
depth driver; the long tails are ordinary capture/check quiescence
lines. IBM's printed combined ranges (12–22, 11–21) imply the real
chip's quiescence was effectively much shallower — through some mix of
hardware stack limits, node budgets per command, and quiescence move
scope that the published papers do not pin down.

The host-side shortfall is the mirror image: with no credit ever
cashing in, the host has no mechanism active on these positions to
stretch software depth from 4 toward IBM's 6. The two discrepancies
are separate problems sharing one symptom table.

## Sensitivity: Host Credit Percent 75

One bounded sensitivity, as scoped: `Host Credit Percent` 100 → 75,
same benchmark settings, both positions (the 2-ply cash threshold
itself is the compile-time `host::Limit`; no UCI option exposes it).

| Position / iteration | Awarded 100% → 75% | Cash events | Host / combined (both arms) | Move / PV |
|---|---|---|---|---|
| Game 2 iter 6 | 2 → 0 | 0 → 0 | 3 / 25 | unchanged (`g4` line) |
| Game 2 iter 7 | 23 → 9 | 0 → 0 | 4 / 28 | unchanged (`Qb6`) |
| Game 5 iter 6 | 3 → 0 | 0 → 0 | 5 / 38 | unchanged (`Qd4`) |

Reducing awards by 25% shrank the award counters exactly as expected
and changed nothing else — combined depth, host depth, PV and returned
move are identical, because the credit system was never on the
combined-depth path. **Credit tuning cannot close the depth gap on
these positions, in either direction.**

## Conclusions

- Top contributor to combined-depth inflation: **uncapped chip
  quiescence** (capture/check/repetition chains under a 64-ply stack
  limit), measured from ply 1 handoffs and 86–96% quiescence node
  shares — not host credit, not offset probes, not threat tests.
- The next experiment, if pursued, belongs on the chip side: a
  quiescence ply budget or a per-command node budget for the ASIC, and
  a re-measure of the same two positions. Any such change is a
  fidelity judgment about unpublished hardware limits, so it should be
  introduced as a research profile, not a default.
- Host software depth (4–5 vs IBM's 6/5) needs a separate explanation:
  on these traces the host's only depth-stretching mechanism, dual
  credit, is inert — awards are too rare and never cash. Whether IBM's
  awards were larger, its thresholds lower, or its host simply searched
  wider before handing off is not identifiable from these two
  positions alone.

No engine behavior or defaults were changed by this diagnostic.
