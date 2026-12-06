#!/usr/bin/env python3
"""Measure NeoBlue's historical agreement, search traces, and chess behavior."""

import argparse
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass
import hashlib
import gzip
import json
from pathlib import Path
import sys

try:
    import chess
    import chess.engine
    import chess.pgn
except ImportError:
    print("Install python-chess with: python -m pip install python-chess", file=sys.stderr)
    raise SystemExit(77)

from deep_blue_traces import COMBINED_RANGE_WIDTH, FIRST_ITERATION, REFERENCE


ROOT = Path(__file__).resolve().parents[1]
MATCH_PGN = ROOT / "data" / "kasparov-deep-blue-1997.pgn"
SEED_BOOK = ROOT / "data" / "period-repertoire.book"
MATCH_LOG_EXCERPTS = ROOT / "data" / "ibm-match-log-excerpts.json"
BOOK_DECISIONS = json.loads((ROOT / "data" / "ibm-book-decisions.json").read_text(encoding="utf-8"))
BENCHMARK_VERSION = 1
NEAR_GAP_CP = 15
LARGE_GAP_CP = 50
SOURCES = {
    "deep_blue_jr": "https://doi.org/10.1016/S0004-3702%2801%2900129-1",
    "game_2_book": "https://s3data.computerhistory.org/chess/knowledge-discovery-in-deep-blue.campbell-murray.1997.acm.062303048.pdf",
    "game_2_match": "https://journals.sagepub.com/doi/pdf/10.3233/ICG-2003-26107#page=1",
    "game_5_match": "https://en.chessbase.com/post/komodo-8-deep-blue-revisited-part-three",
}
REFERENCE_CORPORA = {
    "junior_1997": ("deep-blue-jr-1997.pgn", 3, 101),
    "deep_blue_i_1996": ("kasparov-deep-blue-1996.pgn", 6, 287),
    "prototype_1995": ("deep-blue-prototype-1995.pgn", 2, 90),
}
# The Game 2 excerpt identifies an early leader, without a complete record of
# all changes. The Game 5 excerpt includes the completed iterations below.
MATCH_LEADERS = {
    (2, 37, chess.WHITE): {
        "early_leader": "f2b6", "played": "c2e4", "source": SOURCES["game_2_match"],
    },
    (5, 11, chess.BLACK): {
        "early_leader": "e8g8", "played": "h7h5", "source": SOURCES["game_5_match"],
        "completed_iteration_leaders": {7: "h7h5", 8: "e8g8", 9: "e8g8", 10: "h7h5"},
    },
}
ACTIVITY_COUNTERS = (
    "host_search_nodes", "chip_probes", "chip_aborts", "chip_root_extensions",
    "threat_probes", "envelope_hits", "near_draws", "endgame_hits",
)


@dataclass
class MatchPosition:
    game: int
    board: chess.Board
    recorded: chess.Move

    @property
    def key(self):
        return self.game, self.board.fullmove_number, self.board.turn

    def record(self):
        return {
            "game": self.game, "move_number": self.board.fullmove_number,
            "color": chess.COLOR_NAMES[self.board.turn], "fen": self.board.fen(),
            "recorded": self.recorded.uci(), "recorded_san": self.board.san(self.recorded),
            "history": [move.uci() for move in self.board.move_stack],
            "legal_moves": self.board.legal_moves.count(), "pieces": len(self.board.piece_map()),
        }


def load_games(path, expected_games, expected_turns):
    games = []
    with path.open(encoding="utf-8") as pgn:
        while game := chess.pgn.read_game(pgn):
            if game.errors:
                raise ValueError(f"invalid PGN game {len(games) + 1}: {game.errors}")
            positions = []
            board = game.board()
            for move in game.mainline_moves():
                player = game.headers["White" if board.turn else "Black"]
                if "deep blue" in player.casefold():
                    positions.append(MatchPosition(len(games) + 1, board.copy(), move))
                board.push(move)
            games.append(positions)
    total = sum(map(len, games))
    if len(games) != expected_games or total != expected_turns:
        raise ValueError(f"{path.name}: expected {expected_games} games and {expected_turns} "
                         f"Deep Blue turns, found {len(games)} and {total}")
    return games


def score_record(score):
    if score is None:
        return None
    score = score.relative
    return {"mate": score.mate()} if score.is_mate() else {"cp": score.score()}


