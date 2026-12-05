#!/usr/bin/env python3
"""Checks fixed-node, one-thread reproducibility, ignoring timing telemetry."""
import subprocess
import sys

ENGINE = sys.argv[1]


def one_run():
    p = subprocess.Popen([ENGINE], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                         stderr=subprocess.PIPE, text=True, bufsize=1)

    def until(prefix):
        out = []
        while True:
            s = p.stdout.readline()
            if not s:
                raise RuntimeError(f"engine ended before {prefix}: {out[-10:]}")
            s = s.strip()
            out.append(s)
            if s.startswith(prefix):
                return out

    p.stdin.write("uci\n")
    p.stdin.flush()
    until("uciok")
    p.stdin.write("setoption name OwnBook value false\n")
    p.stdin.write("setoption name Mode value Deterministic\n")
    p.stdin.write("setoption name Diagnostics value true\n")
    p.stdin.write("position startpos\ngo nodes 50000\n")
    p.stdin.flush()
    output = until("bestmove")
    p.stdin.write("quit\n")
    p.stdin.flush()
    p.wait(timeout=10)
    stable = []
    for line in output:
        if line.startswith("info depth "):
            words = line.split()
            stable.append(" ".join(x for i, x in enumerate(words)
                                     if i == 0 or words[i-1] not in {"nps", "time", "hashfull"}))
        elif line.startswith("info string trace ") or line.startswith("bestmove "):
            stable.append(line)
    return stable


a, b = one_run(), one_run()
if a != b:
    raise AssertionError(f"fixed-node traces differ\nfirst={a}\nsecond={b}")
print("fixed-node scores, nodes, PV, trace and bestmove are reproducible")
