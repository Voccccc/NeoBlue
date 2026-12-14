"""Compare two complete named-profile replays, separating automatic book moves."""
import gzip
import json
from pathlib import Path
import sys


def read(path):
    return json.loads(gzip.decompress(Path(path).read_bytes()))


def report(old, new):
    for c,count in (("match",260),("junior",101)):
        for name in ("Closest Parity","Most Faithful"):
            left, right = old[c][name], new[c][name]
            assert len(left) == len(right) == count
            for x,y in zip(left,right):
                assert all(x[k]==y[k] for k in ("game","move","target"))
            paired=[(x,y) for x,y in zip(left,right) if x["complete"] and y["complete"]]
            print("both complete, old hits, new hits",len(paired),
                  sum(x["best"]==x["target"] for x,y in paired),
                  sum(y["best"]==y["target"] for x,y in paired))
            def hit(r):
                return int(r["target"]==r["best"])
            print(c,name)
            for group in (left,right):
                print("hits, book hits, book size, search hits, ponder outputs, matching two-ply sequences with a following turn",
                      sum(map(hit,group)),sum(hit(r) for r in group if r["book"]),
                      sum(r["book"] for r in group),sum(hit(r) for r in group if not r["book"]),
                      sum(bool(r["ponder"]) for r in group),
                      end=" ")
                from accuracy_benchmark import load_games, MATCH_PGN, ROOT, REFERENCE_CORPORA
                path,n,m = REFERENCE_CORPORA["junior_1997"]
                games=load_games(MATCH_PGN,6,260) if c=="match" else load_games(ROOT/"data"/path,n,m)
                following = {(p.game,p.board.fullmove_number):q.board.peek().uci()
                             for g in games for p,q in zip(g,g[1:])}
                print(sum(bool(r["ponder"]) and hit(r) and r["ponder"]==following.get((r["game"],r["move"]))
                          for r in group))
            diff=[hit(y)-hit(x) for x,y in zip(left,right)]
            print("gains, losses, net by game",diff.count(1),diff.count(-1),
                  [sum(d for d,r in zip(diff,left) if r["game"]==g) for g in sorted({r["game"] for r in left})])


if __name__ == "__main__":
    report(read(sys.argv[1]),read(sys.argv[2]))
