"""Paired replay. Run from repo root with python-chess installed."""
import argparse, gzip, json, hashlib
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import chess.engine
from accuracy_benchmark import ROOT, MATCH_PGN, REFERENCE_CORPORA, load_games, analyse

DATA = ROOT / "data"
def read(name):
    with gzip.open(DATA / (name + ".json.gz")) as f:
        return json.load(f)

def run(task):
    corpus, positions, arm = task
    options = {"Mode":"Deterministic", "Hash":4, "Threads":1, "Diagnostics":True, "OwnBook":False}
    depth, nodes = 3, 500000
    if arm == "depth":
        depth, nodes = 5, 150000
    if arm in ("books","combined","hostbooks"):
        options.update({"OwnBook":True, "BookFile":str(DATA/"period-reviewed-repertoire.book"),
                        "Extended Book File":str(DATA/"period-gm-extended.book")})
    if arm in ("host", "hung", "combined", "horizon", "hostbooks"):
        options.update({"Reconstructed Host":True,"Chip Evaluation":True,
                        "Historical Evaluation Interactions":True,"Historical Two Part Scores":True})
        if arm == "horizon":
            depth, nodes = 4, 1200000
            positions = positions[::5]
        if arm in ("hung","combined"):
            for name in ("Multiple Or Pinned Hung","Consecutive Hung","Sixth Rank Pawn"):
                options["Chip "+name+" Extension"] = True
    rows = []
    with chess.engine.SimpleEngine.popen_uci(str(args.engine.resolve()), timeout=90) as eng:
        eng.configure(options)
        for p in positions:
            r = analyse(eng,p.board,depth=depth,nodes=nodes,game=p.game)
            retried = args.retry and not r["book"] and depth == 3 and depth not in r["iterations"]
            if retried:
                r = analyse(eng,p.board,depth=depth,nodes=3000000,game=p.game)
            it = {d:{k:v[k] for k in ("move","pv","nodes","score")} for d,v in r["iterations"].items()}
            row = dict(game=p.game, turn=p.board.fullmove_number, target=p.recorded.uci())
            if args.retry:
                row["retried"] = retried
            row.update(iterations=it, book=r["book_source"], best=r["bestmove"], offsets=r["book_offsets"])
            rows.append(row)
    print(corpus,arm,positions[0].game,len(rows),flush=True)
    return corpus,arm,rows

if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("engine",type=Path)
    parser.add_argument("output",type=Path)
    parser.add_argument("arms",nargs="+",choices=["base","depth","books","host","hung","combined","horizon","hostbooks"])
    parser.add_argument("--jobs",type=int,default=5)
    parser.add_argument("--retry",action="store_true",help="Retry incomplete depth-three searches at 3M visits")
    args = parser.parse_args()
    games = {"match":load_games(MATCH_PGN,6,260)}
    path,n,m = REFERENCE_CORPORA["junior_1997"]
    games["junior"] = load_games(DATA/path,n,m)
    report = {"sha256":hashlib.sha256(args.engine.read_bytes()).hexdigest()}
    with ThreadPoolExecutor(args.jobs) as pool:
        for c,a,rows in pool.map(run,[(c,g,a) for a in args.arms for c in games for g in games[c]]):
            report.setdefault(c,{}).setdefault(a,[]).extend(rows)
            args.output.write_bytes(gzip.compress(json.dumps(report,separators=(",",":")).encode(),mtime=0))
