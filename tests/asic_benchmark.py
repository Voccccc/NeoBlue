#!/usr/bin/env python3
"""Check the standalone ASIC at IBM's two published Deep Blue Jr. positions."""

import argparse
import gzip
import json
from pathlib import Path
import subprocess

from accuracy_benchmark import MATCH_PGN, input_identity
from deep_blue_traces import REFERENCE, FIRST_ITERATION, COMBINED_RANGE_WIDTH, reference_positions

MODES = {
    "full_evaluation": "",
    "fast_window_80": " fast_window 80",
    "attacking_mask_two_plies": " attacks 2",
}


def probe_rows(executable, board, budget):
    full_history = " ".join(move.uci() for move in board.move_stack)
    position = f"position fen {board.root().fen()} moves {full_history}"
    probes = [(depth, threshold, mode, f"probe depth {depth} threshold {threshold} nodes {budget}{parameters}")
              for depth in (4, 5) for threshold in (-40, 0, 40) for mode, parameters in MODES.items()]
    repeated = probes[:1]
    commands = [position, *(probe[3] for probe in probes + repeated), "quit"]
    process = subprocess.run([str(executable.resolve())], input="\n".join(commands) + "\n",
                             capture_output=True, text=True, check=True, timeout=240)
    lines = process.stdout.splitlines()
    if len(lines) != len(commands) - 1 or not lines[0].startswith("ok checksum="):
        raise ValueError(process.stdout)
    if lines[1] != lines[-1]:
        raise AssertionError("probe command produced a different result when repeated")
    rows = []
    for (depth, threshold, mode, _), result in zip(probes, lines[1:-1], strict=True):
        data = dict(field.split("=", 1) for field in result.split()[1:])
        witness = [] if data["witness"] == "-" else data["witness"].split(",")
        copy = board.copy(stack=False)
        for move in witness:
            copy.push_uci(move)
        if witness and data["status"] != "at_least":
            raise ValueError("incomplete or failed command returned a witness")
        metrics = {name: int(value) for name, value in data.items() if name not in {"status", "witness"}}
        if metrics["threshold"] != threshold or metrics["nodes"] != metrics["full"] + metrics["q"]:
            raise ValueError(result)
        if metrics["nodes"] > budget or metrics["slow"] + metrics["fast_decisions"] != metrics["fast"]:
            raise ValueError(result)
        rows.append({"depth": depth, "configuration": mode, "status": data["status"],
                     "witness": witness, **metrics})
    for depth in (4, 5):
        completed = [row for row in rows if row["depth"] == depth and row["configuration"] == "full_evaluation"
                     and row["status"] in {"at_least", "below"}]
        states = [row["status"] for row in completed]
        if states != sorted(states):
            raise AssertionError("full-evaluation bounds violate threshold ordering")
    return {"checksum": lines[0].split("=", 1)[1], "repeated_probe_identical": True, "probes": rows}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("asic", type=Path)
    parser.add_argument("--nodes", type=int, default=50000)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    if args.nodes < 1:
        parser.error("--nodes must be positive")
    report = {"engine": input_identity(args.asic), "pgn": input_identity(MATCH_PGN),
              "node_budget_per_command": args.nodes, "positions": []}
    for key, board, recorded in reference_positions(MATCH_PGN):
        host, combined = REFERENCE[key]
        data = probe_rows(args.asic, board, args.nodes)
        row = {"game": key[0], "turn": key[1], "white_to_move": key[2], "fen": board.fen(),
               "recorded": recorded.uci(), "ibm_junior_combined_depths": {
                   "first_iteration": FIRST_ITERATION, "host_maximum": host,
                   "combined_minimum": combined, "combined_range_width": COMBINED_RANGE_WIDTH}, **data}
        report["positions"].append(row)
        completed = sum(probe["status"] in {"at_least", "below"} for probe in row["probes"])
        print(f"Game {key[0]} turn {key[1]}: {completed}/{len(row['probes'])} completed chip commands", flush=True)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    raw = (json.dumps(report, separators=(",", ":")) + "\n").encode("utf-8")
    args.output.write_bytes(gzip.compress(raw, mtime=0) if args.output.suffix == ".gz" else raw)


if __name__ == "__main__":
    main()
