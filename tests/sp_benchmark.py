#!/usr/bin/env python3
"""Compare virtual cluster search structure and real host runtime independently."""

import argparse
import hashlib
import json
from pathlib import Path
import statistics
import time

try:
    import chess.engine
except ImportError:
    raise SystemExit(77)
from deep_blue_traces import REFERENCE, reference_positions


def run(executable, board, profile, depth, budget, detail=False, extra=None):
    with chess.engine.SimpleEngine.popen_uci(str(executable.resolve()), timeout=120) as engine:
        options = {
            "OwnBook": False, "Mode": "Unrestricted", "Threads": 1,
            "Hash": 2 if profile == "serial" else 60, "Reconstructed Host": True,
            "Diagnostics": True, "Cluster Telemetry": detail,
            "Cluster Simulation": {"serial": "Off", "async": "Async"}.get(profile, "Deterministic"),
            "Cluster Warmup": 30 if profile == "instrumented" else 5,
            "Cluster Probe Width": 1 if profile == "instrumented" else 2,
        }
        if "Cluster Search Policy" in engine.options:
            options["Cluster Search Policy"] = "Legacy" if profile == "cluster-legacy" else "Historical"
        options.update(extra or {})
        engine.configure(options)
        result = {"iterations": [], "nodes": [], "chips": []}
        started = time.perf_counter()
        with engine.analysis(board, chess.engine.Limit(depth=depth, nodes=budget), game=object()) as analysis:
            for info in analysis:
                message = info.get("string", "")
                if message:
                    label, _, fields = message.partition(" ")
                    if label in ("sp_summary", "sp_node", "sp_chip", "host_trace", "trace"):
                        values = dict(field.split("=", 1) for field in fields.split())
                        for key, value in values.items():
                            if value.lstrip("-").isdigit():
                                values[key] = int(value)
                        if label == "sp_summary" and values["iteration"] == -1:
                            result["simulation"] = values
                        elif label == "sp_node":
                            result["nodes"].append(values)
                        elif label == "sp_chip":
                            result["chips"].append(values)
                        elif label == "host_trace":
                            result.setdefault("host_traces", []).append(values)
                        elif label == "trace":
                            result.setdefault("search_depths", []).append({
                                key: values[key] for key in ("depth", "max_host_ply", "max_combined_ply")
                            })
                if "depth" in info and "pv" in info and "score" in info:
                    result["iterations"].append({
                        "depth": info["depth"], "visits": info.get("nodes"),
                        "score": info["score"].relative.score(mate_score=32000),
                        "pv": [move.uci() for move in info["pv"]],
                    })
            move = analysis.wait().move
        result["wall_seconds"] = time.perf_counter() - started
        assert move in board.legal_moves
        result["move"] = move.uci()
        return result


def signature(result):
    return result["move"], result["iterations"], result.get("simulation")