def analyse(engine, board, *, depth, nodes, game, root_move=None):
    """Read only completed scored iterations. Keep display times out of the report."""
    rows = {}
    traces = {}
    host_traces = {}
    host_histograms = {}
    book = False
    book_source = None
    image = None
    offsets = {}
    root_moves = [root_move] if root_move else None
    with engine.analysis(board, chess.engine.Limit(depth=depth, nodes=nodes),
                         game=game, root_moves=root_moves) as analysis:
        for info in analysis:
            message = info.get("string", "")
            if message == "opening book":
                book = True
            elif message.startswith("book_decision "):
                fields = dict(part.split("=", 1) for part in message.split()[1:])
                book_source = fields["source"]
            elif message.startswith("eval_image "):
                image = {key: int(value) for key, value in
                         (part.split("=", 1) for part in message.split()[1:])}
            elif message.startswith("book_offset "):
                fields = dict(part.split("=", 1) for part in message.split()[1:])
                offsets[fields["move"]] = int(fields["cp"])
            elif message.startswith("trace "):
                fields = dict(field.split("=", 1) for field in message.split()[1:])
                iteration = int(fields.pop("depth"))
                traces[iteration] = {key: int(value) for key, value in fields.items() if key != "hash"}
            elif message.startswith("host_trace "):
                fields = dict(field.split("=", 1) for field in message.split()[1:])
                iteration = int(fields.pop("depth"))
                host_traces[iteration] = {key: int(value) for key, value in fields.items()}
            elif message.startswith("host_hist "):
                fields = dict(field.split("=", 1) for field in message.split()[1:])
                iteration = int(fields.pop("depth"))
                host_histograms[iteration] = {
                    name: {} if values == "-" else {int(ply): int(count) for ply, count in
                        (item.split(":", 1) for item in values.split(","))}
                    for name, values in fields.items()
                }
            if "depth" not in info or not info.get("pv") or "score" not in info:
                continue
            variation = info["pv"]
            moves = board.copy(stack=False)
            for move in variation:
                if not moves.is_legal(move):
                    raise ValueError(f"illegal PV move {move} in {board.fen()}")
                moves.push(move)
            rows[info["depth"]] = {
                "move": variation[0].uci(), "san": board.san(variation[0]),
                "score": score_record(info["score"]), "nodes": info.get("nodes"),
                "pv": [move.uci() for move in variation],
            }
        best = analysis.wait().move
    if best is None or not board.is_legal(best) or (root_move and best != root_move):
        raise ValueError(f"unexpected bestmove {best} in {board.fen()}")
    for iteration, row in rows.items():
        if iteration in traces:
            row["trace"] = traces[iteration]
        if iteration in host_traces:
            row["host_trace"] = host_traces[iteration]
        if iteration in host_histograms:
            row["host_histogram"] = host_histograms[iteration]
    return {"bestmove": best.uci(), "book": book, "book_source": book_source, "iterations": rows,
            "evaluation_image": image, "book_offsets": offsets}


def candidate_comparison(best, recorded):
    if best is None or recorded is None:
        return {"category": "incomplete"}
    a, b = best["score"], recorded["score"]
    if a is None or b is None:
        return {"category": "incomplete"}
    if "mate" in a or "mate" in b:
        return {"category": "mate_score", "best": a, "recorded": b}
    gap = a["cp"] - b["cp"]
    if gap < 0:
        category = "restricted_higher"
    elif gap == 0:
        category = "same_reported_score"
    elif gap <= NEAR_GAP_CP:
        category = "within_15_cp"
    elif gap < LARGE_GAP_CP:
        category = "16_to_49_cp"
    else:
        category = "50_cp_or_more"
    return {"category": category, "gap_cp": gap,
            "best_cp": a["cp"], "recorded_cp": b["cp"]}


def score_order(score):
    if "mate" not in score:
        return (1, score["cp"])
    mate = score["mate"]
    return (2, -mate) if mate > 0 else (0, -mate)


def root_ranking(engine, position, rows, depth, nodes):
    candidates = []
    for move in sorted(position.board.legal_moves, key=chess.Move.uci):
        result = analyse(engine, position.board, depth=depth, nodes=nodes,
                         game=position.game, root_move=move)
        iteration = result["iterations"].get(depth)
        candidates.append({"move": move.uci(), "score": iteration["score"] if iteration else None})
    known = [entry for entry in candidates if entry["score"] is not None]
    ranking = {"depth": depth, "scored": len(known), "legal": len(candidates),
               "candidates": candidates, "rank": None}
    if len(known) != len(candidates):
        return ranking
    known.sort(key=lambda entry: score_order(entry["score"]), reverse=True)
    target = next(entry for entry in known if entry["move"] == position.recorded.uci())
    key = score_order(target["score"])
    better = sum(score_order(entry["score"]) > key for entry in known)
    equal = sum(score_order(entry["score"]) == key for entry in known)
    ranking["rank"] = [better + 1, better + equal]
    ranking["gap"] = candidate_comparison(known[0], target)
    normal = rows.get(depth)
    ranking["unrestricted_leader_among_best"] = (
        any(entry["move"] == normal["move"] and score_order(entry["score"]) == score_order(known[0]["score"])
            for entry in known) if normal else None
    )
    return ranking


