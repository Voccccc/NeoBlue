"""Bounded host-boundary experiment on unplayed predictions, played siblings and Junior."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import gzip
import hashlib
import json
from pathlib import Path

import chess.engine
from accuracy_benchmark import analyse, load_games, REFERENCE_CORPORA
from agreement_report import timeline
from agreement_study import DATA, read
from ponder_pairs import pairs


def predicted(turn, row):
    active = False
    scores = {}
    for e in turn["events"]:
        if e["kind"] == "root_evaluation" and e["line"] == row["line"]:
            active = True
        if active and e["kind"] in ("abort_guess", "received_move", "hit", "guess"):
            break
        if (active and e["kind"] == "score" and e["scope"] == "guess"
                and e["iteration"] and not e["timeout"] and not e["reused_or_provisional"]
                and e.get("pv_first")):
            scores[e["iteration"][0]] = e
    return scores


def cases():
    archive = read("ibm-1997-history")
    quiet = [p for p in pairs(archive) if p["quiet"]]
    for game, log in enumerate(archive["games"], 1):
        group = [p for p in quiet if p["played"]["game"] == game]
        if not group:
            continue
        for i in sorted({len(group)//4, 3*len(group)//4}):
            for kind in ("guess", "played"):
                row = group[i][kind]
                turn = log["turns"][row["turn"]-1]
                events = predicted(turn, row) if kind == "guess" else timeline(turn)
                board = chess.Board(row["initial_fen"])
                for move in row["history"]:
                    board.push_uci(move)
                assert board.fen() == row["fen"]
                leaders = {d:e["pv_first"] for d,e in events.items()}
                for move in leaders.values():
                    board.parse_uci(move)
                yield kind, game, row["turn"], board, leaders, turn["move"] if kind=="played" else None
    path, n, count = REFERENCE_CORPORA["junior_1997"]
    for group in load_games(DATA/path, n, count):
        for i in (len(group)//4, 3*len(group)//4):
            p = group[i]
            yield "junior", p.game, p.board.fullmove_number, p.board, {}, p.recorded.uci()


def search(case):
    kind, game, turn, board, leaders, target = case
    with chess.engine.SimpleEngine.popen_uci(str(args.engine.resolve()), timeout=240) as engine:
        engine.configure({"Mode":"Deterministic", "OwnBook":False, "Hash":4, "Threads":1,
                          "Diagnostics":True, "Reconstructed Host":True, "Chip Evaluation":True,
                          "Historical Evaluation Interactions":True, "Historical Two Part Scores":True})
        if args.no_checks:
            engine.configure({"Chip Mating Checks":0, "Chip Singular Checks":0})
        r = analyse(engine, board, depth=args.depth, nodes=args.nodes, game=game)
    print(kind, game, turn, max(r["iterations"], default=0), flush=True)
    return dict(kind=kind, game=game, turn=turn, fen=board.fen(), leaders=leaders,
                target=target, iterations=r["iterations"])


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("engine", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--no-checks", action="store_true")
    parser.add_argument("--depth", type=int, default=6)
    parser.add_argument("--nodes", type=int, default=3000000)
    parser.add_argument("--stride", type=int, default=1)
    args = parser.parse_args()
    report = dict(engine=hashlib.sha256(args.engine.read_bytes()).hexdigest(), rows=[])
    with ThreadPoolExecutor(5) as pool:
        for r in pool.map(search, list(cases())[::args.stride]):
            report["rows"].append(r)
            args.output.write_bytes(gzip.compress(json.dumps(report).encode(), mtime=0))
