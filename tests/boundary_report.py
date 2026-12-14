"""Reconcile sibling static evaluation, search transfers and completed host telemetry."""
from collections import Counter
from statistics import mean, median
from agreement_study import read
from agreement_report import compare, decisions, key


def static_report():
    old = read("ponder-pairs")["rows"]
    new = read("pin-pairs")["rows"]
    for a,b in zip(old,new,strict=True):
        assert a["quiet"] == b["quiet"]
        for branch in ("played","guess"):
            assert all(a[branch][k]==b[branch][k] for k in a[branch] if k!="chip")
    for group in (range(1,5), range(5,7), range(1,7)):
        for quiet in (True,False):
            def errors(rows):
                for p in rows:
                    if p["quiet"]==quiet and p["played"]["game"] in group:
                        def residual(row):
                            return row["chip"]["total"]-row["ibm_fulleval"]
                        yield abs(residual(p["played"])-residual(p["guess"]))
            x,y = list(errors(old)), list(errors(new))
            if x:
                print(group,"quiet",quiet,len(x),round(mean(x),3),round(mean(y),3),
                      "improved/worse",sum(i>j for i,j in zip(x,y)),sum(i<j for i,j in zip(x,y)))
    control,trial = read("agreement-control"),read("pin-replay")
    for cohort,n in (("match",260),("junior",101)):
        a,b = control[cohort]["host"],trial[cohort]["host"]
        targets = {key(x):x["target"] for x in a}
        assert targets=={key(x):x["target"] for x in b}
        assert len(decisions(a))==len(decisions(b))==len(targets)==n
        print(cohort,compare(decisions(a),decisions(b),targets))
        for game in sorted(set(k[0] for k in targets)):
            print(game,compare(decisions(a),decisions(b),{k:v for k,v in targets.items() if k[0]==game}))


def inspect(name, control):
    rows = read(name)["rows"]
    assert len(rows)==(10 if name=="boundary-seven" else 30)
    match = control[::3] if name=="boundary-seven" else control
    for x,y in zip(rows,match,strict=True):
        assert all(x[k]==y[k] for k in ("kind","game","turn","fen","leaders","target"))
    print(name, "completion", Counter(max(r["iterations"]) for r in rows))
    common = [(x["iterations"]["6"], y["iterations"]["6"]) for x,y in zip(rows,match)
              if "6" in x["iterations"] and "6" in y["iterations"]]
    if common:
        print("matched depth six",len(common), "leader changes",sum(x["move"]!=y["move"] for x,y in common),
              "visits trial/control",sum(x["nodes"] for x,y in common),sum(y["nodes"] for x,y in common))
    for kind in ("played","guess","junior"):
        group=[x for x in rows if x["kind"]==kind and (x["target"] or x["leaders"])]
        hits=Counter()
        for x in group:
            target=x["target"] or x["leaders"][max(x["leaders"],key=int)]
            it=x["iterations"]
            hits["early"]+=it["3"]["move"]==target
            hits["latest"]+=it[max(it,key=int)]["move"]==target
        print(kind,"all",len(group),hits)
    for d in ("3","4","5","6","7"):
        done=[r["iterations"][d] for r in rows if d in r["iterations"]]
        if done:
            print(d,len(done),"median visits",median(t["nodes"] for t in done),
                  "median main max",median(t["host_trace"]["main_combined"] for t in done),
                  "cash",sum(t["host_trace"]["cash_events"] for t in done),
                  "absolute",sum(t["host_trace"]["absolute"] for t in done),
                  "awards",sum(t["host_trace"]["quarters_awarded"] for t in done))
    for kind in ("played","guess","junior"):
        for depth in range(4,8):
            # Last usable IBM leader is only a proxy on an unplayed branch.
            paired = [(x,y,x["target"] or x["leaders"][max(x["leaders"],key=int)])
                      for x,y in zip(rows,match) if x["kind"]==kind and (x["target"] or x["leaders"])
                      and str(depth) in x["iterations"] and str(min(depth,6)) in y["iterations"]]
            if paired:
                counts = [sum(x["iterations"][str(i)]["move"]==t for x,y,t in paired)
                          for i in range(3,depth+1)]
                baseline = sum(y["iterations"][str(min(depth,6))]["move"]==t for x,y,t in paired)
                print(kind,depth,len(paired),counts,"control",baseline)


if __name__=="__main__":
    static_report()
    base = read("boundary-study")["rows"]
    for name in ("boundary-study","boundary-checks-off","boundary-pin","boundary-seven"):
        inspect(name,base)
