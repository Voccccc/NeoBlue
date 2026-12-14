"""First-order component ablation on quiet IBM sibling roots, before re-search."""
from collections import Counter
import sys
import subprocess
from agreement_study import read
from evaluation_benchmark import send, query, fields, position_command


def components(proc, row):
    send(proc, position_command(row))
    lines = query(proc, "eval", "eval_end")
    score = int(fields(lines[-1])["total"])
    assert score == row["chip"]["total"]
    terms = {}
    for line in lines:
        if "eval_component" in line:
            f = fields(line)
            terms[f["family"]] = int(f["cp"])
        elif "eval_extra" in line:
            terms.update({k:int(v) for k,v in fields(line).items()})
    assert sum(terms.values()) == score
    return Counter(terms)


def sample(engine):
    with subprocess.Popen([engine], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True) as proc:
        send(proc,"setoption name Historical Evaluation Interactions value true")
        for pair in read("ponder-pairs")["rows"]:
            if not pair["quiet"]:
                continue
            a,b = pair["played"], pair["guess"]
            terms = components(proc,a)
            terms.subtract(components(proc,b))
            y = a["ibm_fulleval"]-b["ibm_fulleval"]
            yield a["game"], a["turn"], a["history"][-1], b["history"][-1], y, terms
        send(proc,"quit")


if __name__ == "__main__":
    rows = list(sample(sys.argv[1]))
    for games in [range(1,5),range(5,7)]:
        subset = [r for r in rows if r[0] in games]
        baseline = sum(abs(y-sum(x.values())) for *_,y,x in subset)
        print("games",games,len(subset),baseline)
        for k in rows[0][-1]:
            change = sum(abs(y-sum(x.values())+x[k]) for *_,y,x in subset)-baseline
            if change:
                print(k, change)
        for *p,y,x in sorted(subset,key=lambda r:-abs(r[-2]-sum(r[-1].values())))[:6]:
            print(p,y,sum(x.values()),{k:v for k,v in x.items() if v})