def search_case(engine, position, args):
    result = analyse(engine, position.board, depth=max(args.depths), nodes=args.nodes,
                     game=position.game)
    row = {**position.record(), **result}
    row["first_recorded_leader"] = next((depth for depth, iteration in result["iterations"].items()
                                         if iteration["move"] == row["recorded"]), None)
    if args.rank_depth:
        row["root_ranking"] = root_ranking(engine, position, result["iterations"], args.rank_depth, args.nodes)
    if args.repeat:
        verification = analyse(engine, position.board, depth=max(args.depths), nodes=args.nodes,
                               game=position.game)
        row["repeatable"] = result == verification
    if args.score_depth and args.rank_depth != args.score_depth:
        best = result["iterations"].get(args.score_depth)
        if best is not None and best["move"] == row["recorded"]:
            comparison = {"category": "exact_move"}
        elif best is not None:
            forced = analyse(engine, position.board, depth=args.score_depth, nodes=args.nodes,
                             game=position.game, root_move=position.recorded)
            comparison = candidate_comparison(best, forced["iterations"].get(args.score_depth))
        else:
            comparison = {"category": "incomplete"}
        row["candidate_comparison"] = comparison
    return row


def book_evidence(position):
    if position.game != BOOK_DECISIONS["game"] or chess.COLOR_NAMES[position.board.turn] != BOOK_DECISIONS["side"]:
        return "unknown"
    move = position.board.fullmove_number
    return next((item["classification"] for item in BOOK_DECISIONS["intervals"]
                 if item["first"] <= move <= item["last"]), "unknown")


def book_case(engine, position, args, baseline_rows):
    record = position.record()
    baseline = baseline_rows.get(position.key)
    if baseline is None or args.book_depth not in baseline["iterations"]:
        engine.configure({"OwnBook": False})
        baseline = analyse(engine, position.board, depth=args.book_depth, nodes=args.nodes, game=position.game)
    engine.configure({"OwnBook": True})
    enabled = analyse(engine, position.board, depth=args.book_depth, nodes=args.nodes, game=position.game)
    baseline_move = baseline["iterations"].get(args.book_depth, {}).get("move")
    enabled_move = (enabled["bestmove"] if enabled["book"]
                    else enabled["iterations"].get(args.book_depth, {}).get("move"))
    evidence = book_evidence(position)
    known_offset = (BOOK_DECISIONS["played_move_bonus_points"].get(str(position.board.fullmove_number))
                    if evidence == "documented_extended_book_bonus" else None)
    return {**record, "historical_book_evidence": evidence,
            "historical_offset_cp": known_offset,
            "neoblue_recorded_offset_cp": enabled["book_offsets"].get(record["recorded"]),
            "neoblue_book_offsets": enabled["book_offsets"],
            "book_off": baseline_move, "book_on": enabled_move, "immediate_book": enabled["book"],
            "neoblue_book_source": enabled["book_source"]}


def engine_options(engine, args):
    options = {"Mode": "Deterministic", "Threads": 1, "Hash": args.hash,
               "OwnBook": False, "Diagnostics": True, "BookFile": str(args.book_file.resolve())}
    for value, option in ((args.extended_book, "Extended Book File"), (args.override_book, "Book Override File")):
        if value:
            options[option] = str(value.resolve())
    for specification in args.option:
        name, separator, value = specification.partition("=")
        option = engine.options.get(name)
        if option is None or not separator:
            raise ValueError(f"invalid UCI option {specification!r}; use NAME=VALUE")
        if option.name.casefold() in {key.casefold() for key in options} | {
            "deterministic nodes", "extended book file", "book override file"
        } or option.type == "button":
            raise ValueError(f"{option.name} is controlled by the benchmark")
        options[option.name] = option.parse(value)
    return options


def analyse_game(positions, args, *, check_book=True):
    with chess.engine.SimpleEngine.popen_uci(str(args.engine.resolve())) as engine:
        engine.configure(engine_options(engine, args))
        selected = positions[::args.stride]
        search = [search_case(engine, position, args) for position in selected]
        baseline = {position.key: row for position, row in zip(selected, search)}
        book = [book_case(engine, position, args, baseline) for position in positions
                if check_book and position.board.fullmove_number <= args.book_through]
    return search, book


