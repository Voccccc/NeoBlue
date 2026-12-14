"""Ablate the host handoff and exact chip move filter against Junior and sibling roots."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import gzip
import hashlib
import json
from pathlib import Path
import time

import chess.engine
from accuracy_benchmark import analyse, MATCH_PGN
from agreement_study import read
from boundary_study import cases
from deep_blue_traces import reference_positions, REFERENCE, COMBINED_RANGE_WIDTH

OPTIONS = {"Mode":"Deterministic", "OwnBook":False, "Hash":4, "Threads":1,
           "Diagnostics":True, "Reconstructed Host":True, "Chip Evaluation":True,
           "Historical Evaluation Interactions":True, "Historical Two Part Scores":True}
ARMS = {"control":(False,False,False), "filter":(False,False,True),
        "absolute":(True,False,True), "retain":(False,True,True), "both":(True,True,True)}
NAMES = ("Host Absolute Replies", "Host Retain Forced", "Chip Quiet Filter")


def tasks():
    for key,board,_ in reference_positions(MATCH_PGN):
        for arm in ARMS:
            yield "technical",key[0],key[1],board,arm,6000000
    for kind,game,turn,board,_,_ in cases():
        yield kind,game,turn,board,"both",3000000


def run(task):
    kind,game,turn,board,arm,nodes = task
    with chess.engine.SimpleEngine.popen_uci(str(args.engine.resolve()),timeout=300) as eng:
        eng.configure({**OPTIONS, **dict(zip(NAMES, ARMS[arm]))})
        start = time.perf_counter()
        result = analyse(eng,board,depth=6,nodes=nodes,game=game)
        elapsed = time.perf_counter()-start
    rows = result["iterations"]
    print(kind,game,turn,arm,max(rows,default=0),flush=True)
    return dict(kind=kind,game=game,turn=turn,fen=board.fen(),arm=arm,nodes=nodes,
                elapsed=elapsed,iterations=rows)


def summary(data):
    refs = {}
    for r in data["rows"][:10]:
        game,turn = r["game"], r["turn"]
        it = r["iterations"]
        if r["arm"]=="control":
            refs[game] = it
        if r["arm"]=="filter":
            assert it==refs[game]
        host,low = next(v for k,v in REFERENCE.items() if k[:2]==(game,turn))
        last = it[max(it,key=int)]
        t = last["host_trace"]
        print(game,r["arm"],max(it,key=int),last["move"],last["nodes"],
              last["trace"]["max_host_ply"],t["main_combined"],
              t["forced_retained"],t["absolute_topups"],t["cash_events"],
              "Junior 6",host[0],low[0],low[0]+COMBINED_RANGE_WIDTH)
    prior = read("boundary-study")["rows"]
    current = data["rows"][10:]
    if not current:
        return
    for a,b in zip(prior,current,strict=True):
        assert all(a[k]==b[k] for k in ("kind","game","turn","fen"))
        for depth in ("3","4"):
            assert all(a["iterations"][depth][k]==b["iterations"][depth][k]
                       for k in ("move","pv","nodes","score"))
    for kind in ("played","guess","junior"):
        group = [(a,b) for a,b in zip(prior,current) if a["kind"]==kind]
        hits = [0,0]
        for a,b in group:
            target = a["target"] or a["leaders"][max(a["leaders"],key=int)]
            for i,row in enumerate((a,b)):
                it = row["iterations"]
                hits[i] += it[max(it,key=int)]["move"]==target
        print(kind,len(group),hits)
    for depth in ("5","6"):
        common = [(a["iterations"][depth],b["iterations"][depth]) for a,b in zip(prior,current)
                  if depth in a["iterations"] and depth in b["iterations"]]
        print("depth",depth,"complete",sum(depth in r["iterations"] for r in current),
              "common",len(common),"changed",sum(a["move"]!=b["move"] for a,b in common))
    traces = [r["iterations"][max(r["iterations"],key=int)]["host_trace"] for r in current]
    for field in ("forced_retained","absolute_topups","cash_events","topup_quarters"):
        print(field,sum(t[field] for t in traces),"roots",sum(t[field]>0 for t in traces))


if __name__=="__main__":
    parser=argparse.ArgumentParser()
    parser.add_argument("engine",type=Path)
    parser.add_argument("output",type=Path)
    parser.add_argument("--report",action="store_true")
    args=parser.parse_args()
    if not args.report:
        data=dict(sha256=hashlib.sha256(args.engine.read_bytes()).hexdigest(),rows=[])
        with ThreadPoolExecutor(5) as pool:
            for row in pool.map(run,tasks()):
                data["rows"].append(row)
                args.output.write_bytes(gzip.compress(json.dumps(data).encode(),mtime=0))
    summary(json.loads(gzip.decompress(args.output.read_bytes())))
