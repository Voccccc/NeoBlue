#!/usr/bin/env python3
"""Measure one-feature changes on independent positions without fitting weights."""

import argparse
import json
from pathlib import Path

from accuracy_benchmark import analyse, chess, input_identity


WORKLOADS = {
    "root_image": {
        "fen": "7k/6pp/8/8/3N4/8/PP6/K7 w - - 0 1",
        "depth": 4,
        "settings": {"Root Evaluation Generator": False},
    },
    "hung_extension": {
        "fen": "7k/1r6/8/8/8/8/8/KQ6 w - - 0 1",
        "depth": 4,
        "settings": {"Chip Opponent Hung Extension": True},
    },
    "central_dispatch": {
        "fen": "7k/7p/8/6p1/3N4/8/PP6/K7 w - - 0 1",
        "depth": 6,
        "common": {"Mode": "1997"},
        "settings": {"Threads": 3},
    },
    "host_credits": {
        "fen": "7k/6pp/8/8/3B4/8/PP6/K7 w - - 0 1",
        "depth": 8,
        "settings": {"Historical Extensions": False},
    },
}


def run(engine, name, workload, nodes):
    board = chess.Board(workload["fen"])
    if not board.is_valid():
        raise ValueError(f"invalid workload position {name}: {board.fen()}")
    standard = {"Hash": 4, "Threads": 1, "Mode": "Deterministic", "OwnBook": False,
                "Diagnostics": True, **workload.get("common", {})}
    arms = {}
    for label, options in (("standard", standard), ("changed", {**standard, **workload["settings"]})):
        with chess.engine.SimpleEngine.popen_uci(str(engine.resolve()), timeout=120) as process:
            process.configure(options)
            arms[label] = {"options": options, **analyse(process, board, depth=workload["depth"],
                                                          nodes=nodes, game=name)}
    overlaps = sorted(set(arms["standard"]["iterations"]) & set(arms["changed"]["iterations"]))
    return {"fen": board.fen(), "requested_depth": workload["depth"], "paired_depths": overlaps, **arms}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("engine", type=Path)
    parser.add_argument("--nodes", type=int, default=600_000)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    if not args.engine.is_file() or args.nodes < 1:
        parser.error("an existing engine and a positive node cap are required")
    workloads = {name: run(args.engine, name, workload, args.nodes) for name, workload in WORKLOADS.items()}
    report = {"engine": input_identity(args.engine), "software_visit_cap": args.nodes, "workloads": workloads}
    args.output.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    for name, result in workloads.items():
        print(f"{name}: completed depths {result['paired_depths']}")


if __name__ == "__main__":
    main()