def replay_summary(rows, depths):
    def agreement(cohort, depth):
        completed = [row for row in cohort if depth in row["iterations"]]
        return {"matched": sum(row["iterations"][depth]["move"] == row["recorded"] for row in completed),
                "completed": len(completed), "attempted": len(cohort)}

    paired = [row for row in rows if all(depth in row["iterations"] for depth in depths)]
    ranked = [row["root_ranking"] for row in rows if "root_ranking" in row]
    complete_ranks = [entry for entry in ranked if entry["rank"] is not None]
    comparable_pair = list(zip(depths, depths[1:]))
    return {
        "per_depth": {depth: agreement(rows, depth) for depth in depths},
        "same_positions": {depth: agreement(paired, depth) for depth in depths},
        "per_game": {game: {depth: agreement([row for row in rows if row["game"] == game], depth)
                            for depth in depths} for game in sorted({row["game"] for row in rows})},
        "from_move_13": {depth: agreement([row for row in rows if row["move_number"] >= 13], depth)
                         for depth in depths},
        "candidate_scores": dict(Counter(row["candidate_comparison"]["category"]
                                         for row in rows if "candidate_comparison" in row)),
        "depth_sensitivity": {
            f"{a}_to_{b}": {
                "paired": len(shared),
                "leader_changes": sum(row["iterations"][a]["move"] != row["iterations"][b]["move"]
                                      for row in shared),
                "agreement_gain": sum(row["iterations"][a]["move"] != row["recorded"]
                                      and row["iterations"][b]["move"] == row["recorded"] for row in shared),
                "agreement_loss": sum(row["iterations"][a]["move"] == row["recorded"]
                                      and row["iterations"][b]["move"] != row["recorded"] for row in shared),
            }
            for a, b in comparable_pair
            for shared in [[row for row in rows if a in row["iterations"] and b in row["iterations"]]]
        },
        "repeatability": {"attempted": sum("repeatable" in row for row in rows),
                          "identical": sum(row.get("repeatable", False) for row in rows)},
        "root_ranking": {
            "attempted": len(ranked), "complete": len(complete_ranks),
            "top_k": {k: {"possible": sum(entry["rank"][0] <= k for entry in complete_ranks),
                          "certain": sum(entry["rank"][1] <= k for entry in complete_ranks)} for k in (1, 3, 5)},
            "rank_counts": dict(Counter(entry["rank"][0] for entry in complete_ranks)),
            "gap_counts": dict(Counter(entry["gap"]["category"] for entry in complete_ranks)),
            "unrestricted_leader_among_best": sum(entry["unrestricted_leader_among_best"] is True
                                                  for entry in complete_ranks),
        },
        "activation": {
            depth: {counter: sum(bool(row["iterations"][depth].get("trace", {}).get(counter))
                                 for row in rows if depth in row["iterations"])
                    for counter in ACTIVITY_COUNTERS}
            for depth in depths
        },
    }


def book_summary(rows):
    def summarize(cohort):
        paired = [row for row in cohort if row["book_off"] and row["book_on"]]
        immediate = [row for row in cohort if row["immediate_book"]]
        return {"positions": len(cohort), "paired": len(paired),
                "matched_off": sum(row["book_off"] == row["recorded"] for row in paired),
                "matched_on": sum(row["book_on"] == row["recorded"] for row in paired),
                "immediate_moves": len(immediate),
                "immediate_matches": sum(row["book_on"] == row["recorded"] for row in immediate),
                "enabled_only_matches": sum(row["book_off"] != row["recorded"]
                                            and row["book_on"] == row["recorded"] for row in paired),
                "disabled_only_matches": sum(row["book_off"] == row["recorded"]
                                             and row["book_on"] != row["recorded"] for row in paired)}

    groups = sorted({row["historical_book_evidence"] for row in rows})
    return {"all": summarize(rows),
            "neoblue_immediate_book": summarize([row for row in rows if row["immediate_book"]]),
            "neoblue_search_only": summarize([row for row in rows if not row["immediate_book"]
                                              and not row.get("neoblue_book_offsets")]),
            "neoblue_search_with_offsets": summarize([row for row in rows if not row["immediate_book"]
                                                      and row.get("neoblue_book_offsets")]),
            "ibm_documented_book": summarize([row for row in rows if row["historical_book_evidence"] in {
                "documented_direct_book", "documented_automatic_extended_book"}]),
            "ibm_documented_search_exclusive": summarize([row for row in rows
                if row["historical_book_evidence"] == "documented_search_without_extended_bonus"]),
            "by_historical_source": {kind: summarize([row for row in rows
                                                       if row["historical_book_evidence"] == kind])
                                     for kind in groups}}


