# Milestone 2 · Opening preparation

## Existing mechanisms retained

`BookFile` already chooses a curated repertoire. `Book Override File` already takes priority over the repertoire and statistical book. Direct `EXT` moves already require a large lead over the next legal alternative. Other `EXT` entries shift the alpha–beta window once per candidate at the live root. These paths remain in use. With `Diagnostics` enabled, each immediate move now identifies its source. The resulting PV and score describe actual search when a position is searched. Root offsets preserve the mate-distance score range.

## Evidence and reconstruction

IBM reports about 4,000 hand-prepared positions, validated in overnight runs on Deep Blue. The team selected one of several repertoires before each game and could make a last-minute change through a small override book. The selection took the match situation and prior results with the same color into account. The actual per-game files, changes and overnight results remain unrecovered. The optional `period-theory-repertoire.book` covers 79 positions in 20 independently chosen opening variations based on period theory, with equal line weights. The existing seed remains the default. The override file accepts the user's own corrections. [Deep Blue, §8.1](https://www.sjeng.org/ftp/deepblue.pdf#page=22) · [Modern Chess Openings, 13th ed.](https://books.google.com/books/about/Modern_Chess_Openings.html?id=ZwCTMQEACAAJ)

IBM's 700,000-game extended book combined absolute and relative frequency, strength of the player making the move, recency, game results, annotations, and the distinction between actual moves and alternatives. The documented nonlinear function assigns up to half a pawn. A move with a sufficiently large score and lead can bypass search. The exact formula, thresholds, original ratings, editorial annotations and database membership remain unrecovered. [Deep Blue, §8.2](https://www.sjeng.org/ftp/deepblue.pdf#page=23) · [Knowledge Discovery in Deep Blue, pp. 66–67](https://s3data.computerhistory.org/chess/knowledge-discovery-in-deep-blue.campbell-murray.1997.acm.062303048.pdf#page=2)

NeoBlue uses recency-weighted, mover-Elo-weighted log odds for relative frequency. An independent logarithmic term reflects the absolute number of actual games. Results are averaged from the mover's point of view, with draws worth half a point. Recency also contributes to the move score. Annotations contribute when their dates are demonstrably within the applicable horizon. Annotated alternatives have quarter weight, carry neutral results, and yield to played moves when both occur in the same game. The delivered corpus uses played moves only because annotation provenance is unavailable. The model shrinks sparse observations toward zero and caps the score at ±50 cp. This is a clean-room scoring function. Its constants and absolute and relative autoplay thresholds are approximations.

The generator marks entries eligible for automatic play at 45 cp, with at least 50 distinct games and at least 65% of played moves from a position. The live engine also requires a lead of at least 20 cp over the strongest alternative, treating unlisted legal moves as zero. Other entries shift ordinary root search scores and windows by the recorded signed centipawns. The thresholds were defined independently of the match replays.

## Corpus and exclusion

The derived `period-gm-extended.book` uses Ana Schaigorodsky's *Chess Database*, version 1 (2016). The archive's published MD5 and download both give `90bed9e33640e7eab354a40dfd1eddb8`. Its SHA-256 is `86732c0a23421da5985f5ba40d9db9bf2be1f6e2456b88629c35740ae71be54d`. The dataset's DataCite record identifies the license as CC BY 4.0. NeoBlue redistributes the derived position-move offsets under CC BY 4.0 with attribution. The original archive and extracted PGNs remain build inputs. [Dataset and download](https://doi.org/10.6084/m9.figshare.4276523.v1) · [DataCite rights record](https://api.datacite.org/dois/10.6084/m9.figshare.4276523.v1) · [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/)

The extractor keeps games starting in 1990 with a latest possible date no later than May 2, 1997. Both players must be identifiable as grandmasters on the January 1997 FIDE roster and the game must supply both ratings, with an average of at least 2200. Games have to start from the standard position, parse legally, and have a result. The importer rejects names identifying Deep Blue, Deep Thought or NeoBlue and exact full-score fingerprints from the held-out games. It deduplicates the same full score and player names. The statistical book uses the first 40 half-moves and keeps move edges seen in at least three distinct games. The filter drops ambiguous or unrecognized player spellings and excludes earlier games, unrated scores, sparse lines and commentary. This ruleset produces a substantially smaller corpus than IBM's. [January 1997 FIDE roster](https://www.olimpbase.org/Elo/Elo199701t.html)

