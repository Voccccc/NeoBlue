#!/usr/bin/env python3
"""Validate the archival IBM logs and extract raw search and match telemetry."""

import argparse
from decimal import Decimal
import gzip
import hashlib
import json
from pathlib import Path
import re
import statistics

import chess
import chess.pgn


PLAYED = re.compile(r"^\s*-->\s*(\d+)\.(\s*\.{2,3})?\s*(\S+)\s*<--\s*(\d+)/(\d+):(\d+)")
ITERATION = re.compile(r"^\s*(?:\[FH: no exit\]\s*)?(\d+)\((\d+)\)")
SCORE = re.compile(r"(?<!\S)([+-]?\d+)\^?\s+T=(\d+)(?:\s+(-?\d+/\d+/\d+))?")
PV_TOKEN = re.compile(r"^[.!?@$+a-z]*([PRNBQKprnbqk]?)([a-h][1-8])([a-h][1-8])([A-Za-z0-9=+/#*.-]*)$")
CASTLE_TOKEN = re.compile(r"^[.!?@$+a-z]*([oO0]-[oO0](?:-[oO0])?)[+#*]?$")
COUNTER = re.compile(r"(?<!\S)(ni|i|ww|a|s|u)(-?\d+(?:\.\d+)?)([KMGBT])\b")
COUNTER_SCALE = {"K": 10**3, "M": 10**6, "G": 10**9, "B": 10**9, "T": 10**12}
CLOCK = re.compile(r"calc_normal_time=(\d+).*?returning=(\d+)")
PANIC = re.compile(r"\[EOPanic at \+(\d+)\]")
WORKER = re.compile(r"\(mess stat: t=(\d+)\).*?jobs=(\d+)")
LABELS = re.compile(r"\[([^\[\]()]+)\]\(([+-]?\d+)\)")
ROOT = Path(__file__).resolve().parents[1]


def expected_turns(pgn):
    games = []
    with pgn.open(encoding="utf-8") as stream:
        while game := chess.pgn.read_game(stream):
            if game.errors:
                raise ValueError(game.errors)
            turns = []
            board = game.board()
            for move in game.mainline_moves():
                if "deep blue" in game.headers["White" if board.turn else "Black"].casefold():
                    turns.append((board.copy(), move))
                board.push(move)
            games.append(turns)
    return games


def verify_archive_pgns(pgn, archived_paths):
    with pgn.open(encoding="utf-8") as stream:
        local = [chess.pgn.read_game(stream) for _ in archived_paths]
    sources = []
    for number, (local_game, path) in enumerate(zip(local, archived_paths), 1):
        with path.open(encoding="utf-8-sig") as stream:
            official = chess.pgn.read_game(stream)
            extra = chess.pgn.read_game(stream)
        if (official is None or extra or official.errors or local_game is None
            or official.headers["Result"] != local_game.headers["Result"]
            or list(official.mainline_moves()) != list(local_game.mainline_moves())):
            raise ValueError(f"complete IBM PGN differs from local game {number}: {path}")
        sources.append({"game": number, "name": path.name, "sha256": hashlib.sha256(path.read_bytes()).hexdigest(),
                        "plies": official.end().ply()})
    return sources


def logged_pv(line, root):
    tokens = [token for token in line.split() if not re.fullmatch(r"[.!?@%$+*]+", token)]
    if not tokens or not (PV_TOKEN.fullmatch(tokens[0]) or CASTLE_TOKEN.fullmatch(tokens[0])):
        return None
    pv = {"text": line.strip(), "moves": []}
    if root is None:
        return pv
    board = root.copy(stack=False)
    for token in tokens:
        try:
            if castle := CASTLE_TOKEN.fullmatch(token):
                move = board.parse_san(castle[1].upper().replace("0", "O"))
            elif coordinate := PV_TOKEN.fullmatch(token):
                source, destination = map(chess.parse_square, coordinate.group(2, 3))
                promotion = re.search(r"(?:=|^)([nbrq])", coordinate[4], re.IGNORECASE)
                promotion_type = chess.PIECE_SYMBOLS.index(promotion[1].lower()) if promotion else None
                choices = [move for move in board.legal_moves if move.from_square == source
                           and move.to_square == destination and
                           (not move.promotion or move.promotion == promotion_type)]
                if len(choices) != 1:
                    break
                move = choices[0]
            else:
                break
        except ValueError:
            break
        pv["moves"].append(move.uci())
        board.push(move)
    pv["complete"] = len(pv["moves"]) == len(tokens)
    return pv


