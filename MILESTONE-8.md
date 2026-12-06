# Milestone 8 evidence-constrained calibration

## Frozen evidence

The calibration preserves dual-credit accounting, quarter-ply units, the two-ply cashing threshold, the four-times software limit, and the separation of host and one-bound ASIC searches. It keeps the documented 30-by-16 topology, the nominal 8,000-position handoff, the 1997 match periods and the 15-point panic condition. These architecture constraints are stronger evidence than the 260 moves. [Search Control Methods in Deep Blue](https://cdn.aaai.org/Symposia/Spring/1999/SS-99-07/SS99-07-004.pdf#page=3) · [Deep Blue system paper](https://www.sjeng.org/ftp/deepblue.pdf) · [1997 rules](https://d1yx3ys82bpsa0.cloudfront.net/chess/acm-brochure-1997-deep-blue-vs-kasparov.062303050.pdf#page=20)

The available observations do not identify all 54 registers and 8,096 table words. This study only changes small groups of interpretable parameters already in the model. Existing values are priors. Grid endpoints are engineering bounds for this study, with no claim that IBM used them. [Deep Blue evaluation generator and tuning](https://www.cefns.nau.edu/~edo/Classes/CS470-570_WWW/Readings/Campbell2002.pdf#page=22)

| Unknown | Constraint in the experiment |
|---|---|
| King shelter, king pressure, rook open files and mobility | Sweep one input at a time and reassess selected interactions. Retain the same evaluation feature definitions, root generator and score scale. |
| Fast/slow filter window | Try windows of 24 and 48 centipawns against exhaustive slow evaluation. The filter mechanism is historical and the reconstructed threshold and estimator are uncertain. |
| Host competitiveness and extension awards | Sweep margins of 24, 32 and 40 centipawns and non-absolute derived credits of 75%, 100% and 125%. Preserve absolute forced-move credit and the verified accounting equations. |
| Quiet ordering | Reverse equal-priority quiet ties as a sensitivity check. Preserve hash and capture priorities and the hardware arbitration model. |
| Clock reserve | Fit a single 80–120% multiplier in 5-point steps to the frozen, phase-dependent reserve. Penalize departures from 100%. Preserve the documented panic condition and period awards. |
| SP network and polling | Sweep one-way delay from 20 to 70 μs and poll intervals from 2 to 8 μs around the reconstruction. Hold topology and chip-rate bounds fixed. Retain the prior when the published aggregates cannot distinguish settings. |

## Method

Games 1–4 are the selection cohort. Games 5–6 are a selection holdout. Prior milestones had already examined all six games, so this is a held-out evaluation within this experiment. Full move histories are reconstructed and checked against the archive. The scored holdout sample excludes exact boards seen in training. Independent positions exclude exact rematch boards. The supplementary complete replay includes every turn from Games 5–6. Duplicate static diagnostics for the same game, move and board count once.

The calibration screens signed White-perspective static scores, then evaluates nine candidate configurations using deterministic search. It samples completed on-clock leaders with a legal played-position PV. Each search has iteration ceiling 4 and an 80,000-visit limit. The loss combines static score error (24%), iteration search score error (16%), PV prefix (16%), iteration leader (9%), observed final decision (10%), reciprocal move rank (11%), work-count shape (7%), and reaching the observed iterations (7%). The archived comparison candidates are the printed leader and recorded final move. The engine's rank is measured against each legal alternative at an independent depth-one restricted-root search, with competition ranks for ties. It is a shallow reproducible diagnostic. No complete IBM candidate ranking survives.

The relative work term centers paired log counts per iteration, removing the unknown scale. It uses the positive archived count printed as i, with repeated lines linked within the same root and iteration. Counter scope and rounding remain uncertain. The hardware positions counted by IBM and NeoBlue's software visits remain separate. Late iterations without comparable observed rows are not assigned integer depths from ambiguous slash fields. The published Junior maxima and combined ranges are analyzed separately with software/ASIC depth histograms from NeoBlue. [IBM archive and field provenance](data/ibm-1997-archive.json) · [Junior depth reference tables](https://www.sjeng.org/ftp/deepblue.pdf#page=13)

Component errors are bounded. Missing score, PV and leader comparisons after a visit cap incur loss, so a candidate cannot improve solely by omitting difficult rows. Each changed parameter costs 0.005 in the joint score. Selection requires a training gain of at least 0.01 after the penalty. The selected and alternative profiles are frozen before holdout, which uses a separate deployment gate. The bootstrap resamples whole training games to describe sensitivity to the game mix. Four training games and a bounded hand-designed candidate set can reveal ambiguity without yielding narrow estimates of IBM's exact parameters.

Independent testing samples the 1997 Junior games, the 1996 Deep Blue I match, and the 1995 prototype. Earlier revisions are sensitivity cohorts with different hardware and evaluation. Their moves are never fed into the engine or used to choose the 1997 profile. Synthetic quiet and forcing fixtures exercise virtual scheduling. IBM's published utilization and throughput results have no paired per-command trace, so the simulator's event counts and times cannot identify historical network and polling latencies.

## Results and release decision

The training winner was a 24 cp fast-filter window. It failed the held-out deployment gate, so the release retains the reconstructed priors. Both fitted candidates are distributed as research profiles. Neither changes the default playing profile.

| Metric | Prior | Fast filter 24 | Fast filter 24 plus lower king attack |
|---|---:|---:|---:|
| Penalized training loss | 0.52458 | 0.49984 | 0.50384 |
| Held-out loss | 0.52973 | 0.54583 | 0.53692 |
| Training logged iteration coverage | 38/56 | 45/56 | 45/56 |
| Held-out logged iteration coverage | 18/22 | 18/22 | 18/22 |
| Complete Games 5–6 replay final agreement | 23/68 | 21/68 | 21/68 |
| Complete Games 5–6 replay logged leader agreement | 7/20 | 7/20 | 7/20 |

On the selected training sample, final decisions rose from 9/28 to 10/28, while mean reciprocal rank fell from 0.676 to 0.585. The priority-weighted improvement largely came from completing more paired iterations. The held-out sample's mean reciprocal rank rose from 0.302 to 0.469 on four rankings, while its final decisions fell from 4/11 to 2/11 and the comparable PV prefix declined from 16/64 to 13/64 plies. Static evaluation was unchanged for the filter-only candidate. The modest king-attack change did not lower held-out untrimmed static error. Work-count shape used eight training and three held-out pairs. Those counts have weak power to identify hardware behavior.

The four-game descriptive bootstrap interval for the unpenalized training loss change was approximately −0.058 to −0.007. It conditions on the selected candidate and does not provide a confidence interval for IBM's filter threshold. The complete two-game holdout and independent cohorts give no basis for promoting the filter. Book-off decisions in the independent cohorts went from 3/15 to 3/15 for Junior, 11/30 to 10/30 for Deep Blue I, and 6/10 to 6/10 for the prototype.

At the forcing Game 2 Junior fixture's iteration 6, the prior measured 3 software plies and 25 combined plies. The training winner measured 3 and 26, against IBM's 5 and 11–21. At the quieter Game 5 fixture the prior measured 5 and 38, while the filter measured 5 and 36. Changing the quiet tie order, the competitiveness margin and the award multiplier failed to close the Game 2 depth gap. No tested profile cashed delayed credit in the completed technical sample. The clock sweep retained 100% of the prior reserve, with 42.68 s training and 39.89 s held-out mean absolute error on the selected alarm scope. Alternate polling intervals changed the modeled time and one synthetic forcing decision. The original network and polling parameters remain unidentified.

The default Windows build reproduced all 260 Milestone 7 depth-three replay records, including scores, PVs and visits, and retained 97/260 recorded-move agreement under the same test. All 17 CTest checks passed. A second complete holdout replay at a different worker count produced the same measurement file. Linux runtime verification remains open.

    python tools/research.py validate neoblue.exe --fit-report calibration.json.gz --output holdout.json.gz --jobs 3

[Calibration data and provenance](data/milestone-8-calibration.json.gz) · [Saved profiles](data/neoblue-2.0-profiles.json) · [Release and GUI instructions](RELEASE.md)
