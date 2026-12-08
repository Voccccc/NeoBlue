# Archival source inventory

Started 2026-12-08. Goal: narrow Deep Blue's evaluation parameters from
primary sources instead of fitting the match record, which Milestone 8
showed is underdetermined. Status key: **verified** = located and checked
during the inventory pass; **queued** = located, not yet mined.

## Highest value

1. **Deep Thought evaluation tuning release (Tim Mann)** — verified, downloaded.
   - Readme: https://www.tim-mann.org/DT_eval_tune.txt
   - Tarball: https://www.tim-mann.org/DT_eval_tune.tar.gz
   - Contains Murray Campbell's original Deep Thought `eval.c` and five
     parameter files; `USO.par` is probably the exact set Deep Thought used
     at the 1988 US Open. The readme confirms the evaluation-generator
     architecture NeoBlue reconstructs: pawn-structure tables of 8,192
     entries, a 2,048-entry rook table and a 1,024-entry placement table,
     all derived from ~100 base parameters at the root.
   - Next step: map the DT feature names to NeoBlue's feature families and
     adopt `USO.par` as the ancestor prior for grouped-parameter inference.
2. **"Deep Thought(s) Remembered" CMU lecture slides (2004)** — verified.
   https://fr.slideserve.com/brasen/computer-chess-deep-thought-s-remembered-april-13-2004
   Screenshots of real `dbf_all` tuning output with named features and
   numeric weights; corroborates the parameter files above.

## Primary papers and talks

3. Hsu, "Designing a Single Chip Chess Grandmaster While Knowing Nothing
   About Chess," Hot Chips 10 (1998) — verified, free PDF:
   https://old.hotchips.org/wp-content/uploads/hc_archives/hc10/2_Mon/HC10.S4/HC10.4.1.pdf
   Fast eval in 1 cycle (all "big terms"); slow eval as an 8-cycle (+3)
   column sequence. Constrains the fast/slow partition before the fast
   window is touched again.
4. Hsu, "IBM's Deep Blue Chess Grandmaster Chips," IEEE Micro 19(2), 1999.
   Index: https://research.ibm.com/publications/ibms-deep-blue-chess-grandmaster-chips
5. Campbell, "Knowledge Discovery in Deep Blue," CACM 42(11), 1999 — the
   extended-book paper. Free PDF:
   https://d1yx3ys82bpsa0.cloudfront.net/chess/knowledge-discovery-in-deep-blue.campbell-murray.1997.acm.062303048.pdf
   The statistical book is an algorithm (700,000-game database summarized
   into per-position move bonuses), so it is reconstructible from the
   method rather than fitted.
6. Campbell, Hoane & Hsu, "Search Control Methods in Deep Blue," AAAI
   SS-99-07, 1999. Free PDF:
   https://cdn.aaai.org/Symposia/Spring/1999/SS-99-07/SS99-07-004.pdf
7. Anantharaman, "Evaluation Tuning for Computer Chess: Linear
   Discriminant Methods," ICCA Journal 20(4), 1997 — tuning of a software
   version of Deep Thought's actual evaluation; the historically correct
   objective for any inference pass. Abstract:
   https://icga.org/icga/journal/contents/node25.html

## Oral histories

8. Oral History of Murray Campbell, CHM 102657914 (2005) — queued.
   https://www.computerhistory.org/collections/catalog/102657914
   Campbell wrote the evaluation function; cheapest remaining primary
   testimony.
9. Oral History of Feng-Hsiung Hsu, CHM X3112.2005 — verified transcript:
   http://archive.computerhistory.org/resources/text/Oral_History/Hsu_Feng_Hsiung/hsu.oral_history_transcript.2005.102657920.pdf

## Negative results and limits

- **Patents:** no Deep Blue / Deep Thought chess patent by Hsu or Campbell
  surfaced on Google Patents or Justia; Hsu's listed patents are retinal
  prostheses and Microsoft-era work. Treat the chip as trade-secret /
  article disclosure unless a formal USPTO assignee search says otherwise.
  Do not spend more time here.
- **Hand opening book:** not recoverable from public sources beyond the
  moves Deep Blue played while in book. Benjamin has published no excerpt.
- **More telemetry:** no 1996 or Deep Blue Jr. machine-log release exists
  in public. The 227 published static evaluations remain the only eval
  telemetry. The 1996, Jr. and Deep Thought 2 game *scores* do exist and
  are unexamined by the tuning literature, making them the cleanest
  available holdout cohorts.

## Order of attack

1. Diff the DT parameter files against NeoBlue's feature families; adopt
   `USO.par` as ancestor prior (grouped scales only, reported as ranges).
2. Re-read the Hot Chips slides and IEEE Micro paper for the fast/slow
   partition.
3. Rebuild the extended book from Campbell's CACM method.
4. Pull the Campbell oral-history transcript.
5. Use the 1996 / Jr. score cohorts as untouched holdouts for any
   inference result.
