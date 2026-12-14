# Pondering and the hardware boundary

## Decision

Keep 2.0.2 behavior as the control. The pin experiment is available through the CMake option NEOBLUE_PIN_TRIAL, off by default. The quiet-check ablation is a diagnostic. Neither experiment warrants a change to the playing profiles. The [prior agreement study](AGREEMENT.md) used different book and extension settings for its 114/260 result. The relevant book-off reconstructed control here is 90/260.

## Does the chip overvalue pins?

[Campbell, Hoane and Hsu, Appendix A](https://www.sjeng.org/ftp/deepblue.pdf#page=27) document a table conditioned on pin strength and pressure. The table contents and bit assignments are unavailable. The control uses gross attacking pressure and gives a defended flag an index bit that the generated table never reads. On quiet sibling positions from the [IBM transcripts](data/ibm-1997-archive.json), subtracting just the reported pin-table contribution reduced total absolute difference by 64 points in games 1–4 but increased it by 10 in games 5–6. This screening step ignores downstream interactions, including opposite bishop scaling. Several sibling changes come from repeated predictions of the same pawn advance in game 3. They count as distinct turns but supply correlated evidence.

The experimental build tests two related inferences together. Use the chip's existing attack and defense pressure difference with saturation at 0–3. Ignore relative pins when the protected anchor is defended and cheaper than the pinner. This geometric approximation does not test actual legal recaptures. It leaves the table weights, absolute king-pin detection, search policy and input books alone. The synthetic test checks defender, color and extra-attacker effects. No target moves are used for evaluation.

| Mean absolute error in change of static score | Control | Trial |
|---|---:|---:|
| Quiet, games 1–4 (52) | 12.69 | 11.50 |
| Quiet, games 5–6 (19) | 15.68 | 16.05 |
| All quiet (71) | 13.49 | 12.72 |
| Remaining pairs (11) | 51.09 | 53.91 |
| All pairs (82) | 18.54 | 18.24 |

Report the two splits as transfer checks. Both were visible during screening. The chip trial improved 11 quiet pairs and worsened five. It worsened four other pairs and improved none of those. Full depth-three book-off replay changed rematch agreement from 90 to 91 (six gains, five losses) and Junior from 29 to 33 (four gains, zero losses). The rematch gain vanishes without game 3. All 20 Windows tests passed with the trial enabled. The CMake option build reproduced all 82 sibling records of the compiler-define trial.

## What happens when the host searches further?

For each rematch game take the quiet pairs at indices floor(n/4) and floor(3n/4) in chronological order, plus the same quantiles of each Junior game's decisions. The two sibling branches differ only in the last opponent move. Start a fresh deterministic process per position with history, one thread, 4 MiB hash, no books, the reconstructed host, chip evaluation, historical interactions and two-part scores. No pondering state or virtual cluster is reused. The samples were chosen by position in the lists, without using move agreement or search cost.

The unplayed target is the last eligible PV leader on the guessed branch before it was abandoned. Exclude provisional rows and timeouts. It represents what IBM considered while pondering, not a played decision. Final move agreement and prediction-branch agreement must remain separate. The following table uses each arm's last completed iteration at a ceiling of six or three million NeoBlue visits.

| Arm | Completed six | Rematch actual | Unplayed prediction | Junior |
|---|---:|---:|---:|---:|
| Control | 18/30 | 4/12 | 7/12 | 4/6 |
| Pin trial | 16/30 | 4/12 | 7/12 | 4/6 |
| Optional mating and singular checks off | 25/30 | 4/12 | 7/12 | 3/6 |

At depth three the control had 3/12, 4/12 and 2/6 respectively. On the same seven unplayed roots completing six in the control, hits progressed 2, 2, 4, 5 over depths three through six. This is a small, completion-selected subset.

The pin trial changed one of 16 common depth-six leaders. Disabling optional quiet checks saved 5,044,256 of 30,446,292 cumulative visits (16.6%) across the 18 common depth-six searches and changed none of their leaders. Captures and required check evasions remained. [Section 5](https://www.sjeng.org/ftp/deepblue.pdf#page=15) documents separate quiescence check budgets. This ablation does not recover IBM's actual settings. Counts are software visits, not historical chip positions.

## The host bottleneck

Across the 18 control roots completing six, cumulative counters at that iteration reported 60 quarters awarded and zero cash events. A higher-budget replay of every third row (10 positions, eight million visits each, request seven) completed six on all ten and seven on only two. Neither completed seven showed a cash event. This measures completed iterations only. The probes and incomplete iteration work cannot be counted as completed results.

[Figure 1 and §4.1](https://www.sjeng.org/ftp/deepblue.pdf#page=11) specify two accounts, quarter-ply granularity and a strict threshold above two plies. NeoBlue gives a sole legal move exactly eight quarters, which by itself cannot purchase an extension. The paper also describes circumstances allowing a full two-ply extension for a sole move but does not specify its complete trigger. The root and its reply belong to different accounts. With a fixed four-ply chip tail at iteration six, neither side normally gets a second software turn before dispatch. The host can redistribute aborted chip jobs, but the resplit node suppresses new credit. A long combined path can therefore come entirely from tactical chip work and redistribution. Aggregate awarded quarters across candidates do not form a balance that can be spent on one line.

This makes a global increase in extension weights a poor test. First distinguish forced single responses, repeated forcing sequences and ordinary positions using synthetic paths. Trace credit before and after each handoff and compare software ply maxima against the two published Junior positions. The current sample does not identify the original credit amounts, and its absence of cash events does not prove the mechanism is broken everywhere.

## Reproduce

Use a stock build and a separate Release build with the trial option enabled. The original trial executable used the equivalent compiler definition. The raw records retain the binary hashes. Substitute the two executable paths for CONTROL and TRIAL below. Use Python 3.12 with chess 1.11.2 from the repository root. Run the [agreement study](AGREEMENT.md) first if its archived control and sibling records are missing.

    cmake -S . -B build-pin -DNEOBLUE_PIN_TRIAL=ON -DCMAKE_BUILD_TYPE=Release
    cmake --build build-pin --config Release
    ctest --test-dir build-pin -C Release --output-on-failure
    python tests/ponder_components.py CONTROL
    python tests/ponder_pairs.py TRIAL data/pin-pairs.json.gz
    python tests/agreement_study.py TRIAL data/pin-replay.json.gz host --retry
    python tests/boundary_study.py CONTROL data/boundary-study.json.gz
    python tests/boundary_study.py CONTROL data/boundary-checks-off.json.gz --no-checks
    python tests/boundary_study.py TRIAL data/boundary-pin.json.gz
    python tests/boundary_study.py CONTROL data/boundary-seven.json.gz --stride 3 --nodes 8000000 --depth 7
    python tests/boundary_report.py

[Static pairs](data/pin-pairs.json.gz) · [Depth-three transfer](data/pin-replay.json.gz) · [Control](data/boundary-study.json.gz) · [Checks off](data/boundary-checks-off.json.gz) · [Pin trial](data/boundary-pin.json.gz) · [Higher budget](data/boundary-seven.json.gz)
