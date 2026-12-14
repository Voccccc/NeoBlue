#!/usr/bin/env python3
"""Regression test for the 2.1.0 En Croissant freeze.

Drives the engine the way a real GUI does -- one command at a time, waiting
for each bestmove before sending the next -- through a short Most Faithful
game on a 60s + 2s clock. In 2.1.0 the match-session model clock (simulated
cluster time) governed live GUI budgets, so the first searched move could
run for minutes. Every move here must return well inside its hard budget.
"""
import subprocess
import sys
import threading
import time
from queue import Queue, Empty

engine = sys.argv[1]
proc = subprocess.Popen([engine], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                        stderr=subprocess.DEVNULL, text=True, bufsize=1)
lines = Queue()

def reader():
    for line in proc.stdout:
        lines.put(line.rstrip("\n"))

threading.Thread(target=reader, daemon=True).start()

def send(cmd):
    proc.stdin.write(cmd + "\n")
    proc.stdin.flush()

def wait_for(prefix, timeout):
    deadline = time.time() + timeout
    while time.time() < deadline:
        try:
            line = lines.get(timeout=max(0.1, deadline - time.time()))
        except Empty:
            break
        if line.startswith(prefix):
            return line
    return None

try:
    send("uci")
    assert wait_for("uciok", 10), "no uciok"
    send("isready")
    assert wait_for("readyok", 10), "no readyok"
    send("setoption name Threads value 1")
    send("setoption name Hash value 64")
    send("setoption name Profile value Most Faithful")
    send("setoption name UCI_Chess960 value false")
    send("ucinewgame")
    replies = ["c7c5", "d7d6", "g8f6"]
    moves = []
    for reply in replies:
        send("position startpos" + (" moves " + " ".join(moves) if moves else ""))
        send("go wtime 60000 btime 60000 winc 2000 binc 2000")
        started = time.time()
        best = wait_for("bestmove", 30)
        elapsed = time.time() - started
        assert best, "engine produced no bestmove within 30 s (GUI freeze)"
        assert elapsed < 30, f"move took {elapsed:.1f} s on a 60 s clock"
        moves.append(best.split()[1])
        moves.append(reply)
    # Ensure a longer book cannot accidentally bypass the clock test.
    send("ucinewgame")
    send("position startpos moves a2a3 h7h6 b2b3 g7g6")
    send("go movetime 350")
    assert wait_for("info string search_memory ", 10), "expected reconstructed search after book"
    assert wait_for("bestmove ", 10), "live search exceeded GUI timeout"
    send("quit")
    print("gui clock game ok:", " ".join(moves))
finally:
    proc.kill()
