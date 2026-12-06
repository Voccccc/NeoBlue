#!/usr/bin/env python3
"""Check the historical endgame lookup through both chess search interfaces."""

from pathlib import Path
import subprocess
import sys


engine, asic, pack = sys.argv[1:]
philidor = "8/4k3/r7/4PK2/8/8/8/4R3 w - - 0 1"
mirrored = "8/3k4/7r/2KP4/8/8/8/3R4 w - - 17 1"
color_flipped = "4r3/8/8/8/4pk2/R7/4K3/8 b - - 0 1"
queen_vs_pawn = "8/P7/K7/8/8/q7/7k/8 w - - 0 1"
rook_vs_pawn = "8/P7/K7/8/8/r7/7k/8 w - - 0 1"
winning_queen = "8/7q/P7/1K6/8/8/7k/8 b - - 0 1"

lines = [f"endgames {Path(pack).resolve()}"]
for position in (philidor, mirrored, color_flipped, queen_vs_pawn, rook_vs_pawn):
    lines.extend([f"position fen {position}", "probe depth 0 threshold 1",
                  "probe depth 0 threshold 0", "probe depth 0 threshold 1 rom 0"])
lines.extend([f"position fen {winning_queen}", "probe depth 0 threshold 1", "quit"])
reply = subprocess.run([asic], input="\n".join(lines) + "\n", text=True, capture_output=True,
                       check=True, timeout=20).stdout.splitlines()
assert int(reply[0].split("=")[1]) > 100_000, reply
for i in range(5):
    below, at_least, switched_off = reply[2+4*i:5+4*i]
    assert "status=below " in below and "fortress_draws=1" in below, below
    assert "status=at_least " in at_least and "fortress_draws=1" in at_least, at_least
    assert "fortress_draws" not in switched_off, switched_off
assert "fortress_draws" not in reply[-1], reply[-1]


def ask(process, commands, end):
    process.stdin.write("\n".join(commands) + "\n")
    process.stdin.flush()
    lines = []
    while (line := process.stdout.readline()):
        lines.append(line.rstrip())
        if line.startswith(end):
            return lines
    raise AssertionError(lines)


with subprocess.Popen([engine], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True) as uci:
    ask(uci, ["uci"], "uciok")
    options = [
        "setoption name OwnBook value false", "setoption name Mode value Deterministic",
        "setoption name Diagnostics value true", "setoption name Historical Endgames value true",
        f"setoption name Endgame File value {Path(pack).resolve()}",
    ]
    request = ["position fen 8/4k3/r7/4PK2/8/8/8/3R4 w - - 0 1", "go searchmoves d1e1 depth 1"]
    result = ask(uci, options + request, "bestmove")
    assert any(" score cp 0 " in line for line in result), result
    assert any("host_cutoffs=1 chip_draws=0" in line for line in result), result
    without_host = ask(uci, ["setoption name Host Endgame Probes value false", *request], "bestmove")
    assert any(" score cp 0 " in line for line in without_host), without_host
    assert any("host_cutoffs=0 chip_draws=" in line and not line.endswith("chip_draws=0")
               for line in without_host), without_host
    parent = "position fen 8/7q/8/PK6/8/8/7k/8 w - - 0 1"
    win = ask(uci, ["setoption name Host Endgame Probes value true", parent,
                    "go searchmoves a5a6 depth 1"], "bestmove")
    assert any(" score cp -20000 " in line for line in win), win
    assert any("host_cutoffs=1" in line for line in win), win
    promotion = ask(uci, ["position fen 8/k1P5/2K5/8/8/8/8/8 w - - 0 1",
                          "go depth 1"], "bestmove")
    assert promotion[-1].split()[1] == "c7c8r", promotion
    assert any(" score cp 20000 " in line for line in promotion), promotion
    unreset = ask(uci, ["position fen 8/7q/P7/K7/8/8/7k/8 w - - 80 1",
                        "go searchmoves a5b6 depth 1 nodes 10000"], "bestmove")
    assert any("host_cutoffs=0 " in line for line in unreset), unreset
    uci.stdin.write("quit\n")
    uci.stdin.flush()
    assert uci.wait(timeout=15) == 0