The earlier Game 2 example uses a separate export with a February 9, 1996 cutoff and the January 1996 roster. The 1997 and 1996 match scores serve only as validation fixtures and full-score rejection fingerprints. A genuine pre-match game can share an opening sequence with a later match. [January 1996 FIDE roster](https://www.olimpbase.org/Elo/Elo199601t.html) · [Campbell's match examples](https://s3data.computerhistory.org/chess/knowledge-discovery-in-deep-blue.campbell-murray.1997.acm.062303048.pdf#page=3)

| Archived roster | SHA-256 |
|---|---|
| January 1997 | `ea796ece2bc0029b8e96ff63432f1134b3abef2be7239099255d32ddfa5fc765` |
| January 1996 | `5e5939f4e39b88ebc97dc94e503e6af0739f905b63dcebb961e2b04da5c97012` |

| Cutoff | Rostered grandmasters | PGN candidates with ratings | Accepted games | Position–move entries | Positions | Entries eligible for autoplay |
|---|---:|---:|---:|---:|---:|---:|
| May 2, 1997 | 558 | 42,347 | 42,308 | 42,059 | 33,015 | 61 |
| February 9, 1996 | 525 | 33,474 | 33,445 | 33,733 | 26,544 | 53 |

## Validation against the published examples

All positions were replayed from the game start with both players' moves, using a fixed single-thread search up to depth 3. The five arms were search only, the old curated seed, the new curated repertoire, the statistical book alone and both new books together. These are controlled software replays. IBM's actual depth, operator files, corpus and engine evaluation are separate variables. [Game 2 results by turn and decision source](data/milestone-2-opening.json.gz)

| 1997 Game 2, Deep Blue's turns | IBM's decision | NeoBlue with both books | Recorded-move agreement |
|---|---|---|---:|
| 1–9 | Curated repertoire | Four repertoire decisions and five automatic statistical decisions | 8/9 |
| 10–17 | Automatic statistical moves | Six searches with offsets and two searches without offsets | 6/8 |
| 18–19 | Search with +17 for Qd2 and +9 for a4 | Neither move had a published-corpus entry in NeoBlue's export, leaving zero offsets | 0/2 |
| 20–45 | Search without statistical offsets | No offsets. Turns 21–45 exceed the export's 40-half-move limit | 6/26 |

On turns 10–15, reconstructed offsets for the moves IBM played ranged from +6 to +24 cp. They fell short of the automatic threshold and the export had no entries for turns 16 and 17. In the 1996 Game 2 example, IBM followed theory through move 13 without its curated book. The independent 1996 statistics-only replay applied offsets on nine of those turns and matched six moves, the same total as search alone. No move played automatically in that window. [Campbell's published examples](https://s3data.computerhistory.org/chess/knowledge-discovery-in-deep-blue.campbell-murray.1997.acm.062303048.pdf#page=3)

Across the 260 turns of the 1997 rematch, exact move agreement was 97/260 without books, 100/260 with the legacy default and 110/260 with both new books. The new profile matched 7 of 11 repertoire decisions, 5 of 5 automatic statistical decisions, 12 of 18 offset-assisted searches and 86 of 226 searches without offsets. Turning on the new books added 14 agreements and displaced one. At depth 3, all 260 book-off moves, scores, PVs, and node counts matched the Milestone 1 freeze. [260-position report](data/milestone-2-match.json.gz) · [Frozen baseline](data/milestone-1-baseline.json.gz)

Windows CTest passed all ten checks. Regressions cover override precedence, direct statistical selection, signed root offsets, mate scores, annotation dates, archive formatting, and held-out score rejection. Both generated statistical books were independently checked for legal moves and duplicate entries.

## Reproduction

Download `all.pgn.zip` from the dataset entry and save the two archived FIDE lists. With `python-chess` installed, run the following from the repo. The generated historical reports keep full move histories, actual decision sources and search offsets.

```powershell
python tools/extract_period_corpus.py cmake-reference/figshare-all.pgn.zip cmake-reference/fide-199701.html cmake-reference/figshare-period-gm-clean.pgn.gz
python tools/extract_period_corpus.py cmake-reference/figshare-all.pgn.zip cmake-reference/fide-199601.html cmake-reference/figshare-period-1996.pgn.gz --as-of 1996-02-09
$credit = 'Derived from Ana Schaigorodsky (2016), Chess Database, version 1, doi:10.6084/m9.figshare.4276523.v1, CC BY 4.0. Filtered and transformed.'
python tools/build_extended_book.py cmake-reference/figshare-period-gm-clean.pgn.gz --max-plies 40 --min-observations 3 --mainline-only --attribution $credit -o data/period-gm-extended.book
python tools/build_extended_book.py cmake-reference/figshare-period-1996.pgn.gz --as-of 1996-02-09 --max-plies 40 --min-observations 3 --mainline-only --attribution $credit -o cmake-reference/period-gm-1996.book
python tests/opening_fidelity.py ./cmake-reference/neoblue.exe --earlier-extended cmake-reference/period-gm-1996.book --output data/milestone-2-opening.json.gz
python tests/accuracy_benchmark.py ./cmake-reference/neoblue.exe --stride 1 --depths 3 --score-depth 0 --book-depth 3 --book-through 126 --book-file data/period-theory-repertoire.book --extended-book data/period-gm-extended.book --nodes 500000 --trace-nodes 20000 --hash 4 --jobs 3 --require-behavior-checks --output data/milestone-2-match.json.gz
```
