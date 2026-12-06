#!/usr/bin/env python3
"""Compare experimental extension probes and chip no-progress at the Junior boundary."""

import argparse
from concurrent.futures import ThreadPoolExecutor
import gzip
import hashlib
import json
from pathlib import Path
import subprocess

from accuracy_benchmark import analyse, chess
from deep_blue_traces import REFERENCE, reference_positions

ROOT = Path(__file__).resolve().parents[1]
PGN = ROOT / "data/kasparov-deep-blue-1997.pgn"
PROFILES = {
    "prior": {},
    "chip": {"Chip No Progress": True},
    "host": {"Host Extension Probes": True},
    "combined": {"Chip No Progress": True, "Host Extension Probes": True},
}


def measure(engine, fixture, visits, depth, profile):
    key, board, recorded = fixture
    with chess.engine.SimpleEngine.popen_uci(str(engine.resolve()), timeout=120) as process:
        process.configure({
            "Mode": "Deterministic", "OwnBook": False, "Diagnostics": True, "Hash": 4,
            "Chip Evaluation": True, "Reconstructed Host": True, **PROFILES[profile],
        })
        observed = analyse(process, board, depth=depth, nodes=visits, game=object())
    max_software, min_combined = REFERENCE[key]
    matched = []
    for iteration, row in observed["iterations"].items():
        i = iteration-6
        if 0 <= i < len(max_software):
            matched.append({
                "iteration": iteration, "host": row["trace"]["max_host_ply"],
                "combined": row["host_trace"]["main_combined"],
                "ibm_host": max_software[i], "ibm_combined": [min_combined[i], min_combined[i]+10],
            })
    return {"game": key[0], "move": key[1], "recorded": recorded.uci(),
            "history": [move.uci() for move in board.move_stack], "profile": profile,
            "visits_cap": visits, "depth_cap": depth, "comparisons": matched, "observed": observed}


def independent(executable):
    fen = "7k/6pp/8/8/8/8/R6P/K7 w - - 0 1"
    controls = ("root_extensions 0 local_extensions 0 mating_white 0 mating_black 0 "
                "singular_white 0 singular_black 0")
    thresholds = (390, 410, 430, 450, 30000)
    cases = [(threshold,enabled) for threshold in thresholds for enabled in (0,1)]
    lines = [f"position fen {fen}", *(f"probe depth 7 threshold {threshold} {controls} no_progress {enabled}"
                                      for threshold,enabled in cases), "quit"]
    command = subprocess.run([str(executable.resolve())], input="\n".join(lines)+"\n",
                             text=True, capture_output=True, check=True, timeout=30)
    results = [dict(field.split("=",1) for field in line.split()[1:])
               for line in command.stdout.splitlines() if line.startswith("result ")]
    assert len(results) == len(cases)
    for mode in (0,1):
        answers = [row["status"] for row in results[mode::2]]
        assert set(answers) == {"at_least", "below"} and answers == sorted(answers)
    assert all(a["status"] == b["status"] for a,b in zip(results[::2],results[1::2]))
    return {"fen": fen, "command_depth": 7, "results": [dict(no_progress_enabled=on, **result)
                                                         for (_,on),result in zip(cases,results)]}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("engine", type=Path)
    parser.add_argument("--asic", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--games", nargs="+", type=int, choices=(2,5), default=(2,5))
    parser.add_argument("--profiles", nargs="+", choices=PROFILES, default=list(PROFILES))
    parser.add_argument("--jobs", type=int, default=2)
    parser.add_argument("--depth", type=int, default=6)
    parser.add_argument("--forcing-visits", type=int, default=1600000)
    parser.add_argument("--quiet-visits", type=int, default=5500000)
    args = parser.parse_args()
    if min(args.jobs,args.depth,args.forcing_visits,args.quiet_visits) < 1:
        parser.error("depth, workers and visit caps must be positive")
    jobs = [(fixture,args.forcing_visits if fixture[0][0]==2 else args.quiet_visits,profile)
            for fixture in reference_positions(PGN) if fixture[0][0] in args.games for profile in args.profiles]
    digest = lambda path: hashlib.sha256(path.read_bytes()).hexdigest()
    report = {"engine_sha256":digest(args.engine),"asic_sha256":digest(args.asic),"pgn_sha256":digest(PGN),
              "independent":independent(args.asic),"historical":[]}
    def write():
        data=(json.dumps(report,separators=(",",":"),sort_keys=True)+"\n").encode()
        args.output.write_bytes(gzip.compress(data,mtime=0) if args.output.suffix==".gz" else data)
    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        futures=[pool.submit(measure,args.engine,fixture,cap,args.depth,profile) for fixture,cap,profile in jobs]
        for future in futures:
            row=future.result()
            report["historical"].append(row)
            iterations=row["observed"]["iterations"]
            last=max(iterations,default=0)
            trace=iterations[last]["host_trace"] if last else {}
            print(row["game"],row["profile"],last,row["comparisons"],
                  {key:trace.get(key) for key in ("auxiliary_visits","offset_commands","threat_tests",
                                                  "chip_no_progress","cash_events","quarters_awarded")},flush=True)
            write()


if __name__ == "__main__":
    main()
