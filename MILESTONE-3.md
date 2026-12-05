# Milestone 3 · Root evaluation and chip configuration

## Audit and evidence

The Milestone 2 baseline generated one root-dependent piece-placement table and shared it across search workers. Its other evaluation terms used direct software formulas. The rook-file feature already recognized pawn levers, file proximity, and castling direction. Both host search and chip stand-pat decisions used the same complete evaluator. The new profile retains the existing rook detector and places its values in the configuration image alongside the other published families.

Campbell, Hoane and Hsu describe generator execution on the SP master once per search, with static values fixed for the search and dynamic feature scale factors selected from material in the position actually evaluated. Tables 4 and 5 give 54 registers, 8,096 table entries and their data widths. Appendix A gives the purpose of each family. Section 7.2 specifies the rook-file subindices and output fields in the most detail. Section 7.3 and Tesauro's available abstract establish that pawn-shelter weights were revised before the rematch. The complete generator, its material RAM contents and actual per-game weights remain unrecovered. [System paper, §7 and Appendix A](https://www.sjeng.org/ftp/deepblue.pdf#page=18) · [Tesauro's comparison-training abstract](https://www.researchgate.net/publication/262334416_Comparison_training_of_chess_evaluation_functions)

Hsu's chip paper identifies placement, material combinations, pawn races and endgame recognition in the fast path. It gives one cycle for fast evaluation, a file-by-file slow pipeline with an 11-cycle latency, a 16-bit search data path, a 17-bit external address space on a 32-bit device, and a low-pass estimate of the slow evaluation. Its diagrams show a 1,024-word placement table and two 512-word color views for updates. The NeoBlue dump describes the logical table population and models the leaf calculation. Physical bus addresses, register control bits, split output lanes beyond the documented fields, exact aggregate arithmetic and ROM contents require further evidence. [Hsu, Figs. 6–9 and search control](https://s3data.computerhistory.org/chess/ibms-deep-blue-chess-grandmaster-chips.hsu-fh.1999.ieee.062303055.pdf#page=9)

## Root upload and numerical representation

One immutable image is built from the actual root and shared across the host and every modeled chip probe in that search. Its identifier covers all 8,150 logical words, modeled runtime lookup scales and generator inputs. Placement and development values use the root material context. The storm table uses the root queen context. Leaf positions provide piece counts, XORs of occupied piece locations by color and type, material signatures, and the weighted material lookup index. Leaf material selects independent king-safety, pawn-defect and passer scale factors. Material, mobility and the remaining terms keep their own representations and accumulation rules. Setting `Root Evaluation Generator=false` uses a reference root context while keeping leaf detection and material indexing active.

The dump uses zero-based banks and indices. The published family dimensions and widths are enforced with compile-time counts and tested word by word. NeoBlue stores scalar terms as saturating two's-complement words of the declared width, placement as an unsigned ten-bit magnitude, and tempo as an unsigned four-bit magnitude. The 32-bit scalar tables currently represent one term per word. The rook-file model packs base in bits 0–5, same-side multiplier code in 6–7 and opposite-side code in 8–9. Codes 0–3 map to \(2, 1.5, 1, 0.5\). The field meanings and multipliers are published. The bit order is the local convention. UCI material settings above 1,023 are clipped by the placement word in this profile. The accumulated score uses NeoBlue's existing eighth-centipawn search representation at the boundary.

## Addressing and feature coverage

The source defines every logical bank and index. The following records which interpretations come from IBM and which detail the clean-room model supplies.

| Families | Implemented semantics and index details |
|---|---|
| Piece placement, signature, joint signature | Placement addresses use a 4-bit color/piece code and 6-bit square. Signature uses seven presence and multiplicity flags per side, with the low four bits from each side indexing the joint table. IBM describes square/type and material combinations. Exact codes, masks and values are reconstructed. |
| Mobility, minor on weak | Mobility uses eight file banks, with rank and 16 control bands. Attackers and defenders contribute by piece type. Minor-square addresses use piece kind, advancement, file centrality, support and screening. Pawn challengers can disqualify a square. IBM describes the dimensions and factors. Control-band thresholds, pressure weights and layout are reconstructed. |
| Multiple pawns, pawn structure, passed pawns | Multiple-pawn indices distinguish backward, isolated, pseudo-isolated, supported and duo classes with opposition, multiplicity and file class. Structure and passer tables use a state, relative rank and file class. The model detects blockers, support, pawn levers, wing majorities, wasted pawns and a rook behind a friendly passer. Table 4's label for rook-behind-passed differs from Appendix A's same-color description. This model follows Appendix A. |
| Self block, opponent block, back block, bishops, trapped bishop | Diagonal scans score own and hostile pawn obstruction, doubled blockers, distance, lever transparency and pressure toward enemy targets. Flat addresses use blocker or bishop square together with obstruction class. Diagonal banks use the bishop's side and direction. Exact address rules and trap detectors are reconstructed. |
| Pinned, hung, X-ray and trap registers | File, rank and diagonal scans find absolute and relative pins and attacks masked by a friendly unit. The pin table uses pressure, pinned class, absolute/relative status and pinner class. A limited material exchange and pseudo-attacks distinguish simple hanging pieces from more detailed cases. Knight, rook and queen traps use safe-move counts with the documented number of cases per side. Exact pin and trap circuits remain unrecovered. |
| Rook-file and seventh-rank families | Both color banks encode opposition, four blockage classes, openness, rook count and file centrality. The file scan applies half value behind a pawn lever and a material-scaled castling term adjacent to the enemy king. Seventh-rank banks distinguish one or two rooks and the enemy king's state. The semantic dimensions are published. File and trap coefficients are reconstructed. |
| Pawn shelter, storm, development | Leaf safety blends the current king position with feasible kingside and queenside destinations before castling. Shelter uses file group, distance and file, and storm uses distance, support, opposition and king-file class. Local attack, defense and ray pressure affect safety. Development compares home-square pieces and king status. The precise safety blend, indexing and coefficients are reconstructed. |
| Bishop pair, separated passers, missing wing, opposite bishops | Model contributions use the documented material or pawn conditions. Opposite-colored bishops attenuate the final score by major-piece context. Its reduction is shown separately in the breakdown. The exact scale factors are unrecovered. |
| Evaluation control, external bias, contempt | Logical slots are present. The control and external-bias registers are neutral because their active bit maps and off-chip interface are unrecovered. Contempt is neutral in the image. The existing search draw policy still handles draw claims and tie breakers. |
| Pawn races and fast endgame logic | The fast path recognizes unobstructed pure-pawn races using side to move and king catch distance. NeoBlue's existing exact three-piece probes remain in search. Hsu describes additional fast fortress logic and four ROM families. Original ROM contents and the exact pawn race signal remain unrecovered. |

All model weights, control bands and implied hardware address choices are approximations unless their semantics are stated as published. Values were built from the existing UCI parameters and fixed formulas without fitting the rematch scores.

## Search and diagnostics

The fast stage calculates placement/material, material signatures, bishop pair, tempo and supported pawn-race cases. The slow stage reads leaf attack, pawn, safety and interaction terms. Normal host evaluation uses the complete total. The modeled chip uses the two stages for stand-pat threshold tests. Setting an optional `Chip Fast Window` above zero permits a fast threshold decision outside the specified window, with a per-probe slow-term estimate updated by one quarter of each observed change. Hsu documents the filtering mechanism. Its coefficients, thresholds and precise integration are reconstructed. The default window is zero, evaluating both stages at each chip static threshold test. The counters printed by `Diagnostics` report software tests.

The earlier evaluator remains the default. Set `Chip Evaluation=true` to compare the reconstructed chip architecture in any engine mode. The diagnostic commands are available regardless of the active search profile.

```text
setoption name Chip Evaluation value true
setoption name Diagnostics value true
position startpos moves e2e4 e7e5
evalconfig
eval
eval moves g1f3 b8c6
evallegacy
go depth 3
```

`evalconfig` emits every register and table bank with raw values, widths and the image checksum. `eval` reports material counts and location XORs, every family contribution, miscellaneous terms, the fast subtotal, the slow contribution and the complete result in both White and side-to-move perspectives. Its optional continuation uses the current root image and preserves the UCI position. `evallegacy` gives the preceding evaluator's total for the same comparison.

## Tests and evidence

The component suite verifies the full configuration shape and bit widths, known logical addresses, root image lifetime across a queen exchange, phase changes at the leaf, material and position mirroring, pawn structure, rook levers, pins, king pressure features, opposite-colored bishops and fast/slow path counters. Static evaluation validation uses `root.fulleval(0)` in the archived IBM logs, paired to actual positions through matching ponder guesses or confirmed received moves. It preserves the separate printed `softinc` field without assuming a conversion. The archive does not supply feature-level scores or an explicit perspective convention for the root diagnostic. The report includes both White and side-to-move comparisons in the printed score units. [IBM archive manifest](data/ibm-1997-archive.json) · [Static evaluation report](data/milestone-3-evaluation.json.gz)

The paired Game 2 position before 29.Qf2 has the White a4–b5 lever and doubled White rooks on the a-file. The model's signed rook-file contribution is +5 cp, compared with zero under the older flat open-file rule for the same board. This is a test of the documented transparency mechanism. IBM did not print the original rook-file contribution for this position. [Game 2 log](https://web.archive.org/web/20080418224511id_/http://www.research.ibm.com/deepblue/watch/html/game2.log) · [IBM's rook-file example](https://www.sjeng.org/ftp/deepblue.pdf#page=20)

| Static score comparison on 227 verified positions | Earlier evaluator | Reconstructed chip profile |
|---|---:|---:|
| White perspective, mean absolute difference | 41.99 | 40.56 |
| White perspective, median absolute difference | 30 | 25 |
| Side-to-move perspective, mean absolute difference | 77.57 | 76.23 |
| Side-to-move perspective, median absolute difference | 43 | 42 |

The paired set consists of 144 matching ponder guesses, 82 confirmed incoming moves and one played-scope event. The report excludes 127 unpaired static events. The lower error under the White-perspective interpretation supports that reading of the log field. Under that interpretation each evaluator exactly equals one printed score. Move replay at completed depth 3, with books disabled and the full slow evaluation, agreed on 90 of 260 moves versus 97 for the earlier evaluator. The new profile gained 20 exact agreements and lost 27. The earlier profile remains the default. A separate replay verified that all 260 default-profile moves, scores, PVs and node counts matched the freeze. All 11 Windows CTest checks passed. [Static totals](data/milestone-3-evaluation.json.gz) · [Move replay](data/milestone-3-chip-replay.json.gz)

```sh
python tests/evaluation_benchmark.py ./cmake-reference/neoblue.exe --output data/milestone-3-evaluation.json.gz
python tests/accuracy_benchmark.py ./cmake-reference/neoblue.exe --stride 1 --depths 3 --score-depth 0 --book-through 0 --nodes 500000 --trace-nodes 20000 --hash 4 --jobs 3 --require-behavior-checks --option "Chip Evaluation=true" --output data/milestone-3-chip-replay.json.gz
```