def reference_comparison(rows, key, recorded):
    host, low = REFERENCE[key]
    paired = []
    for iteration, (expected_host, low_ply) in enumerate(zip(host, low), FIRST_ITERATION):
        measured = rows.get(iteration, {}).get("trace")
        if measured is None:
            continue
        combined = measured["max_combined_ply"]
        paired.append({"iteration": iteration, "expected_host": expected_host,
                       "measured_host": measured["max_host_ply"],
                       "expected_combined_range": [low_ply, low_ply + COMBINED_RANGE_WIDTH],
                       "measured_combined": combined,
                       "combined_inside_range": low_ply <= combined <= low_ply + COMBINED_RANGE_WIDTH})
    archive = MATCH_LEADERS[key]
    return {"deep_blue_jr_same_iteration": paired, "full_match_reference": archive,
            "full_match_same_iteration": [
                {"iteration": iteration, "expected_move": move, "measured_move": rows[iteration]["move"]}
                for iteration, move in archive.get("completed_iteration_leaders", {}).items()
                if iteration in rows
            ],
            "first_recorded_leader": next((iteration for iteration, row in sorted(rows.items())
                                          if row["move"] == recorded), None),
            "first_earlier_archive_leader": next((iteration for iteration, row in sorted(rows.items())
                                                 if row["move"] == archive["early_leader"]), None)}


def archived_traces(engine, games, args):
    positions = {position.key: position for game in games for position in game}
    output = []
    for key in REFERENCE:
        position = positions[key]
        result = analyse(engine, position.board, depth=None, nodes=args.trace_nodes, game=position.game)
        output.append({**position.record(), **result,
                       **reference_comparison(result["iterations"], key, position.recorded.uci())})
    return output


def match_log_checks(engine, games, nodes):
    positions = {position.key: position for game in games for position in game}
    output = []
    for entry in json.loads(MATCH_LOG_EXCERPTS.read_text(encoding="utf-8")):
        side = {"white": chess.WHITE, "black": chess.BLACK}[entry["side"]]
        position = positions[entry["game"], entry["turn"], side]
        if position.board.parse_san(entry["played_san"]) != position.recorded:
            raise ValueError(f"match log fixture disagrees with the recorded game: {entry}")
        completed = []
        for depth, san, score, logged_t in entry["completed"]:
            move = position.board.parse_san(san)
            completed.append({"iteration": depth, "move": move.uci(), "san": san,
                              "score": score, "logged_t": logged_t})
        row = {**entry, "completed": completed, "position": position.record()}
        if nodes:
            result = analyse(engine, position.board, depth=completed[-1]["iteration"],
                             nodes=nodes, game=position.game)
            row["neo_blue"] = result
            row["overlap"] = [ref["iteration"] for ref in completed
                              if ref["iteration"] in result["iterations"]]
        output.append(row)
    return {"input": input_identity(MATCH_LOG_EXCERPTS), "software_visit_cap": nodes,
            "excerpts": output}


def read_json(path):
    data = path.read_bytes()
    return json.loads(gzip.decompress(data) if path.suffix == ".gz" else data)


def pv_prefix_length(first, second):
    for index, (a, b) in enumerate(zip(first, second)):
        if a != b:
            return index
    return min(len(first), len(second))


def ibm_log_overlap(path, rows):
    logs = read_json(path)
    scores = {}
    for game, log in enumerate(logs["games"], 1):
        for turn in log["turns"]:
            leaders = {}
            for event in turn["events"]:
                if (event["kind"] == "score" and event["phase"] == "on_clock"
                    and event.get("scope", "played") == "played"
                    and event["iteration"] and not event["timeout"]
                    and not event.get("reused_or_provisional") and event.get("pv_first")):
                    leaders[event["iteration"][0]] = event
            scores[game, turn["turn"], turn["side"]] = (turn, leaders)
    compared = []
    for row in rows:
        key = row["game"], row["move_number"], row["color"]
        played, leaders = scores[key]
        if (row["recorded"] != played["move"] or
            ("position" in played and row.get("history") != played["position"]["history"])):
            raise ValueError(f"IBM telemetry PGN mismatch at {key}")
        board = chess.Board(row["fen"])
        for depth in sorted(leaders.keys() & row["iterations"].keys()):
            leader = leaders[depth]
            if not board.is_legal(chess.Move.from_uci(leader["pv_first"])):
                continue
            result = row["iterations"][depth]
            measured = result["move"]
            pv = leader.get("pv", {}).get("moves")
            comparable = min(len(pv), len(result["pv"])) if pv else 0
            prefix = pv_prefix_length(pv, result["pv"]) if comparable else None
            compared.append({"game": key[0], "turn": key[1], "side": key[2], "iteration": depth,
                             "ibm_move": leader["pv_first"], "ibm_line": leader["line"],
                             "ibm_score_points": leader["score"], "neoblue_score": result["score"],
                             "neoblue_move": measured, "agreed": measured == leader["pv_first"],
                             "pv_prefix_plies": prefix, "comparable_pv_plies": comparable})
    return {"input": input_identity(path), "paired": len(compared),
            "agreed": sum(row["agreed"] for row in compared),
            "sum_prefix_plies": sum(row["pv_prefix_plies"] or 0 for row in compared),
            "sum_comparable_plies": sum(row["comparable_pv_plies"] for row in compared),
            "iterations": compared}


