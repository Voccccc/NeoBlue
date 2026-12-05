#!/usr/bin/env python3
"""Replay the 1997 match with isolated changes to history, clocks, ponder credit and scheduling."""

import argparse
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
import gzip
import hashlib
import json
import pathlib
import subprocess

try:
    import chess
    import chess.pgn
except ImportError:
    raise SystemExit(77)

ROOT = pathlib.Path(__file__).resolve().parents[1]
PGN = ROOT / "data/kasparov-deep-blue-1997.pgn"
ARCHIVE = ROOT / "data/ibm-1997-history.json.gz"
START_SECONDS = 7200
PROFILES = ("fen", "history", "sequential", "clock", "ponder", "schedule")


class Uci:
    def __init__(self, executable):
        self.proc = subprocess.Popen(
            [str(executable.resolve())], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
            text=True, encoding="utf-8", cwd=ROOT,
        )

    def command(self, *lines):
        self.proc.stdin.write("\n".join(lines) + "\n")
        self.proc.stdin.flush()

    def until(self, marker):
        lines = []
        while line := self.proc.stdout.readline():
            lines.append(line.rstrip())
            if line.startswith(marker):
                return lines
        raise RuntimeError(f"Engine exited before {marker}: {lines[-5:]}")

    def __enter__(self):
        self.command("uci")
        self.until("uciok")
        return self

    def __exit__(self, *_):
        if self.proc.poll() is None:
            self.command("quit")
            try:
                self.proc.wait(timeout=10)
            except subprocess.TimeoutExpired:
                self.proc.kill()
                self.proc.wait()
        self.proc.stdin.close()
        self.proc.stdout.close()


def fields(lines, prefix):
    return next((dict(item.split("=", 1) for item in line.removeprefix(prefix).split())
                 for line in reversed(lines) if line.startswith(prefix)), {})


def state(engine):
    engine.command("matchstate")
    return fields(engine.until("info string match_state "), "info string match_state ")


def timeline():
    with gzip.open(ARCHIVE, "rt", encoding="utf-8") as archive:
        logged = json.load(archive)["games"]
    with PGN.open(encoding="utf-8") as pgn:
        for number, game in enumerate(logged, 1):
            record = chess.pgn.read_game(pgn)
            assert record and not record.errors
            board = record.board()
            rows = []
            records = iter(game["turns"])
            balance = START_SECONDS
            for move in record.mainline_moves():
                if "deep blue" in record.headers["White" if board.turn else "Black"].casefold():
                    logged_turn = next(records)
                    assert move.uci() == logged_turn["move"]
                    assert [m.uci() for m in board.move_stack] == logged_turn["position"]["history"]
                    events = logged_turn["events"]
                    guessed = next((e for e in events if e["kind"] == "guess"), {})
                    hit = any(e["kind"] == "hit" for e in events)
                    miss = any(e["kind"] == "abort_guess" for e in events)
                    alarm = next((e for e in events if e["kind"] == "normal_alarm" and (
                        e["phase"] == "on_clock" or hit)), None)
                    used = next((e["used_seconds"] for e in events if e["kind"] == "ponder_alarm"), 0)
                    credit = used if hit and alarm and alarm["calculated_seconds"] - alarm["returning_seconds"] == used else 0
                    rows.append((board.copy(), move, {
                        "remaining_ms": balance * 1000,
                        "remaining_source": "official_initial" if not rows else "prior_ibm_move_marker",
                        "post_move_ms": logged_turn["remaining_seconds"] * 1000,
                        "moves_to_control": 41-board.fullmove_number if board.fullmove_number <= 40
                        else 61-board.fullmove_number if board.fullmove_number <= 60 else 0,
                        "recorded_hit": hit, "recorded_miss": miss, "recorded_guess": guessed.get("move"),
                        "logged_normal_ms": alarm["calculated_seconds"] * 1000 if alarm else None,
                        "credited_ms": credit * 1000,
                        "control_transition": any(e["kind"] == "time_control" for e in events),
                    }))
                    balance = logged_turn["remaining_seconds"]
                board.push(move)
            assert next(records, None) is None
            yield number, rows, board
        assert chess.pgn.read_game(pgn) is None


def position(board, isolated=False):
    base = "position fen " + board.fen() if isolated else "position startpos"
    if not isolated and board.move_stack:
        base += " moves " + " ".join(m.uci() for m in board.move_stack)
    return base


def configuration(engine, profile, rate, books):
    # The cluster divides Hash among thirty logical nodes. Keep an equal master table.
    engine.command("setoption name Diagnostics value true",
                   f"setoption name Hash value {120 if profile == 'schedule' else 4}",
                   "setoption name Reconstructed Host value true",
                   f"setoption name OwnBook value {str(books).lower()}",
                   "setoption name Move Overhead value 0")
    if profile not in ("fen", "history"):
        engine.command("setoption name Historical Match value true",
                       f"setoption name Match Clock Rate value {100000000 if profile == 'sequential' else rate}")
    if profile == "schedule":
        engine.command("setoption name Cluster Simulation value Deterministic",
                       "setoption name Cluster Warmup value 2")
    engine.command("isready")
    engine.until("readyok")


