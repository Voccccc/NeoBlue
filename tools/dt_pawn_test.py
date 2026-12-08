#!/usr/bin/env python3
"""Compare NeoBlue default pawn-structure values vs Deep Thought USO.par
conversions against IBM's 227 published static evaluations (White perspective).

Conversion (see docs/dt-pawn-structure.md): DT penalty =
(X1 * material/62 + X0) raw units, 22.08 raw = 1 cp, evaluated at the
half-material point (material = 31) and averaged over DT's open/closed
file variants, which NeoBlue does not distinguish.

Arms (material and all other parameters stay at NeoBlue defaults):
  neoblue-default    Doubled 14, Isolated 12, Backward 8, Passed 18, PassedAdvance 3
  dt-pawn-structure  Doubled 17, Isolated 5, Backward 6
  dt-passed-only     Passed 0, PassedAdvance 7
  dt-pawn-full       structure + Passed 0, PassedAdvance 7 (least-squares fit
                     of DT's passed-pawn gradient curve, intercept clamped >= 0)
"""
import gzip, json, subprocess, sys
from pathlib import Path
ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tests"))
from evaluation_benchmark import paired_roots, position_command, fields, query, send
from statistics import mean, median

archive = json.loads(gzip.decompress(open(ROOT / "data/ibm-1997-history.json.gz", "rb").read()))
rows, exclusions = paired_roots(archive)
print("paired roots:", len(rows), "exclusions:", exclusions)

BASE = {"Pawn Value": 100, "Knight Value": 320, "Bishop Value": 335, "Rook Value": 500,
        "Queen Value": 975, "Doubled Pawn": 14, "Isolated Pawn": 12, "Backward Pawn": 8,
        "Passed Pawn": 18, "Passed Advance": 3}
ARMS = {
  "neoblue-default":   {},
  "dt-pawn-structure": {"Doubled Pawn": 17, "Isolated Pawn": 5, "Backward Pawn": 6},
  "dt-passed-only":    {"Passed Pawn": 0, "Passed Advance": 7},
  "dt-pawn-full":      {"Doubled Pawn": 17, "Isolated Pawn": 5, "Backward Pawn": 6,
                        "Passed Pawn": 0, "Passed Advance": 7},
}
for name, delta in ARMS.items():
    opts = {**BASE, **delta}
    proc = subprocess.Popen([str(ROOT / "build/neoblue")], stdin=subprocess.PIPE,
                            stdout=subprocess.PIPE, text=True, bufsize=1)
    for k, v in opts.items(): send(proc, f"setoption name {k} value {v}")
    errs = {"legacy": [], "chip": []}
    for row in rows:
        send(proc, position_command(row))
        legacy = fields(query(proc, "evallegacy", "eval_legacy")[-1])
        chip = fields(query(proc, "eval", "eval_end")[-1])
        errs["legacy"].append(int(legacy["total"]) - row["ibm_fulleval"])
        errs["chip"].append(int(chip["total"]) - row["ibm_fulleval"])
    send(proc, "quit"); proc.wait(timeout=10)
    for model, e in errs.items():
        mae = mean(abs(x) for x in e); bias = mean(e)
        print(f"{name:18s} {model:6s} MAE={mae:.2f} bias={bias:+.2f} median_abs={median(abs(x) for x in e):.1f} n={len(e)}")
