"""Offline opponent forecasts. Keep match labels out of move generation."""
from collections import defaultdict
import gzip
import json
from pathlib import Path
import chess

DATA=Path(__file__).resolve().parents[1]/"data"


def key(board):
    return " ".join(board.fen(en_passant="xfen").split()[:4])


def books():
    reviewed, extended = defaultdict(dict), defaultdict(dict)
    for line in (DATA/"period-reviewed-repertoire.book").read_text().splitlines():
        if " || " in line:
            fen, entry=line.split(" || ")
            move, weight=entry.split()
            reviewed[key(chess.Board(fen))][move]=int(weight)
    for line in (DATA/"period-gm-extended.book").read_text().splitlines():
        if line.startswith("EXT || "):
            _,fen,move,bonus,action=line.split(" || ")
            extended[" ".join(fen.split()[:4])][move]=(int(bonus),action)
    return reviewed,extended


def forecast(board, reviewed, extended):
    """Compare unique direct choices and a prediction-only statistical fallback."""
    direct = reviewed.get(key(board),{})
    stats = extended.get(key(board),{})
    legal = {m.uci() for m in board.legal_moves}
    assert set(stats)<=legal and set(direct)<=legal
    ranked = sorted(((stats.get(m,(0,""))[0],m) for m in legal),reverse=True)
    score,m = ranked[0]
    margin = score - ranked[1][0] if len(ranked)>1 else 100
    unique = m if score>0 and margin>0 else None
    auto = m if score>=45 and margin>=20 and stats[m][1]=="auto" else None
    choices=[m for m in direct if direct[m]==max(direct.values())]
    prior=choices[0] if len(choices)==1 else None
    baseline = prior if choices else auto
    return baseline,baseline or unique,unique


if __name__=="__main__":
    starts=json.loads(gzip.decompress((DATA/"search-starts.json.gz").read_bytes()))
    logs=json.loads(gzip.decompress((DATA/"ibm-1997-history.json.gz").read_bytes()))
    repertoire,stats=books()
    rows=[]
    for game,log in zip(starts,logs["games"],strict=True):
        for s in game["starts"]:
            if s["source"]!="book":
                continue
            turn=log["turns"][s["turn"]-1]
            root=turn["position"]
            b=chess.Board(root["initial_fen"])
            for move in root["history"][:-1]:
                b.push_uci(move)
            pred=forecast(b,repertoire,stats)
            guess=next(e for e in reversed(turn["events"]) if e["kind"]=="guess" and e["line"]<s["line"])
            assert guess["move"] and bool(guess["move"]==root["history"][-1])==s["hit"]
            rows.append((game["game"],pred,guess["move"],root["history"][-1]))
    for group in (range(1,5),range(5,7),range(1,7)):
        sample=[r for r in rows if r[0] in group]
        for i,name in enumerate(("direct","fallback","statistics")):
            print(group,name,len(sample),sum(p[i]!=None for _,p,x,y in sample),
                  sum(p[i]==x for _,p,x,y in sample),sum(p[i]==y for _,p,x,y in sample))