def behavior_checks(engine, args):
    # Independent rule/endgame fixtures, with no played match moves as targets.
    underpromotion_score = {"mate_sign": 1}
    if engine_options(engine, args).get("Historical Endgames"):
        underpromotion_score["theoretical_cp"] = 20000
    cases = [
        ("rook underpromotion avoids stalemate", "8/k1P5/2K5/8/8/8/8/8 w - - 0 1", [],
         "c7c8r", underpromotion_score),
        ("queen mate in one", "7k/5K2/6Q1/8/8/8/8/8 w - - 0 1", [], None, {"mate": 1}),
        ("rook-pawn fortress", "k7/P7/K7/8/8/8/8/8 w - - 0 1", [], None, {"cp": 0}),
        ("quiet threefold claim", "7k/8/8/8/8/8/4Q3/K7 w - - 0 1",
         ["a1a2", "h8g8", "a2a1", "g8h8", "a1a2", "h8g8", "a2a1"], "g8h8", {"cp": 0}),
    ]
    checks = []
    for name, fen, history, move, expected in cases:
        board = chess.Board(fen)
        for previous in history:
            board.push_uci(previous)
        result = analyse(engine, board, depth=1, nodes=args.nodes, game=name)
        row = result["iterations"].get(1, {})
        score = row.get("score") or {}
        if "mate_sign" in expected:
            score_ok = (score.get("mate", 0) > 0
                        or ("theoretical_cp" in expected and score.get("cp") == expected["theoretical_cp"]))
        else:
            score_ok = score == expected
        checks.append({"name": name, "initial_fen": fen, "history": history,
                       "expected_move": move, "expected_score": expected, "actual": row,
                       "passed": score_ok and (move is None or row.get("move") == move)})
    return checks


def input_identity(path):
    if not path:
        return None
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    return {"name": path.name, "sha256": digest.hexdigest()}


def compare_reports(previous, current):
    if previous.get("version") != current["version"]:
        raise ValueError("baseline report has a different schema version")
    if previous["inputs"]["pgn"]["sha256"] != current["inputs"]["pgn"]["sha256"]:
        raise ValueError("baseline report needs the same match PGN")
    for setting in ("stride", "nodes", "hash"):
        if previous["settings"][setting] != current["settings"][setting]:
            raise ValueError(f"baseline report needs the same {setting} setting")

    available = sorted(set(previous["settings"]["depths"]) & set(current["settings"]["depths"]))
    if not available:
        raise ValueError("baseline report and current run share no requested depths")
    report = {"engine": previous["engine"], "options": previous["settings"]["option"],
              "per_depth": compare_replies(previous["search"], current["search"], available)}
    old_corpora = previous.get("reference_games", {})
    report["reference_games"] = {}
    for name, new in current.get("reference_games", {}).items():
        if name in old_corpora:
            old = old_corpora[name]
            if old["pgn"]["sha256"] != new["pgn"]["sha256"]:
                raise ValueError(f"baseline report needs the same {name} PGN")
            report["reference_games"][name] = compare_replies(old, new, available)
    return report


def compare_replies(previous, current, depths):
    def key(row):
        return row["game"], row["move_number"], row["color"]

    prior = {key(row): row for row in previous["positions"]}
    comparisons = {}
    for depth in depths:
        paired = []
        for row in current["positions"]:
            old = prior.get(key(row), {}).get("iterations", {}).get(str(depth))
            new = row["iterations"].get(depth)
            if old and new:
                paired.append((old["move"], new["move"], row["recorded"]))
        comparisons[depth] = {
            "completed_by_both": len(paired),
            "matched_before": sum(a == target for a, _, target in paired),
            "matched_after": sum(b == target for _, b, target in paired),
            "gained": sum(a != target and b == target for a, b, target in paired),
            "lost": sum(a == target and b != target for a, b, target in paired),
            "changed": sum(a != b for a, b, _ in paired),
        }
    return comparisons


def reference_replays(args):
    reports = {}
    for name, (filename, game_count, turn_count) in REFERENCE_CORPORA.items():
        path = ROOT / "data" / filename
        games = load_games(path, game_count, turn_count)
        with ThreadPoolExecutor(max_workers=min(args.jobs, len(games))) as workers:
            results = list(workers.map(lambda game: analyse_game(game, args, check_book=False), games))
        rows = [row for game, _ in results for row in game]
        reports[name] = {"pgn": input_identity(path), "summary": replay_summary(rows, args.depths),
                         "positions": rows}
    return reports