def import_log(path, turns):
    raw = path.read_bytes()
    rows, events = [], []
    phase, iteration = "unclassified", None
    scope, guess_root = "unknown", None
    branch_ready = False
    lines = raw.decode("latin-1").splitlines()
    for line_number, line in enumerate(lines, 1):
        if played := PLAYED.match(line):
            number, black, san, remaining, minutes, seconds = played.groups()
            if len(rows) >= len(turns):
                raise ValueError(f"{path}:{line_number} has an unexpected extra move")
            board, expected = turns[len(rows)]
            if (board.fullmove_number != int(number) or board.turn != (not black)
                or board.parse_san(san.upper() if san.startswith("o-o") else san) != expected):
                raise ValueError(f"{path}:{line_number} does not match the PGN: {line!r}")
            rows.append({"turn": int(number), "side": "white" if board.turn else "black",
                         "move": expected.uci(), "line": line_number, "events": events,
                         "position": {"fen": board.fen(), "initial_fen": board.root().fen(),
                                      "history": [move.uci() for move in board.move_stack]},
                         "moves_to_control": int(remaining),
                         "remaining_seconds": int(minutes) * 60 + int(seconds)})
            events, phase, iteration = [], "unclassified", None
            scope, guess_root, branch_ready = "unknown", None, False
            continue
        actual = turns[len(rows)][0] if len(rows) < len(turns) else None
        if "Guessing " in line:
            phase, iteration = "ponder", None
            scope, guess_root, branch_ready = "guess", None, False
            move_text = line.split("Guessing ", 1)[1].strip()
            if actual and actual.move_stack:
                board = actual.copy()
                board.pop()
                try:
                    board.push_san(move_text.replace("o-o-o", "O-O-O").replace("o-o", "O-O"))
                    guess_root = board
                except ValueError:
                    pass
            events.append({"kind": "guess", "line": line_number, "move_text": move_text,
                           "move": guess_root.peek().uci() if guess_root else None,
                           "actually_played": bool(guess_root and guess_root.peek() == actual.peek())})
        if "get_guess: book moves:" in line:
            entries = re.findall(r"\((\S+)\s+([+-]?\d+)\)", line)
            events.append({"kind": "guess_book", "line": line_number,
                           "entries": [[move, int(weight)] for move, weight in entries]})
        if command := re.search(r"<ch>\s+'([^']+)'", line):
            events.append({"kind": "input", "line": line_number, "text": command[1]})
        if received := re.match(r"^\s*-->\s*(\S+)\s*<--\s*$", line):
            events.append({"kind": "received_move", "line": line_number, "move_text": received[1]})
            if scope == "guess":
                scope, branch_ready = "discarded_guess", True
        if transition := re.search(r"Making time control, new time=(\d+):(\d+)", line):
            events.append({"kind": "time_control", "line": line_number,
                           "remaining_seconds": int(transition[1]) * 60 + int(transition[2])})
        if "[cont]" in line or "[AB " in line:
            phase = "on_clock"
            if "[AB " in line:
                iteration = None
                scope, branch_ready = "discarded_guess", True
            else:
                scope = "played"
            events.append({"kind": "hit" if "[cont]" in line else "abort_guess", "line": line_number})
        if "[set_normal_alarm" in line and scope == "unknown":
            scope = "played"
        if started := re.search(r"Starting at iteration=(\d+)", line):
            if branch_ready or scope == "unknown":
                scope, branch_ready = "played", False
            events.append({"kind": "iteration_start", "line": line_number,
                           "nominal_depth": int(started[1]), "scope": scope})
        if clock := CLOCK.search(line):
            events.append({"kind": "normal_alarm", "line": line_number, "phase": phase,
                           "calculated_seconds": int(clock[1]), "returning_seconds": int(clock[2])})
        if scheduled := re.search(r"going to search for (\d+) seconds", line):
            events.append({"kind": "search_budget", "line": line_number, "seconds": int(scheduled[1])})
        if credit := re.search(r"\bused=(\d+)\].*?\bwas-in_guess=(-?\d+)", line):
            events.append({"kind": "ponder_alarm", "line": line_number,
                           "used_seconds": int(credit[1]), "raw_was_in_guess": int(credit[2])})
        if elapsed := re.search(r"\[et2\s+(-?\d+) sec\]", line):
            events.append({"kind": "elapsed_field", "line": line_number, "field": "et2",
                           "seconds_printed": int(elapsed[1])})
            if phase == "unclassified" and "[set_normal_alarm" in line:
                phase = "on_clock"
        if panic := PANIC.search(line):
            events.append({"kind": "panic_alarm", "line": line_number, "relative_seconds": int(panic[1])})
        if worker := WORKER.search(line):
            events.append({"kind": "worker_sample", "line": line_number,
                           "logged_t": int(worker[1]), "jobs": int(worker[2]),
                           "fields": dict(re.findall(r"\b(\w+)=([\d/]+)", line))})
        if board_eval := re.search(r"root\.fulleval\((-?\d+)\)=(-?\d+)\s+softinc=(-?\d+)", line):
            events.append({"kind": "root_evaluation", "line": line_number, "scope": scope,
                           "fields": list(map(int, board_eval.groups()))})
        if label := ITERATION.match(line):
            iteration = list(map(int, label.groups()))
            if branch_ready:
                scope, branch_ready = "played", False
        for bound in re.finditer(r"\[(FH|FL|FNL)(?::|\s)[^\]]*\]", line):
            events.append({"kind": "bound_event", "line": line_number, "flag": bound[1],
                           "scope": scope, "iteration": iteration, "text": bound[0]})
        if line.startswith("Ebook:"):
            offsets = re.findall(r"\((\S+)\s+([+-]?\d+)\)", line)
            events.append({"kind": "extended_book", "line": line_number, "phase": phase,
                           "offsets": [[move, int(points)] for move, points in offsets]})
        labels = LABELS.findall(line)
        if score := SCORE.search(line):
            root = actual if scope == "played" else guess_root if scope in {"guess", "discarded_guess"} else None
            pv = logged_pv(lines[line_number], root) if line_number < len(lines) else None
            event = {"kind": "score", "line": line_number, "phase": phase,
                     "scope": scope, "reused_or_provisional": "^" in score[0],
                     "iteration": iteration, "score": int(score[1]), "logged_t": int(score[2]),
                     "timeout": "[TIMEOUT]" in line}
            if score[3]:
                event["raw_depth_fields"] = list(map(int, score[3].split("/")))
            if pv:
                event["pv"] = {"line": line_number + 1, **pv}
                if pv["moves"]:
                    event["pv_first"] = pv["moves"][0]
            if labels:
                event["candidates"] = [[move, int(score)] for move, score in labels]
            counters = {key: {"printed": value + unit, "scaled": int(Decimal(value) * COUNTER_SCALE[unit])}
                        for key, value, unit in COUNTER.findall(line)}
            if counters:
                event["work_counters"] = counters
            events.append(event)
        elif labels:
            events.append({"kind": "leader_update", "line": line_number, "phase": phase,
                           "scope": scope, "iteration": iteration,
                           "candidates": [[move, int(score)] for move, score in labels]})
    if len(rows) != len(turns):
        raise ValueError(f"{path}: found {len(rows)} played moves, expected {len(turns)}")
    return {"name": path.name, "sha256": hashlib.sha256(raw).hexdigest(), "turns": rows,
            "post_game_events": events}


