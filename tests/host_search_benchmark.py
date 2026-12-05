#!/usr/bin/env python3
"""Replay the published Junior positions with host and ASIC metrics separated."""

import argparse
from concurrent.futures import ThreadPoolExecutor
import gzip
import json
from pathlib import Path

from accuracy_benchmark import (
    MATCH_PGN, ROOT, analyse, chess, ibm_log_overlap, input_identity, load_games,
)
from deep_blue_traces import COMBINED_RANGE_WIDTH, FIRST_ITERATION, REFERENCE

TELEMETRY = ROOT / "data" / "ibm-1997-history.json.gz"
JUNIOR = ROOT / "data" / "ibm-junior-depths.json"
CUMULATIVE = (
    "tt_hits", "tt_cutoffs", "tt_stores", "order_hits", "envelope", "cash_events",
    "quarters_spent", "quarters_awarded", "credit_rechecks", "absolute", "singular",
    "binary", "trinary", "offset_commands", "threat_tests", "threat_awards",
    "mate_awards", "influence", "domain", "cutoffs", "first_cutoffs", "scouts",
    "window_rechecks", "no_progress", "resplits", "depth_caps", "root_high",
    "root_low", "root_near_low",
)


def measure(label, executable, position, nodes, depth):
    with chess.engine.SimpleEngine.popen_uci(str(executable.resolve()), timeout=40) as engine:
        options = {"Mode": "Deterministic", "Threads": 1, "Hash": 4, "OwnBook": False,
                   "Diagnostics": True, "Chip Evaluation": True, "Experimental ASIC": True}
        if label == "reconstructed_host":
            options["Reconstructed Host"] = True
        engine.configure(options)
        result = analyse(engine, position.board, depth=depth, nodes=nodes, game=position.game)
    widths = []
    measured = {**position.record(), **result}
    host, combined = REFERENCE[position.key]
    previous = {}
    for iteration, row in result["iterations"].items():
        trace = row["trace"]
        if row["nodes"] != sum(trace[name] for name in
                               ("host_search_nodes", "chip_tail_search_nodes", "chip_tail_qnodes")):
            raise ValueError("search node counters do not sum to the reported visits")
        if "host_trace" in row:
            current = row["host_trace"]
            row["host_iteration_counters"] = {key: current[key] - previous.get(key, 0) for key in CUMULATIVE}
            if min(row["host_iteration_counters"].values()) < 0:
                raise ValueError("a cumulative host count decreased")
            previous = current
        index = iteration - FIRST_ITERATION
        if 0 <= index < len(host):
            primary = row.get("host_trace", {}).get("main_combined", trace["max_combined_ply"])
            widths.append({"iteration": iteration, "ibm_minimum_host": iteration-4,
                           "ibm_maximum_host": host[index], "ibm_combined_estimate": [
                               combined[index], combined[index]+COMBINED_RANGE_WIDTH],
                           "neoblue_maximum_host": trace["max_host_ply"], "neoblue_combined": primary})
    measured["junior_overlap"] = widths
    measured["rematch_log_overlap"] = ibm_log_overlap(TELEMETRY, [measured])
    measured["last_completed"] = max(result["iterations"], default=0)
    return label, measured


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("engine", type=Path)
    parser.add_argument("--baseline", type=Path, required=True, help="frozen Milestone 4 executable")
    parser.add_argument("--nodes", type=int, default=5_000_000)
    parser.add_argument("--depth", type=int, default=7)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--jobs", type=int, default=4)
    args = parser.parse_args()
    if min(args.nodes,args.depth,args.jobs) < 1:
        parser.error("--nodes, --depth, and --jobs must be positive")
    positions = [position for game in load_games(MATCH_PGN,6,260) for position in game
                 if position.key in REFERENCE]
    if len(positions) != len(REFERENCE):
        raise ValueError("published reference positions are missing")
    arms = {"milestone_4": args.baseline, "reconstructed_host": args.engine}
    results = {label: [] for label in arms}
    with ThreadPoolExecutor(max_workers=args.jobs) as workers:
        futures = [workers.submit(measure,label,path,position,args.nodes,args.depth)
                   for label,path in arms.items() for position in positions]
        for future in futures:
            label, row = future.result()
            results[label].append(row)
            final = row["last_completed"]
            partial = row["iterations"].get(final,{}).get("trace",{})
            print(f"{label} game {row['game']} move {row['move_number']}: last iteration {final}, "
                  f"host {partial.get('max_host_ply')}, combined {partial.get('max_combined_ply')}, "
                  f"Junior overlaps {len(row['junior_overlap'])}, "
                  f"IBM PV overlaps {row['rematch_log_overlap']['paired']}", flush=True)
    report = {"engines": {label:input_identity(path) for label,path in arms.items()},
              "references": {"records":input_identity(MATCH_PGN), "junior":input_identity(JUNIOR),
                             "rematch_logs":input_identity(TELEMETRY)},
              "settings": {"visits":args.nodes,"maximum_iteration":args.depth,"threads":1,"hash_mib":4},
              "profiles": results}
    args.output.parent.mkdir(parents=True, exist_ok=True)
    data = (json.dumps(report,separators=(",",":"))+"\n").encode("utf-8")
    args.output.write_bytes(gzip.compress(data,mtime=0) if args.output.suffix==".gz" else data)


if __name__ == "__main__":
    main()
