# Why the depth-three replay stalls

## What 97 measures

At source revision ed33af754a3ca645b5a421cd71e3b51ddf686a87 the shipped Windows 2.0.2 binary reproduced all 260 frozen depth-three moves, principal variations, scores and visit counts. The result is a regression check on the compatibility search with books disabled. It bypasses the reconstructed host and standalone ASIC. Even with the reconstructed host enabled, a depth-three root move usually leaves a two-ply chip job plus quiescence. The ordinary four-ply chip boundary leaves little opportunity for delayed host credit, offset searches or interior parallel work. Aborted probes can still be split again. See src/main.cpp in historicalHostSearch, dispatchChip and the root iteration loop, and src/host_search.h.

[Campbell, Hoane and Hsu, §§4–6](https://www.sjeng.org/ftp/deepblue.pdf#page=13) describe typical middlegame hardware searches of four or five plies plus quiescence, a null-window interface and optional extensions. Their two published depth tables describe Junior, with estimated combined depths. Neither the table values nor a logged iteration number establishes identical work in NeoBlue. The [1999 search control paper](https://cdn.aaai.org/Symposia/Spring/1999/SS-99-07/SS99-07-004.pdf) motivates separating forced continuations from ordinary decisions. [Campbell's account of preparation](https://s3data.computerhistory.org/chess/knowledge-discovery-in-deep-blue.campbell-murray.1997.acm.062303048.pdf#page=3) distinguishes immediate choices from search bonuses. The available repertoire and statistical corpus differ from IBM's. See [corpus restrictions](MILESTONE-2.md).

## IBM as its own control

Using the [archived logs](data/ibm-1997-archive.json) and [parsed events](data/ibm-1997-history.json.gz), take the last eligible score with a coordinate PV at each nominal iteration. Exclude timeouts, provisional rows and discarded predictions. Include a ponder row only when IBM predicted the actual preceding move. This expands iteration three from 86 on-clock observations to 120 distinct turns. The cleaned version independently exposes 119 of these leaders and agrees on all 119. Both transcripts describe the same games.

| IBM iteration-three leader | NeoBlue chose that leader | NeoBlue chose the eventual move instead | NeoBlue chose neither |
|---|---:|---:|---:|
| Same as played | 32 | — | 40 |
| Different from played | 15 | 8 | 25 |

Of 80 final misses here, 40 were already misses against an IBM leader that survived to the final decision. On 15, NeoBlue actually agreed with IBM early. On 25, all three moves differed. Matching IBM's early leader perfectly would yield 72/120 final hits in this subset. This is a counterfactual diagnostic, not a ceiling. Do not extrapolate this selected cohort to all six games.

On the same 84 turns with all six labels present, IBM's agreement with its final choice grew from 48 to 49, 54, 56, 71 and 78 at iterations 3, 4, 5, 6, 8 and 10. This conditions on reaching iteration ten. Across the 120 paired labels 3 and 4, 104 leaders and 81 printed scores repeated. Reuse, depth rounding and stable evaluation remain competing explanations. Copying an earlier result would be unjustified.

## Where the disagreements occur

Through move 12 the baseline matched 22/72. The two books recovered 14 decisions and lost one, all on non-capturing, non-checking moves. This cutoff is a descriptive split. Some actual book influence lasted longer.

After move 12 the baseline matched 29/43 captures, 4/4 non-capturing checks and 42/141 remaining moves. Captures take precedence over checks. Of the 99 remaining quiet misses, NeoBlue also chose a quiet move on 80 and moved from a different square on 86. Among the 95 with complete separate candidate rankings, 52 historical moves were within 15 cp of the best restricted score. Restricted searches can differ from the unrestricted search. Proximity does not establish a tie or justify adding a tie-break rule.

## A separate test of positional evaluation

Take the first legally replayable missed prediction with a logged root.fulleval(0) and a paired evaluation for the actual reply on that turn. Evaluate both sibling boards with complete history, subtract prediction from actual in White's perspective, and compare the change. This removes any constant shared bias. Each root still receives a fresh configuration. This tests static response to the opponent, not a minimax preference for our own move. No prediction enters a book or search.

| Reply pairs | Zero change MAE | Legacy MAE | Chip with interactions MAE |
|---|---:|---:|---:|
| All 82 | 49.54 | 19.62 | 18.54 |
| Both quiet, no promotion (71) | 17.48 | 15.31 | 13.49 |
| Other (11) | 256.45 | 47.45 | 51.09 |

Units assume the numerical scales are comparable. On 68 quiet pairs with a nonzero IBM difference the chip got the direction right 48 times, wrong 17 times and tied three. Legacy gave 44, 23 and one. The chip's improvement on quiet pairs coexists with worse final agreement in the reconstructed search. These pairs are selected by IBM's failed predictions and cannot identify a unique evaluation function.

## Controlled experiments

Each row uses a fresh engine per game, full PGN prefixes, one search thread, 4 MiB hash, deterministic mode and a depth-three request. Direct book hits require no completed iteration. The 500,000 visit cap completed every control. The extension arms each needed one rematch and two Junior retries with a three-million ceiling. On the first pass combined scored 113/259 and 31/99 on completed decisions. The rematch retry used 1,029,782 visits. Every already completed extension record repeated exactly, including scores, PVs, visits and book offsets.

| Search configuration | 1997 rematch | Junior exhibitions |
|---|---:|---:|
| Compatibility without books | 97/260 | 33/101 |
| Compatibility with reviewed and statistical books | 110/260 | 37/101 |
| Reconstructed host, ASIC, chip evaluation, interactions and two-part scores | 90/260 | 29/101 |
| Reconstructed with books | 106/260 | 34/101 |
| Reconstructed with three extra extensions | 97/260 | 28/101 |
| Reconstructed with extensions and books | 114/260 | 32/101 |

The extra flags cover multiple or pinned hung pieces, consecutive hung pieces and sixth-rank pawn advances. IBM documents these controls in §5. The simultaneous switch settings and exact predicates are uncertain. The combined arm is retained as [research UCI commands](data/research-combined.uci) for a fresh process in the project directory. The existing engine already supports these options. Use the same file through the Extended Book File line only for the better-transferring compatibility/books control.

Three observations argue against changing release defaults.

* With books off, extensions recovered seven net hits over reconstructed search. Relative to compatibility, the resulting 97 conceals 24 gains and 24 losses. Turning on the books in that arm alone added 17 and lost zero. This also explains why the highest total cannot establish a better search.
* Compared with compatibility plus books, combined gained 24 and lost 20. Game 1 alone contributed a net five. Omitting it reverses the advantage. The split was 80 versus 77 in games 1–4 and 34 versus 33 in games 5–6. Combined lost ground in each Junior game. Junior used different hardware and time controls, and these games have been benchmarked before. This is a transfer check, not blind validation. Moves within games are correlated.
* The compatibility depth-five request at 150,000 visits was underpowered. Only 51 rematch and 27 Junior turns reached four. On those selected turns agreement changed from 30 to 26 and 8 to 10. A second experiment sampled every fifth decision starting with the first in each game, independent of outcome. The reconstructed book-off host at 1.2 million visits completed four on all 54 and 22 sampled decisions. Agreement went from 17 to 19 and 7 to 7. These experiments cannot test the late gains in IBM's trace. No simulation of 480 chips, clock, ponder reuse or equal historical node budgets is implied.

## Reproduction

Run from the project root with Python 3.12, chess 1.11.2 and the 2.0.2 executable. Substitute the local binary path as needed. Worker count only affects concurrent independent games. The report checks stored hashes across runs and compares with the frozen Milestone 1 rows. The ponder comparison uses no game scores for fitting.

    python tests/agreement_study.py neoblue.exe data/agreement-control.json.gz base books depth host hung
    python tests/agreement_study.py neoblue.exe data/agreement-followup.json.gz combined horizon --jobs 3
    python tests/agreement_study.py neoblue.exe data/agreement-recheck.json.gz hostbooks combined hung --jobs 6 --retry
    python tests/agreement_report.py
    python tests/ponder_pairs.py neoblue.exe data/ponder-pairs.json.gz

[Control records](data/agreement-control.json.gz) · [Combined and depth records](data/agreement-followup.json.gz) · [Repeat and ablation records](data/agreement-recheck.json.gz) · [Sibling root evaluations](data/ponder-pairs.json.gz)

The next discriminating test is to replay early IBM leaders on unplayed ponder branches, with an independent sample of quiet sibling boards. Measure static changes first, then leader and PV changes as jobs cross the host boundary. This separates position evaluation from the effects of additional search without fitting the six games.
