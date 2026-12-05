#!/usr/bin/env python3
"""Replay IBM's published opening examples with independent book configurations."""

import argparse
from collections import Counter
import gzip
import json
from pathlib import Path

from accuracy_benchmark import (
    BOOK_DECISIONS, MATCH_PGN, ROOT, SEED_BOOK, analyse, book_evidence,
    chess, input_identity, load_games,
)


def run_arm(executable, fixtures, depth, repertoire=None, extended=None, earlier_extended=None):
    result = {}
    with chess.engine.SimpleEngine.popen_uci(str(executable)) as engine:
        engine.configure({"Mode": "Deterministic", "Threads": 1, "Hash": 16,
                          "OwnBook": bool(repertoire or extended), "Diagnostics": True,
                          "BookFile": str(repertoire or "")})
        for name, positions in fixtures.items():
            selected = earlier_extended if name == "1996_game_2" else extended
            engine.configure({"Extended Book File": str(selected or "")})
            rows = []
            for position in positions:
                probe = analyse(engine, position.board, depth=depth, nodes=None, game=name)
                if not probe["book"] and not probe["iterations"]:
                    raise ValueError(f"no scored search at {name} move {position.board.fullmove_number}")
                if probe["book"] and not probe["book_source"]:
                    raise ValueError("direct book decision is missing its source diagnostic")
                evidence = (book_evidence(position) if name == "1997_game_2"
                            else "documented_theory_agreement" if position.board.fullmove_number <= 13
                            else "unclassified")
                expected_offset = (BOOK_DECISIONS["played_move_bonus_points"].get(str(position.board.fullmove_number))
                                   if evidence == "documented_extended_book_bonus" else None)
                rows.append({**position.record(), "historical_phase": evidence,
                             "historical_recorded_offset": expected_offset,
                             "selected": probe["bestmove"], "direct_source": probe["book_source"],
                             "offsets": probe["book_offsets"],
                             "depth_reached": max(probe["iterations"], default=None)})
            result[name] = {"rows": rows, "summary": summarize(rows)}
    return result


def summarize(rows):
    phases = {}
    for row in rows:
        counts = phases.setdefault(row["historical_phase"], Counter())
        counts["positions"] += 1
        matched = row["selected"] == row["recorded"]
        kind = row["direct_source"] or ("search_with_offsets" if row["offsets"] else "search_without_offsets")
        counts[kind] += 1
        counts[kind + "_matches"] += int(matched)
        counts["matches"] += int(matched)
        if row["historical_recorded_offset"] is not None:
            counts["exact_recorded_offset"] += int(
                row["offsets"].get(row["recorded"], 0) == row["historical_recorded_offset"])
    return phases


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("engine", type=Path)
    parser.add_argument("--extended", type=Path, default=ROOT / "data" / "period-gm-extended.book")
    parser.add_argument("--earlier-extended", type=Path, required=True,
                        help="statistical book built as of 1996-02-09 for the 1996 holdout")
    parser.add_argument("--repertoire", type=Path, default=ROOT / "data" / "period-theory-repertoire.book")
    parser.add_argument("--depth", type=int, default=3)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    for path in (args.engine, args.repertoire, args.extended, args.earlier_extended):
        if not path.is_file():
            parser.error(f"file missing: {path}")
    with args.earlier_extended.open(encoding="utf-8") as earlier_book:
        next(earlier_book, "")
        if not next(earlier_book, "").startswith("# Latest allowed game date 1996-02-09;"):
            parser.error("the earlier extended book must declare the 1996-02-09 cutoff")
    if args.depth < 1:
        parser.error("--depth must be positive")
    earlier_pgn = ROOT / "data" / "kasparov-deep-blue-1996.pgn"
    fixtures = {"1997_game_2": load_games(MATCH_PGN, 6, 260)[1],
                "1996_game_2": load_games(earlier_pgn, 6, 287)[1][:15]}
    extended = args.extended.resolve()
    earlier = args.earlier_extended.resolve()
    arms = {"search_only": (None, None, None), "legacy_repertoire": (SEED_BOOK, None, None),
            "period_repertoire": (args.repertoire.resolve(), None, None),
            "statistics_only": (None, extended, earlier),
            "combined": (args.repertoire.resolve(), extended, earlier)}
    report = {"depth": args.depth, "sources": {"ibm": BOOK_DECISIONS["source"],
              "engine": input_identity(args.engine), "extended": input_identity(args.extended),
              "earlier_extended": input_identity(args.earlier_extended),
              "1997_pgn": input_identity(MATCH_PGN), "1996_pgn": input_identity(earlier_pgn),
              "repertoire": input_identity(args.repertoire)}, "arms": {}}
    for label, arm in arms.items():
        results = run_arm(args.engine.resolve(), fixtures, args.depth, *arm)
        report["arms"][label] = results
        print(label, json.dumps({name: probe["summary"] for name, probe in results.items()}, sort_keys=True))
    args.output.parent.mkdir(parents=True, exist_ok=True)
    if args.output.suffix == ".gz":
        data = (json.dumps(report, separators=(",", ":")) + "\n").encode("utf-8")
        args.output.write_bytes(gzip.compress(data, mtime=0))
    else:
        args.output.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
