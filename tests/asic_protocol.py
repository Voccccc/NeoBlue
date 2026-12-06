#!/usr/bin/env python3
"""Verify the line protocol, persistent uploads, and position replay errors."""

import subprocess
import sys

commands = [
    "version",
    "position startpos",
    "probe depth 0 threshold 8 mating_white 0 singular_white 0",
    "reg side_to_move 0 0",
    "probe depth 0 threshold 8 mating_white 0 singular_white 0",
    "ram piece_placement 0 76 109",
    "probe depth 0 threshold 9 mating_white 0 singular_white 0",
    "ram piece_placement 0 76 1024",
    "board startpos moves e2e4",
    "board startpos moves e2e5",
    "moves all",
    "probe depth 64",
    "probe threshold 0 ignored 9",
    "probe nodes -1",
    "probe depth 3 nodes 1 root_extensions 0",
    "position startpos",
    "probe depth 0 threshold 8 mating_white 0 singular_white 0",
    "position fen k7/P7/K7/8/8/8/8/8 w - - 0 1",
    "probe depth 0 threshold_primary 0 threshold_secondary -32767",
    "probe depth 0 threshold_primary 0 threshold_secondary 32767",
    "probe depth 0 threshold_primary 0 threshold_secondary -32768",
    "quit",
]
reply = subprocess.run(sys.argv[1:2], input="\n".join(commands) + "\n",
                       capture_output=True, text=True, check=True, timeout=15)
lines = reply.stdout.splitlines()
assert len(lines) == len(commands) - 1, lines
assert lines[0].startswith("asic protocol=1 data_bits=16 "), lines[0]
assert lines[2] == lines[16] and "status=at_least" in lines[2], lines
assert lines[1] == lines[15] and lines[1] != lines[3] != lines[5], lines
assert "status=below" in lines[4] and "status=at_least" in lines[6], lines
assert lines[7] == "error invalid_write" and lines[8] == lines[5], lines
assert lines[9] == "error invalid_position" and "e7e5" in lines[10], lines
assert "status=invalid" in lines[11] and "nodes=0" in lines[11], lines
assert lines[12:14] == ["error invalid_probe"] * 2, lines
assert "status=node_limit" in lines[14] and "nodes=1" in lines[14], lines
assert "status=at_least" in lines[18] and "threshold_primary=0 threshold_secondary=-32767" in lines[18], lines
assert "status=below" in lines[19] and "threshold_primary=0 threshold_secondary=32767" in lines[19], lines
assert lines[20] == "error invalid_probe", lines
print("Verified the standalone ASIC line protocol and programmable uploads")