def validate_detail(result):
    nodes = result["nodes"]
    chips = result["chips"]
    summary = result["simulation"]
    assert [row["id"] for row in nodes] == list(range(30))
    assert [(row["node"], row["lane"], row["card"]) for row in chips] == [
        (node, lane, lane // 8) for node in range(30) for lane in range(16)
    ]
    for field in ("completed", "cancelled", "aborted", "positions"):
        assert sum(row[field] for row in chips) == summary[f"chip_{field}"]
    assert sum(row["issued"] for row in chips) == summary["chip_jobs"]
    assert all(row["issued"] == row["completed"] + row["cancelled"] + row["aborted"] for row in chips)
    assert nodes[0]["clock_ns"] == summary["virtual_ns"]
    if "search_jobs" in summary:
        kinds = ("search", "full_offset", "reduced_offset", "material_threat", "mate_threat")
        assert sum(row["jobs"] for row in nodes) == sum(summary[f"{kind}_jobs"] for kind in kinds)
        assert all(summary[f"{kind}_completed"] <= summary[f"{kind}_jobs"] for kind in kinds)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("engine", type=Path)
    parser.add_argument("--depth", type=int, default=6)
    parser.add_argument("--visits", type=int, default=5_000_000)
    parser.add_argument("--repeats", type=int, default=3)
    parser.add_argument("--warmup", type=int, default=5)
    parser.add_argument("--games", type=int, nargs="+", choices=(2, 5), default=(2, 5))
    parser.add_argument("--profiles", nargs="+", choices=("serial", "instrumented", "cluster", "async", "cluster-legacy"),
                        default=("serial", "instrumented", "cluster", "async"))
    parser.add_argument("--output", type=Path)
    parser.add_argument("--smoke", action="store_true")
    args = parser.parse_args()
    root = Path(__file__).resolve().parents[1]
    references = list(reference_positions(root / "data/kasparov-deep-blue-1997.pgn"))
    if args.smoke:
        _, board, _ = references[1]
        a = run(args.engine, board, "cluster", 3, 150_000, detail=True)
        b = run(args.engine, board, "cluster", 3, 150_000)
        validate_detail(a)
        assert signature(a) == signature(b)
        board = chess.Board("7k/7p/8/8/8/8/P6P/K7 w - - 0 1")
        settings = {"Cluster Warmup": 0, "Cluster Worker Visits": 1}
        split = run(args.engine, board, "cluster", 2, 150_000, extra=settings)
        assert split["simulation"]["root_splits"] > 0
        assert split["simulation"]["worker_returns"] > 0
        assert split["iterations"][-1]["depth"] == 2
        assert split["simulation"]["search_jobs"] > 0
        assert signature(split) == signature(run(args.engine, board, "cluster", 2, 150_000, extra=settings))
        previous = run(args.engine, board, "cluster-legacy", 5, 200_000,
                       extra={"Cluster Warmup": 0})
        assert previous["simulation"]["full_offset_jobs"] == 0
        assert previous["simulation"]["reduced_offset_jobs"] == 0
        stopped = run(args.engine, board, "cluster", 10, 150_000, extra={"Cluster Budget ms": 1})
        assert stopped["simulation"]["virtual_ns"] >= 1_000_000
        assert not stopped["iterations"] or stopped["iterations"][-1]["depth"] < 10
        return

    if min(args.depth, args.visits, args.repeats) < 1:
        parser.error("depth, visits and repeats must be positive")
    report = {
        "engine_sha256": hashlib.sha256(args.engine.read_bytes()).hexdigest(),
        "limits": {"depth": args.depth, "visits": args.visits, "repeats": args.repeats,
                   "warmup": args.warmup},
        "cases": [],
    }
    for key, board, recorded in references:
        game, turn, white = key
        if game not in args.games:
            continue
        case = {"game": game, "turn": turn, "side": "white" if white else "black",
                "recorded": recorded.uci(), "history_plies": len(board.move_stack),
                "published_junior_depth6_host": REFERENCE[key][0][0], "profiles": {}}
        for profile in args.profiles:
            settings = {"Cluster Warmup": args.warmup} if profile in ("cluster", "async", "cluster-legacy") else {}
            results = [run(args.engine, board, profile, args.depth, args.visits, extra=settings)
                       for _ in range(args.repeats)]
            assert all(signature(result) == signature(results[0]) for result in results)
            first = results[0]
            first["wall_samples"] = [sample["wall_seconds"] for sample in results]
            first["median_wall_seconds"] = statistics.median(first["wall_samples"])
            if profile == "cluster":
                full = run(args.engine, board, profile, args.depth, args.visits, detail=True, extra=settings)
                validate_detail(full)
                assert signature(first) == signature(full)
                first["active_nodes"] = sum(row["jobs"] > 0 for row in full["nodes"])
                first["active_chips"] = sum(row["issued"] > 0 for row in full["chips"])
            first.pop("nodes")
            first.pop("chips")
            case["profiles"][profile] = first
            print(f"G{game} {turn} {profile:12s} move={first['move']} "
                  f"wall={first['median_wall_seconds']:.3f}s {first.get('simulation', '')}", flush=True)
        if {"serial", "instrumented"} <= case["profiles"].keys():
            assert signature(case["profiles"]["serial"])[:2] == signature(case["profiles"]["instrumented"])[:2]
        report["cases"].append(case)
        if args.output:
            args.output.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
