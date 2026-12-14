"""Test sole-reply credit, chip dispatch and the UCI searchmoves exclusion."""
import subprocess
import sys


def search(fen, absolute, retain, restrict="", extensions=True):
    opts = {"Mode":"Deterministic", "Hash":4, "OwnBook":False, "Diagnostics":True,
            "Reconstructed Host":True, "Chip Evaluation":True, "Historical Two Part Scores":True,
            "Historical Evaluation Interactions":True, "Three Piece Endgames":False,
            "Chip Mating Checks":0, "Chip Singular Checks":0, "Chip Quiet Filter":True,
            "Host Absolute Replies":absolute, "Host Retain Forced":retain,
            "Historical Extensions":extensions}
    with subprocess.Popen([sys.argv[1]],stdin=subprocess.PIPE,stdout=subprocess.PIPE,text=True) as p:
        print("uci",file=p.stdin)
        for name,value in opts.items():
            print("setoption name",name,"value",str(value).lower() if isinstance(value,bool) else value,file=p.stdin)
        print("position fen",fen,file=p.stdin)
        print("go depth 5 nodes 800000",restrict,file=p.stdin,flush=True)
        log=[]
        for line in p.stdout:
            log.append(line.strip())
            if line.startswith("bestmove"):
                break
        print("quit",file=p.stdin,flush=True)
        assert p.wait(timeout=15)==0
    for option in ("Host Absolute Replies","Host Retain Forced","Chip Quiet Filter"):
        default = 'true' if option == 'Chip Quiet Filter' else 'false'
        assert f"option name {option} type check default {default}" in log
    def trace(name):
        line=next(x for x in log if x.startswith(f"info string {name} depth=5 "))
        return {k:int(v) for k,v in (t.split("=") for t in line.split()[3:]) if k!="hash"}
    return trace("host_trace"),trace("trace")


root="7k/8/5K2/8/8/8/p7/7R b - - 0 1"
control,_=search(root,False,False)
full,work=search(root,True,False)
assert control["absolute"] and not control["cash_events"]
assert full["absolute_topups"] and work["credit_extension_plies"]>=2
# Restrict White's alternatives. Only Black has a genuinely forced reply.
edge="7k/8/5K2/8/8/8/8/R7 w - - 0 1"
only="searchmoves a1h1"
off,_=search(edge,True,False,only)
held,_=search(edge,False,True,only)
both,work=search(edge,True,True,only)
assert not off["absolute_topups"] and not off["forced_retained"]
assert held["forced_retained"] and held["absolute"] and not held["cash_events"]
assert both["forced_retained"] and both["absolute_topups"] and both["cash_events"]
assert work["credit_extension_plies"]==2 and work["chip_probes"]>0
disabled,_=search(edge,True,True,only,False)
assert not disabled["absolute_topups"] and not disabled["forced_retained"]
