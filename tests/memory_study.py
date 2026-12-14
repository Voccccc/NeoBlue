"""Paired sequential replay. Match targets are read only for scoring."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import gzip
import hashlib
import json
import sys
from match_controller_replay import Uci, fields, timeline, position
from forced_study import OPTIONS


def configure(engine, mode):
    for key, value in {**OPTIONS, "Search Memory": mode}.items():
        engine.command(f"setoption name {key} value {str(value).lower()}")
    engine.command("ucinewgame", "isready")
    engine.until("readyok")


def search(engine, pos, go):
    engine.command(pos, go)
    lines = engine.until("bestmove ")
    return extract(lines)


def extract(lines):
    info = fields(lines, "info string search_memory ")
    iterations = [line.split() for line in lines if line.startswith("info depth ") and " pv " in line]
    last = iterations[-1] if iterations else []
    return dict(memory=info, best=lines[-1].split()[1],
                depth=int(last[2]) if last else 0,
                nodes=int(last[last.index("nodes")+1]) if last else 0,
                pv=last[last.index("pv")+1:] if last else [])


def replay(task):
    exe, (number, turns, _) = task
    with Uci(exe) as cold, Uci(exe) as warm:
        configure(cold, "Off")
        configure(warm, "Resume")
        rows = []
        for board, move, _ in turns:
            pos = position(board)
            go = "go depth 3 nodes 500000"
            cold.command(pos, go)
            lines = cold.until("bestmove ")
            result = search(warm, pos, go)
            rows.append(dict(game=number, turn=board.fullmove_number, target=move.uci(),
                             cold=lines[-1].split()[1], **result))
        return rows


if __name__ == "__main__":
    exe = Path(sys.argv[1])
    with ThreadPoolExecutor(5) as pool:
        rows = sum(pool.map(replay, [(exe, game) for game in timeline()]), [])
    assert len(rows) == 260
    counts = dict(cold=sum(r["cold"] == r["target"] for r in rows),
                  resume=sum(r["best"] == r["target"] for r in rows),
                  changed=sum(r["cold"] != r["best"] for r in rows),
                  hits=sum(int(r["memory"]["hit"]) for r in rows),
                  hints=sum(r["memory"]["hint"] != "-" for r in rows))
    print(counts)
    payload = dict(engine=hashlib.sha256(exe.read_bytes()).hexdigest(),
                   options=OPTIONS, depth=3, nodes=500000, counts=counts, rows=rows)
    Path(sys.argv[2]).write_bytes(gzip.compress(json.dumps(payload, sort_keys=True).encode(), mtime=0))
