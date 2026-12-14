"""Measure continuation availability on the last three machine turns of each game."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import gzip
import json
import sys
from match_controller_replay import Uci, timeline, position
from memory_study import configure, search

GO = "go depth 7 nodes 250000"


def pair(task):
    exe, game, board = task
    row = dict(game=game, turn=board.fullmove_number)
    with Uci(exe) as engine:
        configure(engine, "Resume")
        root = row["root"] = search(engine, position(board), GO)
        if len(root["pv"]) < 2 or root["best"] != root["pv"][0]:
            return row
        for move in root["pv"][:2]:
            board.push_uci(move)
        if board.is_game_over():
            return row
        row["resume"] = search(engine, position(board), GO)
        configure(engine, "Off")
        row["cold"] = search(engine, position(board), GO)
    return row


if __name__ == "__main__":
    with ThreadPoolExecutor(5) as pool:
        rows = list(pool.map(pair, [(Path(sys.argv[1]), g, b) for g, turns, _ in timeline()
                                    for b, _, _ in turns[-3:]]))
    Path(sys.argv[2]).write_bytes(gzip.compress(json.dumps(rows, sort_keys=True).encode(), mtime=0))
    for row in rows:
        if "resume" in row:
            a, b = row["cold"], row["resume"]
            print(row["game"], row["turn"], b["memory"], a["depth"], b["depth"],
                  a["nodes"], b["nodes"], a["best"] == b["best"])