def run(executable, profile, depth, visits, rate, stride, books):
    rows = []
    with Uci(executable) as engine:
        configuration(engine, profile, rate, books)
        for game, turns, final in timeline():
            engine.command("ucinewgame")
            for i, (board, recorded, clock) in enumerate(turns):
                if i % stride:
                    continue
                if profile in ("fen", "history"):
                    engine.command("ucinewgame")
                engine.command(position(board, isolated=profile == "fen"))
                go = f"go depth {depth} nodes {visits}"
                if profile not in ("fen", "history"):
                    balance = clock["remaining_ms"]
                    white, black = (balance, -1) if board.turn else (-1, balance)
                    observation = f"matchclock {white} {black}"
                    if profile in ("ponder", "schedule") and clock["credited_ms"]:
                        # On a recorded hit the full normal target and used time are
                        # observed together. Apply the credit separately, without
                        # importing a search PV or a move from the guessed branch.
                        normal = clock["logged_normal_ms"]
                        observation += f" {normal} {max(normal,balance//3)} {clock['credited_ms']}"
                    if profile == "clock" and clock["credited_ms"]:
                        normal = clock["logged_normal_ms"]
                        observation += f" {normal} {max(normal,balance//3)} 0"
                    engine.command(observation)
                engine.command(go)
                lines = engine.until("bestmove ")
                move = chess.Move.from_uci(lines[-1].split()[1])
                assert move in board.legal_moves
                iteration = next((line.split() for line in reversed(lines) if line.startswith("info depth ")), [])
                row = {"game": game, "move": board.fullmove_number, "history_plies": len(board.move_stack),
                       "recorded": recorded.uci(), "selected": move.uci(),
                       "observed_clock": clock,
                       "last_iteration": int(iteration[2]) if iteration else 0,
                       "pv": iteration[iteration.index("pv")+1:] if "pv" in iteration else [],
                       "visits": int(iteration[iteration.index("nodes")+1]) if "nodes" in iteration else 0,
                       "book": fields(lines, "info string book_decision ").get("source"),
                       "clock": fields(lines, "info string clock "),
                       "match": fields(lines, "info string match_search "),
                       "cluster": fields(lines, "info string sp_summary ")}
                if profile not in ("fen", "history"):
                    row["state"] = state(engine)
                    assert int(row["state"]["ply"])==len(board.move_stack)
                rows.append(row)
            if profile not in ("fen", "history"):
                engine.command(position(final), "matchcommit")
                assert int(state(engine)["ply"]) == len(final.move_stack)
    return rows


def summarize(rows):
    return {
        "positions": len(rows),
        "agreement": sum(r["selected"] == r["recorded"] for r in rows),
        "book": sum(bool(r["book"]) for r in rows),
        "stops": dict(Counter(r["match"].get("stop", "none") for r in rows)),
        "depth": dict(Counter(r["last_iteration"] for r in rows)),
        "credit_inputs": sum(int(r["clock"].get("ponder_credit_ms", 0)) > 0 for r in rows),
        "repetition_roots": sum(int(r.get("state", {}).get("repetitions", 0)) > 1 for r in rows),
    }


def compare(before, after):
    assert [(r["game"], r["move"]) for r in before] == [(r["game"], r["move"]) for r in after]
    return {"move_changes": sum(a["selected"] != b["selected"] for a, b in zip(before, after)),
            "pv_changes": sum(a["pv"] != b["pv"] for a, b in zip(before, after)),
            "depth_changes": sum(a["last_iteration"] != b["last_iteration"] for a, b in zip(before, after)),
            "move_changes_with_no_complete_iteration_in_either": sum(
                a["selected"] != b["selected"] and a["last_iteration"] == b["last_iteration"] == 0
                for a, b in zip(before, after))}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("engine", type=pathlib.Path)
    parser.add_argument("--depth", type=int, default=4)
    parser.add_argument("--visits", type=int, default=12000)
    parser.add_argument("--rate", type=int, default=40)
    parser.add_argument("--stride", type=int, default=1)
    parser.add_argument("--profiles", nargs="+", choices=PROFILES, default=PROFILES)
    parser.add_argument("--books", action="store_true")
    parser.add_argument("--jobs", type=int, default=1)
    parser.add_argument("--output", type=pathlib.Path)
    args = parser.parse_args()
    if min(args.depth, args.visits, args.rate, args.stride, args.jobs) <= 0:
        parser.error("limits must be positive")
    sha = lambda path: hashlib.sha256(path.read_bytes()).hexdigest()
    report = {"engine_sha256": sha(args.engine), "input_sha256": {PGN.name: sha(PGN), ARCHIVE.name: sha(ARCHIVE)},
              "settings": {"depth": args.depth, "visits": args.visits, "visits_per_clock_second": args.rate,
                           "stride": args.stride, "books": args.books, "schedule_hash_mib": 120},
              "profiles": {}, "comparisons": {}}
    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        runs = {profile: pool.submit(run, args.engine, profile, args.depth, args.visits,
                                     args.rate, args.stride, args.books) for profile in args.profiles}
        for profile, future in runs.items():
            rows = future.result()
            summary = summarize(rows)
            if args.stride == 1:
                assert len(rows) == 260
            report["profiles"][profile] = {"summary": summary, "positions": rows}
            print(profile, summary, flush=True)
            for a, b in zip(PROFILES, PROFILES[1:]):
                if a in report["profiles"] and b in report["profiles"]:
                    report["comparisons"][f"{a}_to_{b}"] = compare(report["profiles"][a]["positions"],
                                                                  report["profiles"][b]["positions"])
            if args.output:
                args.output.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(report["comparisons"])


if __name__ == "__main__":
    main()