def print_summary(report):
    print("\nBook-off match replay")
    replay = report["search"]["summary"]
    for depth, scores in replay["per_depth"].items():
        paired = replay["same_positions"][depth]
        print(f"  depth {depth}: {scores['matched']}/{scores['completed']} agreed, "
              f"{scores['completed']}/{scores['attempted']} completed | "
              f"shared cohort {paired['matched']}/{paired['completed']}")
    if replay["candidate_scores"]:
        print("  candidate comparisons:", ", ".join(f"{name}={n}" for name, n in
                                                    sorted(replay["candidate_scores"].items())))
    if ranking := replay["root_ranking"]["complete"]:
        for k, score in replay["root_ranking"]["top_k"].items():
            print(f"  ranked top-{k}: {score['certain']} to {score['possible']} of {ranking} (ties)")
    repeat = replay["repeatability"]
    if repeat["attempted"]:
        print(f"  repeated search: {repeat['identical']}/{repeat['attempted']} identical")
    print("\nBook on/off")
    book = report["book"]["summary"]["all"]
    print(f"  {book['matched_off']}/{book['paired']} off, {book['matched_on']}/{book['paired']} on | "
          f"{book['immediate_moves']}/{book['positions']} immediate book moves "
          f"({book['immediate_matches']} agreed)")
    print(f"  matches exclusive to enabled book: {book['enabled_only_matches']} | "
          f"exclusive to disabled book: {book['disabled_only_matches']}")
    print("\nPublished positions")
    for trace in report["traces"]:
        overlap = len(trace["deep_blue_jr_same_iteration"])
        print(f"  game {trace['game']}, move {trace['move_number']}: "
              f"depth {max(trace['iterations'], default=0)}, "
              f"played move first led at {trace['first_recorded_leader'] or 'unobserved'}, "
              f"{overlap} overlapping Deep Blue Jr. iterations")
    excerpts = report["full_system_logs"]["excerpts"]
    if report["full_system_logs"]["software_visit_cap"]:
        matched = sum(bool(excerpt["overlap"]) for excerpt in excerpts)
        print(f"  IBM full-system excerpts: {matched}/{len(excerpts)} with overlapping iterations")
    if overlap := report.get("ibm_log_overlap"):
        print(f"  IBM full-system on-clock coordinate leaders: {overlap['agreed']}/{overlap['paired']} agreed")
        print(f"  IBM PV agreement: {overlap['sum_prefix_plies']}/{overlap['sum_comparable_plies']} "
              "comparable plies matched before the first divergence")
    checks = report["behavior_checks"]
    print(f"\nIndependent behavior checks: {sum(check['passed'] for check in checks)}/{len(checks)} passed")
    if "baseline_comparison" in report:
        print("\nPrevious build comparison (completed by both)")
        for depth, row in report["baseline_comparison"]["per_depth"].items():
            print(f"  depth {depth}: {row['matched_before']} to {row['matched_after']} "
                  f"of {row['completed_by_both']} | gained {row['gained']}, lost {row['lost']}")
    for name, corpus in report.get("reference_games", {}).items():
        print(f"\n{name} (book off)")
        previous = report.get("baseline_comparison", {}).get("reference_games", {}).get(name, {})
        for depth, row in corpus["summary"]["per_depth"].items():
            later = corpus["summary"]["from_move_13"][depth]
            comparison = previous.get(depth)
            paired = (f" | paired baseline {comparison['matched_before']} to "
                      f"{comparison['matched_after']} of {comparison['completed_by_both']}"
                      if comparison else "")
            print(f"  depth {depth}: {row['matched']}/{row['completed']} agreed, "
                  f"{row['completed']}/{row['attempted']} completed | from move 13: "
                  f"{later['matched']}/{later['completed']}{paired}")


