#!/usr/bin/env python3
"""Compare NeoBlue default material values vs Deep Thought USO.par ratios
against IBM's 227 published static evaluations (White perspective)."""
import gzip, json, subprocess, sys
from pathlib import Path
ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tests"))
from evaluation_benchmark import paired_roots, position_command, fields, query, send
from statistics import mean, median

archive = json.loads(gzip.decompress(open(ROOT / "data/ibm-1997-history.json.gz","rb").read()))
rows, exclusions = paired_roots(archive)
print("paired roots:", len(rows), "exclusions:", exclusions)

ARMS = {
  "neoblue-default": {"Pawn Value":100,"Knight Value":320,"Bishop Value":335,"Rook Value":500,"Queen Value":975},
  "dt-uso-ratios":   {"Pawn Value":100,"Knight Value":284,"Bishop Value":296,"Rook Value":464,"Queen Value":835},
  "dt-uso-extended": {"Pawn Value":100,"Knight Value":284,"Bishop Value":296,"Rook Value":464,"Queen Value":835,
                      "King Shelter":16,"Rook Open File":12,"Rook Seventh":22},
}
for name, opts in ARMS.items():
    proc = subprocess.Popen([str(ROOT / "build/neoblue")], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, bufsize=1)
    for k,v in opts.items(): send(proc, f"setoption name {k} value {v}")
    errs = {"legacy":[], "chip":[]}
    for row in rows:
        send(proc, position_command(row))
        legacy = fields(query(proc, "evallegacy", "eval_legacy")[-1])
        chip = fields(query(proc, "eval", "eval_end")[-1])
        # White-perspective total: fields are side-to-move based 'total'; archive uses White convention via 'total' key in benchmark compare (they use both perspectives)
        errs["legacy"].append(int(legacy["total"]) - row["ibm_fulleval"])
        errs["chip"].append(int(chip["total"]) - row["ibm_fulleval"])
    send(proc, "quit"); proc.wait(timeout=10)
    for model, e in errs.items():
        mae = mean(abs(x) for x in e); bias = mean(e)
        print(f"{name:16s} {model:6s} MAE={mae:.2f} bias={bias:+.2f} median_abs={median(abs(x) for x in e):.1f} n={len(e)}")
