#!/usr/bin/env python3
"""Compare paired IBM root static evaluations and NeoBlue's two evaluators."""

import argparse
from collections import Counter
import gzip
import json
from pathlib import Path
import re
from statistics import mean, median
import subprocess

from accuracy_benchmark import ROOT, chess, input_identity, read_json


RECEIVED = re.compile(r"^[pnbrqk]?([a-h][1-8][a-h][1-8])(?:=?([qrbn]))?$", re.I)


def paired_roots(archive):
    exclusions = Counter()
    rows = []
    for game_number, game in enumerate(archive["games"], 1):
        for turn in game["turns"]:
            position = turn["position"]
            history = position["history"]
            root = None
            for event in turn["events"]:
                kind = event["kind"]
                if kind == "guess":
                    root = ("matching_ponder" if history and event["actually_played"]
                            and event["move"] == history[-1] else None)
                elif kind == "abort_guess":
                    root = None
                elif kind == "received_move":
                    match = RECEIVED.fullmatch(event["move_text"])
                    move = (match[1] + (match[2] or "")).lower() if match else None
                    root = "received_actual" if history and move == history[-1] else None
                elif kind == "hit" and root == "matching_ponder":
                    root = "matching_ponder"
                elif kind == "root_evaluation":
                    argument, score, softinc = event["fields"]
                    source = root or ("played_scope" if event["scope"] == "played" else None)
                    if not (source and argument == 0):
                        exclusions["unpaired_static_events"] += 1
                        continue
                    rows.append({"game": game_number, "turn": turn["turn"], "side": turn["side"],
                                 "line": event["line"], "source": source, "ibm_fulleval": score,
                                 "ibm_softinc": softinc, **position})
    return rows, dict(exclusions)


def send(proc, command):
    proc.stdin.write(command + "\n")
    proc.stdin.flush()


def query(proc, command, prefix):
    send(proc, command)
    lines = []
    for line in proc.stdout:
        lines.append(line.strip())
        if line.startswith("info string " + prefix + " "):
            return lines
    raise RuntimeError(f"missing diagnostic {prefix}")


def fields(line):
    return dict(item.split("=", 1) for item in line.split()[3:] if "=" in item)


def position_command(row):
    return "position fen " + row["initial_fen"] + (" moves " + " ".join(row["history"]) if row["history"] else "")


def measure(proc, rows):
    for row in rows:
        send(proc, position_command(row))
        legacy = fields(query(proc, "evallegacy", "eval_legacy")[-1])
        profile = query(proc, "eval", "eval_end")
        new_score = fields(profile[-1])
        row["legacy"] = {name: int(score) for name, score in legacy.items()}
        row["chip"] = {name: int(score) for name, score in new_score.items()}


def compare(rows):
    summary = {}
    for model in ("legacy", "chip"):
        for perspective in ("side_to_move", "total"):
            errors = [row[model][perspective]-row["ibm_fulleval"] for row in rows]
            summary[f"{model}_{perspective}"] = {
                "mean_absolute_difference": mean(map(abs, errors)),
                "median_absolute_difference": median(map(abs, errors)),
                "mean_signed_difference": mean(errors),
                "exact": sum(error == 0 for error in errors),
            }
    return summary


def rook_example(proc, archive):
    row = next(turn["position"] for turn in archive["games"][1]["turns"] if turn["turn"] == 29)
    board = chess.Board(row["initial_fen"])
    for move in row["history"]:
        board.push_uci(move)
    assert board.fen() == row["fen"]
    assert board.piece_at(chess.A4) == chess.Piece(chess.PAWN, chess.WHITE)
    assert board.piece_at(chess.B5) == chess.Piece(chess.PAWN, chess.BLACK)
    assert chess.Move.from_uci("a4b5") in board.legal_moves
    send(proc, position_command(row))
    values = {}
    for name, value in (("file_table", "true"), ("flat_rook_bonus", "false")):
        send(proc, "setoption name Deep Blue Rook Files value " + value)
        lines = query(proc, "eval", "eval_end")
        values[name] = next(int(fields(line)["cp"]) for line in lines
                            if line.startswith("info string eval_component family=rooks_on_files "))
    return {"game": 2, "turn": 29, "lever": "a4b5", **row, **values}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("engine", type=Path)
    parser.add_argument("--archive", type=Path, default=ROOT / "data" / "ibm-1997-history.json.gz")
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--interactions", action="store_true")
    args = parser.parse_args()
    archive = read_json(args.archive)
    rows, excluded = paired_roots(archive)
    if not rows:
        raise ValueError("no alignable archive observations")
    with subprocess.Popen([str(args.engine.resolve())], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                          text=True, bufsize=1) as proc:
        if args.interactions:
            send(proc, "setoption name Historical Evaluation Interactions value true")
        measure(proc, rows)
        rook = rook_example(proc, archive)
        send(proc, "quit")
        if proc.wait(timeout=10):
            raise RuntimeError("NeoBlue failed")
    report = {"engine": input_identity(args.engine), "archive": input_identity(args.archive),
              "interactions": args.interactions, "comparison": compare(rows), "pairing": dict(Counter(row["source"] for row in rows)),
              "excluded": excluded, "rook_example": rook, "rows": rows}
    data = (json.dumps(report, separators=(",", ":")) + "\n").encode("utf-8")
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_bytes(gzip.compress(data, mtime=0) if args.output.suffix == ".gz" else data)
    print(json.dumps({key: value for key, value in report.items() if key not in {"rows", "rook_example"}}, indent=2))
    print("Game 2 rook comparison:", {key: rook[key] for key in ("lever", "file_table", "flat_rook_bonus")})


if __name__ == "__main__":
    main()