def parse_args():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("engine", type=Path)
    parser.add_argument("--pgn", type=Path, default=MATCH_PGN)
    parser.add_argument("--reference-games", action="store_true",
                        help="also replay the Junior, 1996 and 1995 corpora with separate book-off scores")
    parser.add_argument("--depths", type=int, nargs="+", default=[1, 3, 4])
    parser.add_argument("--score-depth", type=int, default=None,
                        help="compare the recorded candidate's score at this depth; 0 disables it")
    parser.add_argument("--rank-depth", type=int, default=0,
                        help="rank every legal move by a separate restricted-root search at this depth")
    parser.add_argument("--repeat", action="store_true", help="repeat each unrestricted deterministic search")
    parser.add_argument("--stride", type=int, default=4, help="sample every Nth Deep Blue turn per game")
    parser.add_argument("--nodes", type=int, default=500_000, help="per-call replay and book visit cap")
    parser.add_argument("--trace-nodes", type=int, default=1_000_000)
    parser.add_argument("--match-log-nodes", type=int, default=0,
                        help="software visits for each full-system excerpt, 0 validates fixtures only")
    parser.add_argument("--ibm-telemetry", type=Path,
                        help="also compare on-clock iteration leaders using output from import_ibm_logs.py")
    parser.add_argument("--book-depth", type=int, default=1)
    parser.add_argument("--book-through", type=int, default=30, help="last full move to test against the book")
    parser.add_argument("--book-file", type=Path, default=SEED_BOOK)
    parser.add_argument("--extended-book", type=Path)
    parser.add_argument("--override-book", type=Path)
    parser.add_argument("--hash", type=int, default=4)
    parser.add_argument("--jobs", type=int, default=4, help="independent game processes")
    parser.add_argument("--option", action="append", default=[], metavar="NAME=VALUE",
                        help="set a NeoBlue option for an ablation study")
    parser.add_argument("--output", type=Path, help="write an auditable JSON report")
    parser.add_argument("--compare", type=Path, help="compare with a previously written JSON report")
    parser.add_argument("--require-behavior-checks", action="store_true", help="fail if an independent check fails")
    args = parser.parse_args()
    args.depths = sorted(set(args.depths))
    if args.score_depth is None:
        args.score_depth = 3 if 3 in args.depths else max(args.depths)
    if (not all(1 <= depth <= 126 for depth in args.depths)
        or args.score_depth not in [0, *args.depths] or args.rank_depth not in [0, *args.depths]
        or not 1 <= args.book_depth <= 126 or args.book_through < 0 or args.match_log_nodes < 0
        or min(args.stride, args.nodes, args.trace_nodes, args.hash, args.jobs) < 1 or args.hash > 4096):
        parser.error("invalid depth, score depth, stride, node cap, hash, book range, or job count")
    for path in (args.engine, args.pgn, args.book_file, args.extended_book, args.override_book,
                 args.compare, args.ibm_telemetry):
        if path is not None and not path.is_file():
            parser.error(f"file does not exist: {path}")
    return args


def main():
    args = parse_args()
    games = load_games(args.pgn, 6, 260)
    previous = read_json(args.compare) if args.compare else None
    print(f"Replaying {sum(len(game[::args.stride]) for game in games)} of 260 turns "
          f"at depths {', '.join(map(str, args.depths))}.", flush=True)
    with ThreadPoolExecutor(max_workers=min(args.jobs, len(games))) as workers:
        results = list(workers.map(lambda game: analyse_game(game, args), games))
    search = [row for game, _ in results for row in game]
    book = [row for _, game in results for row in game]
    with chess.engine.SimpleEngine.popen_uci(str(args.engine.resolve())) as engine:
        engine.configure(engine_options(engine, args))
        traces = archived_traces(engine, games, args)
        full_system_logs = match_log_checks(engine, games, args.match_log_nodes)
        checks = behavior_checks(engine, args)
        engine_name = engine.id.get("name")
    report = {
        "version": BENCHMARK_VERSION, "engine": {"name": engine_name, **input_identity(args.engine)},
        "inputs": {"pgn": input_identity(args.pgn), "repertoire": input_identity(args.book_file),
                   "extended_book": input_identity(args.extended_book),
                   "override_book": input_identity(args.override_book)},
        "settings": {key: getattr(args, key) for key in (
            "depths", "score_depth", "stride", "nodes", "trace_nodes", "book_depth", "book_through",
            "hash", "option", "rank_depth", "repeat")},
        "sources": SOURCES,
        "search": {"summary": replay_summary(search, args.depths), "positions": search},
        "book": {"summary": book_summary(book), "positions": book},
        "traces": traces, "behavior_checks": checks,
        "full_system_logs": full_system_logs,
    }
    if args.reference_games:
        print("Replaying the Junior, 1996 and 1995 references with the same engine settings.", flush=True)
        report["reference_games"] = reference_replays(args)
    if args.ibm_telemetry:
        report["ibm_log_overlap"] = ibm_log_overlap(args.ibm_telemetry, search)
    if previous is not None:
        report["baseline_comparison"] = compare_reports(previous, report)
    print_summary(report)
    if args.output:
        args.output.parent.mkdir(parents=True, exist_ok=True)
        if args.output.suffix == ".gz":
            data = (json.dumps(report, separators=(",", ":")) + "\n").encode("utf-8")
            args.output.write_bytes(gzip.compress(data, mtime=0))
        else:
            args.output.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
        print(f"Report written to {args.output}")
    if args.require_behavior_checks and not all(check["passed"] for check in checks):
        raise SystemExit(1)


if __name__ == "__main__":
    main()
