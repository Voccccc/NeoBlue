"""Extract independent search-start and resource constraints from the IBM raw logs."""
from collections import Counter
import argparse
import gzip
import hashlib
import json
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[1]
DATA = ROOT / "data"


def worker_runs(lines):
    runs = []
    for n,line in enumerate(lines,1):
        slots = [int(x) for x in re.findall(r"\(o(\d+)\)",line)]
        if not slots:
            continue
        jobs = re.search(r"\bjobs=(\d+)", lines[n-2]) if n>1 else None
        if not jobs or int(jobs[1])!=sum(slots) or max(slots)>2:
            raise ValueError(f"Unmatched worker vector at {n}")
        if not runs or len(slots)!=runs[-1]["slots"]:
            runs.append(dict(first=n,slots=len(slots),samples=0,max_total=0,
                             histogram=[0]*(2*len(slots)+1),occupancy=[0,0,0]))
        runs[-1]["samples"]+=1
        runs[-1]["max_total"]=max(sum(slots),runs[-1]["max_total"])
        runs[-1]["histogram"][sum(slots)]+=1
        for value in slots:
            runs[-1]["occupancy"][value]+=1
    return runs


def recover(raw):
    manifest=json.loads((DATA/"ibm-1997-archive.json").read_text())
    with gzip.open(DATA/"ibm-1997-history.json.gz") as f:
        games=json.load(f)["games"]
    report=[]
    for game,(source,log) in enumerate(zip(manifest["games"],games,strict=True),1):
        blob=(raw/log["name"]).read_bytes()
        sha=hashlib.sha256(blob).hexdigest()
        if sha!=log["sha256"] or sha!=source["full"]["sha256"]:
            raise ValueError(log["name"])
        lines=blob.decode("latin1").splitlines()
        snapshots=[]
        for n,line in enumerate(lines,1):
            if not line.startswith("resources:"):
                continue
            resources={int(a):int(b) for a,b in re.findall(r"\((\d+),(\d+)\)",line)}
            assert sorted(resources)==list(range(len(resources)))
            load=next(i for i in range(n,len(lines)) if "<ch> 'get " in lines[i])+1
            fields={str(i):s.strip() for i,s in enumerate(lines[:n],1) if any(k in s for k in
                ("SUBCR","bad_hw_proc","procs   0x","root_mat_level","raw wmat","WhiteSemiCount",
                 "PawnWidth","ClosedCenter","BOC_exists","pawn tension","[root dyn","repeating alarm","H:100Meg"))}
            snapshots.append(dict(line=n,resources=resources,total=sum(resources.values()),
                                  reload_line=load,fields=fields))
        starts=[]
        previous=None
        for t in log["turns"]:
            guess=None
            prior_book=[]
            valid_scores=[]
            for e in t["events"]:
                n=e["line"]
                if any(s["line"]<n<s["reload_line"] for s in snapshots):
                    guess=None
                    continue
                if e["kind"]=="guess_book":
                    prior_book=e["entries"]
                if e["kind"]=="guess":
                    tag="hash" if "hash guess" in lines[n-1] else "book" if prior_book else "other"
                    guess=(tag,e["move"],e["actually_played"])
                if e["kind"] in ("abort_guess","received_move"):
                    guess=None
                if e["kind"]=="iteration_start":
                    tag,move,hit=guess if guess and e["scope"]=="guess" else ("other_start",None,None)
                    row=dict(turn=t["turn"],line=n,start=e["nominal_depth"],source=tag,hit=hit)
                    if tag=="book":
                        raw_move,weight=prior_book[0]
                        # IBM appends the captured piece to some coordinates.
                        coord=re.search(r"[a-h][1-8][a-h][1-8]",raw_move)
                        if raw_move.lower() in ("o-o","o-o-o"):
                            rank="1" if t["side"]=="black" else "8"
                            first="e"+rank+("g" if len(raw_move)==3 else "c")+rank
                        else:
                            first=coord[0] if coord else None
                        row.update(first_matches=bool(first and first==move),
                                   first_max=weight==max(v for _,v in prior_book),
                                   candidates=len(prior_book))
                    if previous and move:
                        row.update(prior_depth=previous[0],matches_pv=move==previous[1],prior_timeout=previous[2])
                    starts.append(row)
                if (e["kind"]=="score" and e["iteration"] and not e["reused_or_provisional"]
                    and (e["scope"]=="played" or (e["scope"]=="guess" and guess and guess[2]))):
                    valid_scores.append(e)
            previous=None
            if valid_scores:
                last=valid_scores[-1]
                pv=last.get("pv",{}).get("moves",[])
                if len(pv)>=2 and pv[0]==t["move"]:
                    previous=(last["iteration"][0],pv[1],last["timeout"])
        for row in starts:
            row["overflow"]=any("Time stamp overflow" in s for s in
                                lines[max(0,row["line"]-12):row["line"]])
        report.append(dict(game=game,sha256=sha,source=source["full"]["url"],snapshots=snapshots,
                           clear_lines=[i for i,s in enumerate(lines,1) if "clearing hash" in s],
                           runs=worker_runs(lines),starts=starts))
    return report


def summarize(report):
    runs=[run for g in report for run in g["runs"]]
    print("samples, full, occupancy",sum(r["samples"] for r in runs),
          sum(r["histogram"][-1] for r in runs),
          [sum(r["occupancy"][i] for r in runs) for i in range(3)])
    for g in report:
        print(g["game"],"hash clears",g["clear_lines"],"resources",[s["total"] for s in g["snapshots"]],
              "slots",[(r["first"],r["slots"],r["samples"],r["max_total"]) for r in g["runs"] if r["samples"]>2][:14])
    for games in (report[:4],report[4:],report):
        print("games",games[0]["game"],games[-1]["game"])
        rows=[r for g in games for r in g["starts"]]
        print("book first, max, multiple",sum(r.get("first_matches",False) for r in rows),
              sum(r.get("first_max",False) for r in rows),sum(r.get("candidates",0)>1 for r in rows))
        for tag in sorted({r["source"] for r in rows}):
            group=[r for r in rows if r["source"]==tag]
            print(tag,len(group),Counter(r["start"] for r in group),"hits",sum(r["hit"] is True for r in group))
        paired=[r for r in rows if r["source"]=="hash" and "prior_depth" in r]
        print("paired, cold 3, constant 8, prior minus 3",len(paired),
              sum(r["start"]==3 for r in paired),sum(r["start"]==8 for r in paired),
              sum(r["start"]==max(3,r["prior_depth"]-3) for r in paired))
        for hit in (True,False):
            subset=[r for r in paired if r["matches_pv"]==hit]
            print("agrees with prior PV",hit,len(subset),Counter(r["prior_depth"]-r["start"] for r in subset))
        for timeout in (False,True):
            subset=[r for r in paired if r["prior_timeout"]==timeout]
            print("timeout",timeout,len(subset),Counter(r["prior_depth"]-r["start"] for r in subset))


if __name__=="__main__":
    parser=argparse.ArgumentParser()
    parser.add_argument("--logs",type=Path)
    parser.add_argument("--data",type=Path,default=DATA/"search-starts.json.gz")
    args=parser.parse_args()
    if args.logs:
        rows=recover(args.logs)
        args.data.write_bytes(gzip.compress(json.dumps(rows,separators=(",",":")).encode(),mtime=0))
    summarize(json.loads(gzip.decompress(args.data.read_bytes())))
