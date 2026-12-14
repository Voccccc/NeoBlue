"""Verify exact filtering on all archived depth-three reconstructed searches."""
import gzip
import hashlib
import json
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import sys

import chess.engine
from accuracy_benchmark import analyse, load_games, MATCH_PGN, REFERENCE_CORPORA
from agreement_study import DATA, read
from forced_study import OPTIONS


def check(task):
    cohort, group = task
    rows = []
    with chess.engine.SimpleEngine.popen_uci(str(engine),timeout=90) as proc:
        assert proc.options['Chip Quiet Filter'].default is True
        proc.configure(OPTIONS)
        for p in group:
            r=analyse(proc,p.board,depth=3,nodes=500000,game=p.game)
            old=reference[cohort][p.game,p.board.fullmove_number]
            it=r["iterations"][3]
            assert old["target"]==p.recorded.uci() and old["best"]==r["bestmove"]
            assert all(it[k]==v for k,v in old["iterations"]["3"].items())
            rows.append(dict(game=p.game,turn=p.board.fullmove_number,move=it["move"],
                             pv=it["pv"],nodes=it["nodes"],score=it["score"]))
    return cohort,rows


if __name__=="__main__":
    engine=Path(sys.argv[1]).resolve()
    original=read("agreement-control")
    reference={c:{(r["game"],r["turn"]):r for r in original[c]["host"]} for c in ("match","junior")}
    filename,n,total=REFERENCE_CORPORA["junior_1997"]
    games={"match":load_games(MATCH_PGN,6,260),"junior":load_games(DATA/filename,n,total)}
    result=dict(sha256=hashlib.sha256(engine.read_bytes()).hexdigest(),control=original["sha256"])
    with ThreadPoolExecutor(5) as pool:
        for cohort,rows in pool.map(check,[(c,g) for c in games for g in games[c]]):
            result.setdefault(cohort,[]).extend(rows)
    print("Identical",len(result["match"]),len(result["junior"]))
    Path(sys.argv[2]).write_bytes(gzip.compress(json.dumps(result).encode(),mtime=0))
