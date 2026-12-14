# Forced replies and chip quiescence

## What changed

[Campbell, Hoane and Hsu, §§4–5](https://www.sjeng.org/ftp/deepblue.pdf#page=11) describe delayed dual credit, a strict two-ply threshold, large extensions for sole legal moves and separate quiescence check classes. [Search Control Methods in Deep Blue](https://cdn.aaai.org/Symposia/Spring/1999/SS-99-07/SS99-07-004.pdf) gives a software depth limit and two Junior reference tables. The trigger and credit floor below are reconstructed. No historical candidate, board or clock is encoded in the engine.

* **Host Absolute Replies** raises the mover's balance to at least 16 quarters when an eligible sole reply earns credit. Eight quarters alone would only meet the threshold. Normal consumption can now buy two plies and deducts credit from both sides, subject to remaining software depth. A repeated envelope award can trigger this again on another search path. A restricted root move list cannot earn this award.
* **Host Retain Forced** checks the legal move count at the four-ply boundary on main searches with cap room. It keeps a sole continuation on the host so the ordinary eligibility test can run before the next dispatch. Auxiliary probes and aborted-job redistributions bypass the rule. This switch does not force a score or transfer host credit into a chip.
* **Chip Quiet Filter** tests for checks on the made board during legal generation before sorting. It preserves captures, promotions, discovered and castling checks, all required evasions and the existing check classifier. Near-repetition candidates retain full enumeration. This is an exact software optimization of the reconstructed chip search. It does not disable checks or change the existing low-pass evaluation estimate.

The first two options are off by default. Select Custom with Reconstructed Host and Historical Extensions enabled to test them. Chip Quiet Filter is on by default in the new build. The compatibility software tail does not use this ASIC path. Diagnostics add cumulative forced_retained, absolute_topups and topup_quarters counters. These count search events, including re-searches, rather than distinct chess positions. The extra balance is recorded separately from quarters_awarded.

## Results

With the filter alone the [final build](data/quiet-replay.json.gz) reproduced all moves, scores, PVs and node counts for the reconstructed, book-off, depth-three control across 260 rematch and 101 Junior decisions. Agreement remained 90/260 and 29/101. The separate compatibility and opening-book experiments in [AGREEMENT.md](AGREEMENT.md) use different settings.

The [timing trial](data/quiet-timing.json.gz) used one warm-up per setting and four alternating measurements per setting, one thread and a 250,000-visit limit. At Game 2 move 37 median wall time fell from 1.475 to 1.282 seconds (13.1%). At Game 5 move 11 it fell from 2.073 to 1.645 seconds (20.6%). Every captured analysis record matched within each paired trial. These local timings include the UCI round trip and do not predict a match-clock gain.

At iteration six with a six-million-visit ceiling the control, filter alone, either host option plus filter, and both plus filter produced identical depth maxima and decisions on each published root.

| Root | Visits | Host maximum vs Junior | Combined maximum vs Junior estimate | Choice |
|---|---:|---|---|---|
| Game 2 move 37 | 916,700 | 3 vs 5 | 25 vs 11–21 | g4 |
| Game 5 move 11 | 5,254,969 | 5 vs 5 | 38 vs 11–21 | Qd4 |

Neither position activated a sole-reply extension. The combined depths still exceed the historical estimates. The host maximum alone cannot establish equivalence.

The [30-root replay](data/forced-study.json.gz) reused the [boundary sample](BOUNDARY.md) with all three options enabled, a three-million-visit ceiling and full game prefixes. One root retained a sole reply and spent two plies of extension. Game 6 move 12 rose from 483,838 to 529,087 visits at iteration five and no longer finished six under this cap. Both searches chose c3. Completion at six fell from 18 to 17. All 27 shared iteration-five and 17 shared iteration-six leaders agreed. Last completed hits stayed at 4/12 actual decisions, 7/12 unplayed prediction leaders and 4/6 Junior decisions. The unplayed predictions are intermediate IBM observations. This is insufficient evidence to promote either host rule.

## Reproduce

Use the source tree, Python 3.12 with chess 1.11.2, and a Release build. Substitute the binary path for ENGINE. The option-controlled timing and forced studies ran before the filter became the default. They explicitly set its value in each arm. The 361-position verification ran with the final default. Binary hashes are stored in each record.

    python tests/forced_replies.py ENGINE
    python tests/forced_study.py ENGINE data/forced-study.json.gz
    python tests/forced_study.py ENGINE data/forced-study.json.gz --report
    python tests/quiet_replay.py ENGINE data/quiet-replay.json.gz
    python tests/quiet_timing.py ENGINE data/quiet-timing.json.gz

The ASIC core suite checks candidate sets, adjacent tactical situations and exact quiescence bounds and witnesses. The host suite covers prior fractional balances, repeated forced paths and unearned credit. The protocol test checks the synthetic root, handoff, restricted move and disabled-extension controls.
