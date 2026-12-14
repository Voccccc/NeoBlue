"""Replay the actual GUI presets with identical histories, data and budgets."""
from concurrent.futures import ThreadPoolExecutor
import gzip
import hashlib
import json
from pathlib import Path
import sys
from match_controller_replay import Uci, position, chess
from accuracy_benchmark import load_games, MATCH_PGN, ROOT, REFERENCE_CORPORA


def run(job):
    exe, corpus, game, profile = job
    rows = []
    with Uci(exe) as engine:
        engine.command("setoption name Profile value " + profile, "ucinewgame", "isready")
        engine.until("readyok")
        for p in game:
            engine.command(position(p.board), "go depth 3 nodes 3000000")
            lines = engine.until("bestmove ")
            result = lines[-1].split()
            best = result[1]
            assert chess.Move.from_uci(best) in p.board.legal_moves
            book = "info string opening book" in lines
            done = any(line.startswith("info depth 3 ") for line in lines)
            rows.append(dict(game=p.game, move=p.board.fullmove_number, target=p.recorded.uci(),
                             best=best, ponder=result[3] if len(result)>3 else None,
                             book=book, complete=book or done))
    print(corpus,profile,game[0].game,len(rows),flush=True)
    return corpus, profile, rows


if __name__ == "__main__":
    exe, output = map(Path, sys.argv[1:3])
    path,n,m = REFERENCE_CORPORA["junior_1997"]
    games = {"match":load_games(MATCH_PGN,6,260),"junior":load_games(ROOT/"data"/path,n,m)}
    report = {"sha256":hashlib.sha256(exe.read_bytes()).hexdigest()}
    with ThreadPoolExecutor(5) as pool:
        for c,a,rows in pool.map(run, [(exe,c,g,a) for a in ("Closest Parity","Most Faithful")
                                       for c in games for g in games[c]]):
            report.setdefault(c,{}).setdefault(a,[]).extend(rows)
            output.write_bytes(gzip.compress(json.dumps(report,separators=(",",":")).encode(),mtime=0))
    for c in games:
        for a,rows in report[c].items():
            print(c,a,len(rows),sum(r["best"]==r["target"] for r in rows),
                  sum(r["book"] for r in rows),sum(r["complete"] for r in rows))
