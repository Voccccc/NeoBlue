"""Compare static evaluations after the played reply and an unplayed IBM prediction."""
from collections import Counter
import argparse
import gzip
import json
from pathlib import Path
import subprocess
from statistics import mean,median
import chess
from agreement_study import read
from evaluation_benchmark import paired_roots, measure, send, input_identity


def pairs(archive):
    actuals = {(r["game"], r["turn"]): r for r in paired_roots(archive)[0]}
    for game, log in enumerate(archive["games"], 1):
        for t in log["turns"]:
            actual = actuals.get((game,t["turn"]))
            if not actual or not actual["history"]:
                continue
            board = chess.Board(actual["initial_fen"])
            for move in actual["history"][:-1]:
                board.push_uci(move)
            guess = None
            for e in t["events"]:
                if e["kind"] == "guess":
                    guess = e["move"] if not e["actually_played"] else None
                elif e["kind"] in ("received_move","abort_guess","hit"):
                    guess = None
                elif (guess and e["kind"]=="root_evaluation" and e["scope"]=="guess"
                      and e["fields"][0]==0):
                    played = actual["history"][-1]
                    assert guess != played
                    m,g = board.parse_uci(played),board.parse_uci(guess)
                    quiet = not any(board.is_capture(x) or board.gives_check(x) or x.promotion for x in (m,g))
                    assert board.turn == (actual["side"]=="black")
                    board.push(g)
                    other = dict(actual, history=actual["history"][:-1]+[guess], fen=board.fen(),
                                 ibm_fulleval=e["fields"][1],ibm_softinc=e["fields"][2],
                                 line=e["line"],source="missed_ponder")
                    board.pop()
                    yield dict(played=actual,guess=other,quiet=quiet)
                    break


def summarize(rows):
    for name,subset in (("all",rows),("quiet",[r for r in rows if r["quiet"]]),
                        ("other",[r for r in rows if not r["quiet"]])):
        for model in ("legacy","chip"):
            def diff(r,key):
                return key(r["played"])-key(r["guess"])
            xy=[(diff(r,lambda p:p["ibm_fulleval"]),diff(r,lambda p:p[model]["total"])) for r in subset]
            err=[abs(x-y) for x,y in xy]
            print(name,model,len(xy),"MAE",round(mean(err),2),"median",median(err),
                  "zero MAE",round(mean(abs(x) for x,y in xy),2),
                  "direction",Counter((x*y>0)-(x*y<0) for x,y in xy if x))


if __name__=="__main__":
    parser=argparse.ArgumentParser()
    parser.add_argument("engine",type=Path)
    parser.add_argument("output",type=Path)
    args=parser.parse_args()
    rows=list(pairs(read("ibm-1997-history")))
    with subprocess.Popen([str(args.engine.resolve())],stdin=subprocess.PIPE,stdout=subprocess.PIPE,
                          text=True,bufsize=1) as proc:
        send(proc,"setoption name Historical Evaluation Interactions value true")
        measure(proc,[p[key] for p in rows for key in ("played","guess")])
        send(proc,"quit")
        assert proc.wait(timeout=10)==0
    args.output.write_bytes(gzip.compress(json.dumps(dict(engine=input_identity(args.engine),rows=rows),
                                        separators=(",",":")).encode(),mtime=0))
    summarize(rows)
