#!/usr/bin/env python3
"""Validate the archival IBM logs and extract raw search and match telemetry."""

import argparse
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
PV_FIRST = re.compile(r"^\s*[.!?@$a-z]*[PRNBQKprnbqk]([a-h][1-8][a-h][1-8])", re.ASCII)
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
                    turns.append((board.copy(stack=False), move))
                board.push(move)
            games.append(turns)
    return games


def import_log(path, turns):
    raw = path.read_bytes()
    rows, events = [], []
    phase, iteration = "unclassified", None
    lines = raw.decode("ascii", errors="replace").splitlines()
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
                         "moves_to_control": int(remaining),
                         "remaining_seconds": int(minutes) * 60 + int(seconds)})
            events, phase, iteration = [], "unclassified", None
            continue
        if "Guessing " in line:
            phase, iteration = "ponder", None
            events.append({"kind": "guess", "line": line_number, "move_text": line.split("Guessing ", 1)[1].strip()})
        if "[cont]" in line or "[AB " in line:
            phase = "on_clock"
            if "[AB " in line:
                iteration = None
            events.append({"kind": "hit" if "[cont]" in line else "abort_guess", "line": line_number})
        if clock := CLOCK.search(line):
            events.append({"kind": "normal_alarm", "line": line_number, "phase": phase,
                           "calculated_seconds": int(clock[1]), "returning_seconds": int(clock[2])})
            if phase == "unclassified" and "[set_normal_alarm" in line:
                phase = "on_clock"
        if panic := PANIC.search(line):
            events.append({"kind": "panic_alarm", "line": line_number, "relative_seconds": int(panic[1])})
        if worker := WORKER.search(line):
            events.append({"kind": "worker_sample", "line": line_number,
                           "logged_t": int(worker[1]), "jobs": int(worker[2])})
        if line.startswith("Ebook:"):
            offsets = re.findall(r"\((\S+)\s+([+-]?\d+)\)", line)
            events.append({"kind": "extended_book", "line": line_number, "phase": phase,
                           "offsets": [[move, int(points)] for move, points in offsets]})
        if label := ITERATION.match(line):
            iteration = list(map(int, label.groups()))
        if score := SCORE.search(line):
            pv = PV_FIRST.match(lines[line_number]) if line_number < len(lines) else None
            event = {"kind": "score", "line": line_number, "phase": phase,
                     "iteration": iteration, "score": int(score[1]), "logged_t": int(score[2]),
                     "timeout": "[TIMEOUT]" in line}
            if score[3]:
                event["raw_depth_fields"] = list(map(int, score[3].split("/")))
            if pv:
                event["pv_first"] = pv[1].lower()
            events.append(event)
        elif iteration and (labels := LABELS.findall(line)):
            events.append({"kind": "leader_update", "line": line_number, "phase": phase,
                           "iteration": iteration, "candidates": [[move, int(score)] for move, score in labels]})
    if len(rows) != len(turns):
        raise ValueError(f"{path}: found {len(rows)} played moves, expected {len(turns)}")
    return {"name": path.name, "sha256": hashlib.sha256(raw).hexdigest(), "turns": rows}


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
    parser.add_argument("--pgn", type=Path, default=ROOT / "data" / "kasparov-deep-blue-1997.pgn")
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    games = expected_turns(args.pgn)
    if len(games) != 6:
        parser.error("six PGN games are required")
    reports = [import_log(path, turns) for path, turns in zip(args.logs, games)]
    output = {"games": reports, "normal_clock_fit": clock_fit(reports)}
    args.output.write_text(json.dumps(output, separators=(",", ":")) + "\n", encoding="utf-8")
    print(f"Validated {sum(len(report['turns']) for report in reports)} played moves across six logs.")


if __name__ == "__main__":
    main()
