# NeoBlue

NeoBlue is a standalone **UCI chess engine that reconstructs IBM’s 1997 Deep Blue match system from publicly available information**. The clean-room implementation draws on published technical papers, match records, and archived search logs.

It models how Deep Blue divided its search between host software and dedicated chess chips. The research notes cite the public evidence, and the fidelity guide identifies implementation choices that required approximation. [Research sources](RESEARCH.md) · [Historical fidelity](FIDELITY.md)

Reconstruction research: [Deep Thought ancestor prior](docs/dt-ancestor-prior.md) · [Pawn-structure conversion](docs/dt-pawn-structure.md) · [Depth-profile diagnostic](docs/depth-profile-diagnostic.md) · [Out-of-sample cohort validation](docs/cohort-validation.md) · [Archival sources](docs/archival-sources.md)

## Non-affiliation and rights inquiries

NeoBlue is an independent project. It is not affiliated with, endorsed by, or sponsored by IBM. References to IBM and Deep Blue identify the historical system that NeoBlue reconstructs.

Rights holders can contact the project maintainer with inquiries at [voccccc.github.unruffled404@aleeas.com](mailto:voccccc.github.unruffled404@aleeas.com).

**1.0 Samsara** is the preserved pre-audit baseline. **2.0 Sleepwalker** is the historically reconstructed release series. [Samsara 1.0](https://github.com/Voccccc/NeoBlue/releases/tag/v1.0) · [Latest Sleepwalker release](https://github.com/Voccccc/NeoBlue/releases/latest)

## License

NeoBlue's project code is distributed under the GNU General Public License, version 3 only (`GPL-3.0-only`). This applies to the current Samsara 1.0 source archive and to Sleepwalker beginning with 2.0.1. Third-party material retains its stated license, including the derived opening data under CC BY 4.0 and the LLVM runtime notices shipped in the Windows package. [GPL-3.0 text](LICENSE)

## Sleepwalker 2.2.0

For the closest reconstruction of the 1997 match, choose **Most Faithful**. In a depth-three replay of all six games, it matched 114 of 260 recorded moves, up from 106 in 2.1.1. It lost two matches on the separate 101-position Deep Blue Junior comparison. [Paired results and limitations](BENCHMARKS.md#sleepwalker-220)

## Engine profiles

In your chess GUI, open NeoBlue's UCI settings and choose **Profile**.

| Profile | Settings |
|---|---|
| **Custom** | Edit individual UCI options. This is the default and restores your manual settings when you switch back during the same engine session. |
| **Closest Parity** | Compatibility search with the reviewed repertoire and pre-match statistical book. Matched 110/260 rematch moves and 37/101 Junior moves at depth three. |
| **Most Faithful** | Reconstructed host, chip search and evaluation, virtual cluster, historical clocks, match state, endgame knowledge and both books. Includes extra chip extensions, reply forecasts and cross-turn memory. |

The pre-rename profile names (Compatibility, Historical Match, Reconstructed Analysis) are still accepted as aliases. Reconstructed Analysis — deterministic, book-free analysis with the reconstructed host and chip evaluation, 4 MB hash, and diagnostics — remains available by name and in the research profiles file, but is no longer listed in the dropdown.

Choose a profile before starting a game. With a named profile selected, changes to individual settings are saved for Custom. The GUI's **Ponder** setting applies to every profile. Keep the data folder beside the executable. Both named presets look there first, then in the working directory. For manual paths or other overrides, select **Custom**.

## Build

### Windows (CMake + MinGW-w64)

```powershell
cmake -S . -B cmake-build -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release
cmake --build cmake-build --config Release
ctest --test-dir cmake-build --output-on-failure
```

The Windows release includes `neoblue.exe`. To use Microsoft's compiler, run CMake from a Visual Studio Developer PowerShell and omit `-G "MinGW Makefiles"`.

### Linux

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure
```

The source uses C++17 and the standard library only; CMake links the platform thread library. A Linux binary cannot be cross-compiled in the Windows workspace and is therefore not included.

## UCI use

```text
uci
isready
position startpos
go movetime 3000
stop
quit
```

Also supported: FEN positions with move lists, `wtime`/`btime` and increments, `movestogo`, `depth`, `mate`, `nodes`, `searchmoves`, `infinite`, `ponder`/`ponderhit`, asynchronous `stop`, `perft`, PV/score/node/NPS reporting, hash and thread options, and evaluation tuning. The `Threads` option performs root-split parallel search; deterministic mode forces one thread. Hash storage is search-local in this first release (it is retained between iterative-deepening iterations, not between separate `go` calls).

### Modes

* **1997** — dual-credit/delayed-extension software search above a modeled four-ply accelerator tail with minimum-window probes. UCI clock searches use the 40-move and 60-move period boundaries and switch to panic time when the root search is unresolved or its score drops. The default ten-ply bound applies to searches without a match clock. A CPU node is not counted as an ASIC position.
* **Unrestricted** — the same period-inspired search family and accelerator tail at the configured modern depth, node/time budget and root-split thread count. It intentionally adds no NNUE, neural evaluation, modern LMR/LMP, or Stockfish-derived search.
* **Deterministic** — same algorithm family, one thread, fixed ordering/tie breaks and a fixed node budget (default 300,000). Set `Deterministic Nodes` or use `go nodes N`; diagnostic lines are enabled with `Diagnostics`.

Options can be set using normal UCI `setoption name ... value ...` syntax. `Throughput Limit` is a **software-node-per-second cap**, not an ASIC emulation rate. Diagnostics distinguish host search nodes, chip-tail search nodes and their quiescence nodes; none is an estimate of historical hardware positions/s.

## Opening book

`OwnBook` is enabled by default. NeoBlue ships `data/period-repertoire.book`, a small **clean-room period-style seed**, not IBM's/Joel Benjamin's proprietary repertoire and not a copy of the match games. It contains general French, Sicilian, Caro-Kann, Scotch, Queen's Gambit, Nimzo-Indian, King's Indian and English lines. The documented 1997 repertoire was about 4,000 positions; this seed is intentionally much smaller.

`BookFile` accepts a combined repertoire (comments start with `#`). Set `Extended Book File` and `Book Override File` to load them separately.

```text
LINE || <weight> || <uci move sequence from the initial position>
<canonical six-field FEN> || <legal-uci-move> [weight]
EXT || <canonical six-field FEN> || <legal-uci-move> || <bonus-cp> [ || auto or search]
```

`Book Override File` takes priority over the weighted `BookFile` repertoire. The extended book supplies search-window offsets capped at ±50 cp. Strong entries marked `auto` can be played immediately when they are well ahead of the legal alternatives. `search` entries only change the search score. Existing four-field `EXT` records retain their previous autoplay eligibility.

To build the extended book from independent historical games, use Python 3.10 or newer with `python-chess` installed.

```sh
python tools/build_extended_book.py -o data/user-extended.book "games/*.pgn"
```

Point `Extended Book File` at the generated file. The importer accepts games dated through May 2, 1997, removes duplicates and held-out game scores, and gives dated commentary variations less weight than played moves. Use `--min-elo 0` for a corpus with missing Elo tags and `--mainline-only` to skip commentary and annotations.

To use the larger, independently sourced milestone 2 books, set the following UCI options. Configure absolute paths in a GUI if its working directory differs from the engine's directory. The previous repertoire remains the default, and `data/period-statistical.book` remains available as the earlier 200-game comparison sample.

```text
setoption name OwnBook value true
setoption name BookFile value data/period-theory-repertoire.book
setoption name Extended Book File value data/period-gm-extended.book
setoption name Diagnostics value true
```

With diagnostics enabled, `book_decision` identifies an immediate `repertoire`, `override`, or `extended_auto` move. `book_offset` identifies a candidate whose root search window was adjusted. [Milestone 2 evidence, corpus provenance, and reproduction](MILESTONE-2.md)

## Chip evaluation

Set `Chip Evaluation` to `true` to search with the reconstructed root configuration. The earlier evaluator is the default for comparison. `Root Evaluation Generator` controls root-context generation. `Chip Fast Window` controls when modeled chip threshold tests may accept the fast estimate. Its default of zero runs both stages for those tests.

```text
setoption name Chip Evaluation value true
position startpos moves e2e4 e7e5
evalconfig
eval moves g1f3 b8c6
evallegacy
```

`evalconfig` dumps the 54 logical registers, 8,096 table words, generator inputs, and leaf material scaling. `eval` reports the two stages and the full component breakdown, with optional moves applied under the same root configuration. These diagnostic commands are available independently of the evaluator selected for search. [Milestone 3 formats, evidence, and comparisons](MILESTONE-3.md)

## Standalone chess ASIC

The CMake build also produces `neoblue-asic.exe` on Windows or `neoblue-asic` on Linux. It accepts individual threshold commands on stdin and emits a bound, a cutoff witness when available, or a termination reason. It can load position histories, generate moves by chip mode, and read or write the logical evaluation configuration.

```text
position startpos moves e2e4 e7e5
probe depth 4 threshold 0 nodes 50000
quit
```

In the UCI engine, select `Experimental ASIC=true` to use the standalone core for chip jobs. `Chip Evaluation` controls the host evaluator separately. `Chip Fast Window` and `ASIC Attack Plies` enable the reconstructed filters. [Protocol, hardware evidence, and validation](MILESTONE-4.md)

## Reconstructed host search

Set `Reconstructed Host=true` to enable the separate host search and route its lower tree through the virtual ASIC. The host uses quarter-ply credits, reduced-depth competitiveness tests, and a threat probe limited to extension decisions. `Host No Progress` controls the reconstructed reversible alternate-move test.

With `Diagnostics=true`, `host_trace` reports extension, transposition, cutoff and PV activity. `host_hist` reports software visits and ASIC handoffs by depth. [Sources, controls, and published-position comparisons](MILESTONE-5.md)

## Draws and endgames

`Historical Draws` enables secondary scores for draws and a search for a legal move that can claim repetition. Supply the move history to enable that claim. The repetition hash accounts for an en passant square only when a legal capture exists.

`Three Piece Endgames` enables built-in king-and-pawn, king-and-rook, and king-and-queen tables against a bare king. The engine solves those tables at startup. It reports probe hits through UCI `tbhits` and uses distance to mate or to winning pawn conversion to choose progress.

## Tests and GUI installation

Run `python tests/accuracy_benchmark.py ./neoblue.exe --output cmake-build/accuracy-baseline.json` for the historical accuracy benchmark. It reports move agreement, book coverage, matched search iterations, and independent chess behavior separately. Add `--reference-games` for the Deep Blue Jr. exhibitions, 1996 match, and 1995 prototype comparisons. [Benchmark guide](docs/accuracy.md)

`ctest` runs perft, search regressions, UCI (including the bundled and custom book paths), threaded/interruptible search, and determinism checks. `data/kasparov-deep-blue-1997.pgn` is a separate match-record fixture; `tests/match_replay.py` replays all six games with python-chess, asks NeoBlue for a move at each selected historical position with the book disabled, and reports legality and move agreement. Agreement is diagnostic, not a pass criterion: Deep Blue's historic move is not assumed to be the only correct move. `python-chess` is optional (`python -m pip install python-chess`). With it installed, run `python tests/deep_blue_traces.py ./cmake-build/neoblue.exe` to report fixed-budget host and chip depths on the two published Deep Blue Jr. positions.

`Chip Square Arbitration` enables the two-stage chip move order. `Chip Mating Checks` and `Chip Singular Checks` set separate per-side, per-line quiet-check budgets. Each defaults to one and accepts zero to disable that class. The trace script exposes corresponding flags for comparing the settings.

The research build enables **Chip Quiet Filter** by default. It skips sorting quiet non-checks when the ASIC cannot use them. Both check budgets still apply. To test forced responses, choose **Custom**, enable **Reconstructed Host** and **Historical Extensions**, then enable **Host Retain Forced** and **Host Absolute Replies**. The first keeps a sole legal reply on the host at the four-ply boundary. The second lets a qualifying sole reply earn a two-ply extension within the search cap. Both are experimental and off by default. See the [results and limitations](FORCED.md).

`Deep Blue Rook Files` enables the rook-file table, including pawn levers and file pressure near the king. Disable it or pass `--legacy-rook-files` to the trace script to compare with the previous flat file bonuses. Supplying the move history lets NeoBlue use known castling directions in the rook-file score.

`Historical Extensions` enables the chip-root offset tests and the additional host credit rules. `Chip Root Alternatives` limits the qualifying root group to one, two, or three candidates, with zero disabling chip-root extensions. `Chip Job Nodes` sets the per-probe software-visit limit before work returns to the host. Its default is 8,000 and zero disables the limit. For a baseline trace, use `--legacy-extensions --chip-job-nodes 0`.

To install in a UCI GUI, add `neoblue.exe` (Windows) or the `build/neoblue` executable (Linux) as a new UCI engine. In Arena: **Engines → Install New Engine**, select the executable, choose UCI, and save. In Cute Chess: add the executable under **Engines**, protocol **UCI**. Keep `data/period-repertoire.book` at the process working directory or set `BookFile` to its absolute path. For reproducible output set `Mode=Deterministic`, `OwnBook=false`, `Threads=1`, and use a fixed node limit.

## Scope and validation status

This is a usable engine and an executable historical model, but not a claim of exact 1997 source reconstruction. See [`docs/fidelity.md`](docs/fidelity.md) for verified vs inferred features, [`docs/research.md`](docs/research.md) for primary references, and [`docs/benchmarks.md`](docs/benchmarks.md) for measured validation. Perft verifies move legality. Match replay tests game-record legality and samples choices. Independent period-engine tournaments and exact historical search-trace comparison require software, hardware and match log material that was not available in this workspace; no Elo or exact-move-reproduction claim is made.

### Virtual RS/6000 SP cluster

Set **Cluster Simulation** to **Deterministic** or **Async** to enable Milestone 6. One search thread models 30 SP nodes and 480 logical ASIC lanes. **Cluster Telemetry** exposes every node and lane. **Cluster Budget ms** sets an optional simulated time limit independently of the computer's speed. **Off** preserves unrestricted execution and the previous default. [Setup, timing assumptions and benchmarks](MILESTONE-6.md)

### Persistent search memory

**Most Faithful** enables **Resume**. For manual control select **Custom**, enable **Reconstructed Host**, and choose **Search Memory**. **Off** starts fresh, **Hints** reuses the predicted line for move ordering, and **Resume** can also skip early iterations. Send full move histories and keep the engine running between turns. **Clear Hash** or a new game clears the continuation. [Evidence and tests](MEMORY.md)

### Opponent forecasts

When the match controller needs a reply after a book move or lacks a legal search prediction, it can use a unique positive statistical leader. Only automatic-play candidates can bypass search on NeoBlue’s turn. Enable **Ponder** in the GUI to use predictions during the opponent’s time. The research command `bookforecast` reports the current board’s predicted book move, or a dash if none qualifies.

### Historical match controller

Set **Mode** to **1997** and **Historical Match** (the match-controller option, distinct from the profiles above) to **true** for persistent game history, historical time periods, ponder handling, and per-game repertoire selection. The full sequential replay can ingest IBM clock evidence independently of NeoBlue's moves. [UCI setup and replay](MILESTONE-7.md)

### Release and calibration

[NeoBlue 2.0 Sleepwalker release guide](RELEASE.md) · [Evidence-constrained calibration](MILESTONE-8.md) · [Reusable UCI profiles](data/neoblue-2.0-profiles.json)

### Experimental search details

With **Reconstructed Host** enabled, three optional chip settings can extend a line by one ply when quiescence begins. **Chip Sixth Rank Pawn Extension** tests an advanced pawn, **Chip Multiple Or Pinned Hung Extension** tests vulnerable pieces, and **Chip Consecutive Hung Extension** tests repeated exposure. Each defaults to off. Enable **Diagnostics** to inspect `chip_pawn_extensions` and `chip_hung_extensions`. [Evidence and assumptions](RESEARCH.md#chip-extension-controls)

Enable **Chip No Progress** with the functional ASIC to test the reconstructed local shortcut. Enable **Host Extension Probes** with **Reconstructed Host** to test earlier reduced-depth offsets and isolated threat probes. Both options default to false. The standalone chip accepts the no_progress flag on each probe. [Structural benchmark](BENCHMARKS.md)

### Historical evaluation and scores

Enable **Historical Evaluation Interactions** to route rook-file pressure into king safety. The evaluator weighs the current king position alongside available castling destinations and scales the blend by remaining material. Full move histories preserve the castling directions that the rook-file table uses. The `eval` breakdown reports `rook_king_pressure` separately.

Enable **Historical Two Part Scores** to use the reconstructed host and ASIC with a primary score and a tie-break. UCI reports a draw as `score cp 0`. Enable **Diagnostics** to see both words in `info string score_words`. **Draw Preference** sets whether the root side seeks (`1`) or avoids (`-1`) repetition. The default (`0`) estimates the preference from the position. Both historical options are opt-in. [Evidence](RESEARCH.md#evaluation-interactions-and-two-part-scores) · [Benchmarks](BENCHMARKS.md#evaluation-and-score-experiment)

### Endgame knowledge

Enable **Historical Endgames** to load the bundled endgame pack. Set **Endgame File** to the full path of `data/period-endgames.nbe` if the GUI launches NeoBlue outside its install directory. This activates the reconstructed host and two-part scores. **Host Endgame Probes** can be disabled to measure the chip's draw assertions alone. Diagnostics report host cutoffs and chip draws separately. The standalone chip accepts `endgames <path>`, and `rom 0` on a probe bypasses the ROM. [Data coverage and sources](RESEARCH.md#endgame-databases-and-chip-roms)

### Pregame opening review

Set **BookFile** to `data/period-reviewed-repertoire.book` to use the checked repertoire. The existing **Extended Book File** supplies statistical decisions where the selected repertoire is silent, and **Book Override File** takes priority. In historical match mode, select these files before the first playing search of each game.

Run the pregame review on any curated NeoBlue book with Python and python-chess. The report records each candidate's search result and the gap to the unrestricted leader. Only completed searches inside the configured margin enter the exported repertoire.

```text
python tools/prepare_opening.py cmake-endgame/neoblue.exe data/period-theory-repertoire.book --depth 4 --nodes 180000 --margin 35 --report opening-review.json --approved-book reviewed.book
```

[Opening and endgame benchmark](BENCHMARKS.md#pregame-review-and-endgame-knowledge)

## Acknowledgments

NeoBlue is a reconstruction, and it exists because other people published, released, and answered questions.

- Murray Campbell, Feng-hsiung Hsu, and the Deep Blue team, for the published papers and match records this reconstruction is built from.
- Andreas Nowatzyk, for releasing the Deep Thought evaluation code, and Tim Mann, for hosting it.
- GM Joel Benjamin, Deep Blue's grandmaster consultant, for his 2026 correspondence clarifying his role in the 1997 match. See [docs/benjamin-correspondence.md](docs/benjamin-correspondence.md).
