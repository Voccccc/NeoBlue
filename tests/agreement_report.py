"""Verify the baseline and decompose agreement without feeding archival leaders to the engine."""
from collections import Counter
import chess
from agreement_study import read


def timeline(turn):
    matched = False
    leaders = {}
    for e in turn["events"]:
        if e["kind"]=="guess":
            matched = e["actually_played"] and e["move"]==turn["position"]["history"][-1]
        elif e["kind"] in ("abort_guess","received_move"):
            matched = False
        if e["kind"]!="score" or e["timeout"] or not e["iteration"] or e["reused_or_provisional"]:
            continue
        if not (e["scope"]=="played" or (matched and e["scope"]=="guess")):
            continue
        if e.get("pv_first"):
            leaders[e["iteration"][0]]=e
    return leaders


def key(r):
    return r["game"],r["turn"]


def decisions(rows):
    return {key(r):r["best"] for r in rows if r["book"] or "3" in r["iterations"]}


def at(rows,d):
    return {key(r):r["iterations"][str(d)]["move"] for r in rows if str(d) in r["iterations"]}


def compare(first,second,targets):
    cohort=first.keys() & second.keys() & targets.keys()
    a,b,g,l=0,0,0,0
    for k in cohort:
        x,y=first[k]==targets[k],second[k]==targets[k]
        a+=x
        b+=y
        g+=y and not x
        l+=x and not y
    return len(cohort),a,b,g,l


def archival(base,arms):
    logs=read("ibm-1997-history")
    frozen=read("milestone-1-baseline")["search"]["positions"]
    timelines={}
    cleaned={}
    targets={}
    strata={}
    misses=Counter()
    for p,r in zip(frozen,base,strict=True):
        k=key(r)
        t=logs["games"][k[0]-1]["turns"][k[1]-1]
        assert k==(p["game"],p["move_number"]) and p["history"]==t["position"]["history"]
        assert p["recorded"]==r["target"]==t["move"]
        assert all(v==p["iterations"]["3"][field] for field,v in r["iterations"]["3"].items())
        timelines[k]=timeline(t)
        other=logs["cleaned_games"][k[0]-1]["turns"][k[1]-1]
        assert (other["turn"],other["move"])==(k[1],t["move"])
        cleaned[k]=timeline(dict(other,position=t["position"]))
        targets[k]=t["move"]
        b=chess.Board(p["fen"])
        m=b.parse_uci(t["move"])
        kind="capture" if b.is_capture(m) else "check" if b.gives_check(m) else "quiet"
        strata.setdefault(("opening" if k[1]<=12 else "later",kind),{})[k]=t["move"]
        if kind=="quiet" and k[1]>12 and r["best"]!=t["move"]:
            alt=b.parse_uci(r["best"])
            misses["both quiet"]+=not b.is_capture(alt) and not b.gives_check(alt)
            misses["different origin"]+=alt.from_square!=m.from_square
            rank=p["root_ranking"]
            if rank["scored"]==rank["legal"]:
                misses["complete ranking"]+=1
                misses["within 15"]+=rank["gap"]["gap_cp"]<=15
    print("later quiet misses",misses)
    def ibm(d):
        return {k:h[d]["pv_first"] for k,h in timelines.items() if d in h}
    print("last eligible IBM label",Counter(max(h) for h in timelines.values() if h))
    print("on-clock 3",sum(h[3]["phase"]=="on_clock" for h in timelines.values() if 3 in h))
    early=ibm(3)
    check={k:h[3]["pv_first"] for k,h in cleaned.items() if 3 in h}
    shared=check.keys() & early.keys()
    print("cleaned 3, overlap, agreed",len(check),len(shared),sum(check[k]==early[k] for k in shared))
    base3=at(base,3)
    for group in (range(1,5),range(5,7),range(1,7)):
        print("IBM3=final, Neo3=IBM3, Neo3=final",group,Counter(
            (int(m==targets[k]),int(m==base3[k]),int(targets[k]==base3[k]))
            for k,m in early.items() if k[0] in group))
    shared=set.intersection(*(set(ibm(d)) for d in (3,4,5,6,8,10)))
    print("fixed IBM cohort",len(shared),{d:sum(ibm(d)[k]==targets[k] for k in shared) for d in (3,4,5,6,8,10)})
    both=early.keys() & ibm(4).keys()
    print("IBM 3/4",len(both),"same leader",sum(early[k]==ibm(4)[k] for k in both),
          "same score",sum(timelines[k][3]["score"]==timelines[k][4]["score"] for k in both))
    for name,subset in strata.items():
        print(name,compare(base3,decisions(arms["books"]),subset))
    for a,rows in arms.items():
        print(a,"vs IBM3",compare(base3,at(rows,3),early))
    print("no books vs books, reconstructed + extensions",compare(
        decisions(arms["hung"]),decisions(arms["combined"]),targets))
    print("after move 12",compare(base3,decisions(arms["combined"]),
                                  {k:v for k,v in targets.items() if k[1]>12}))
    for group in (range(1,5),range(5,7)):
        print("games",group,{a:compare(base3,decisions(rows),{k:v for k,v in targets.items() if k[0] in group})
                             for a,rows in arms.items()})


if __name__=="__main__":
    d=read("agreement-control")
    f=read("agreement-followup")
    check=read("agreement-recheck")
    assert d["sha256"]==f["sha256"]==check["sha256"]
    for c,n in (("match",260),("junior",101)):
        arms={**d[c],**f[c]}
        for a in ("hung","combined"):
            repeat=check[c][a]
            for old,new in zip(arms[a],repeat,strict=True):
                assert key(old)==key(new) and old["target"]==new["target"]
                if new["retried"]:
                    assert not old["book"] and "3" not in old["iterations"]
                else:
                    assert all(new[k]==v for k,v in old.items())
            print(c,a,"retried",sum(r["retried"] for r in repeat))
        arms.update(check[c])
        base=arms["base"]
        targets={key(r):r["target"] for r in base}
        assert len(targets)==len(base)==n
        print(c,"paired N, first hits, second hits, gained, lost")
        for a,rows in arms.items():
            assert len(rows)==len(set(map(key,rows)))
            assert all(targets[key(r)]==r["target"] for r in rows)
            if a!="horizon":
                assert len(rows)==n
            if a not in ("depth","horizon"):
                print(a,compare(at(base,3),decisions(rows),targets),"incomplete",len(rows)-len(decisions(rows)))
            if a in ("depth","horizon"):
                print(a,"3 to 4",compare(at(rows,3),at(rows,4),targets))
        print("extensions",compare(at(arms["host"],3),at(arms["hung"],3),targets))
        print("books vs combined",compare(decisions(arms["books"]),decisions(arms["combined"]),targets))
        print("books vs combined by game",[
            compare(decisions(arms["books"]),decisions(arms["combined"]),
                    {k:v for k,v in targets.items() if k[0]==game})
            for game in sorted({k[0] for k in targets})])
        if c=="match":
            archival(base,arms)