def reserve_observations(games):
    buckets = [[] for _ in range(4)]
    for game in games:
        for prior, turn in zip(game["turns"], game["turns"][1:]):
            moves = prior["moves_to_control"]
            if not moves or turn["turn"] > 60:
                continue
            alarm = next((event for event in turn["events"]
                          if event["kind"] == "normal_alarm" and event["phase"] == "on_clock"), None)
            if alarm:
                stage = sum(turn["turn"] > boundary for boundary in (13, 20, 40))
                buckets[stage].append((prior["remaining_seconds"], moves, alarm["calculated_seconds"]))
    return buckets


def clock_fit(games):
    fit, held = reserve_observations(games[:4]), reserve_observations(games[4:])
    if not all(fit) or not all(held):
        return None
    reserves = [50 * round(statistics.median(seconds - moves * alarm
                                            for seconds, moves, alarm in group) / 50)
                for group in fit]

    def evaluate(buckets):
        before, after = [], []
        for reserve, group in zip(reserves, buckets):
            for remaining, moves, normal_alarm in group:
                before.append(abs(remaining * .9 / moves - normal_alarm))
                after.append(abs((remaining - min(remaining / 2, reserve)) / moves - normal_alarm))
        return {"count": len(before), "legacy_mean_absolute_error_s": statistics.mean(before),
                "fitted_mean_absolute_error_s": statistics.mean(after)}

    return {"stage_ends": [13, 20, 40, 60], "reserve_seconds": reserves,
            "fit_games_1_to_4": evaluate(fit), "held_out_games_5_and_6": evaluate(held)}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("logs", type=Path, nargs=6, help="IBM logs in game order, either full or cleaned")
    parser.add_argument("--cleaned", type=Path, nargs=6, help="also extract and cross-check the cleaned IBM logs")
    parser.add_argument("--archive-pgn", type=Path, nargs=6, help="also verify the six published IBM match PGNs")
    parser.add_argument("--pgn", type=Path, default=ROOT / "data" / "kasparov-deep-blue-1997.pgn")
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    games = expected_turns(args.pgn)
    if len(games) != 6:
        parser.error("six PGN games are required")
    reports = [import_log(path, turns) for path, turns in zip(args.logs, games)]
    counts = [len(report["turns"]) for report in reports]
    if counts != [44, 45, 47, 56, 49, 19]:
        raise ValueError(f"unexpected rematch counts: {counts}")
    reference = json.loads((ROOT / "data" / "ibm-junior-depths.json").read_text(encoding="utf-8"))
    book = json.loads((ROOT / "data" / "ibm-book-decisions.json").read_text(encoding="utf-8"))
    for row in reference["positions"]:
        decision = next(turn for turn in reports[row["game"] - 1]["turns"]
                        if turn["turn"] == row["turn"] and turn["side"] == row["side"])
        row.update(decision["position"])
        row["played_move"] = decision["move"]
    output = {"version": 2, "games": reports, "normal_clock_fit": clock_fit(reports),
              "pgn_sha256": hashlib.sha256(args.pgn.read_bytes()).hexdigest(),
              "junior_depth_references": reference, "documented_book_decisions": book}
    if args.cleaned:
        cleaned = [import_log(path, turns) for path, turns in zip(args.cleaned, games)]
        for full, clean in zip(reports, cleaned):
            for a, b in zip(full["turns"], clean["turns"]):
                for field in ("turn", "side", "move", "remaining_seconds", "moves_to_control"):
                    if a[field] != b[field]:
                        raise ValueError(f"full and cleaned log disagree on {field}: {full['name']}:{a['line']}")
        # The two formats have different line numbers and may expose different events.
        for report in cleaned:
            for turn in report["turns"]:
                del turn["position"]
        output["cleaned_games"] = cleaned
    if args.archive_pgn:
        output["official_pgn"] = verify_archive_pgns(args.pgn, args.archive_pgn)
    data = (json.dumps(output, separators=(",", ":")) + "\n").encode("utf-8")
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_bytes(gzip.compress(data, mtime=0) if args.output.suffix == ".gz" else data)
    print(f"Validated {sum(counts)} played moves across six logs.")


if __name__ == "__main__":
    main()
