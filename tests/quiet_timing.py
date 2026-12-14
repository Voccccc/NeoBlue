"""Alternate the exact filter on and off at fixed work on both published roots."""
import gzip
import hashlib
import json
from pathlib import Path
from statistics import median
import sys
import time

import chess.engine
from forced_study import OPTIONS, MATCH_PGN, reference_positions, analyse

exe = Path(sys.argv[1]).resolve()
report={"sha256":hashlib.sha256(exe.read_bytes()).hexdigest(),"games":[]}
with chess.engine.SimpleEngine.popen_uci(str(exe),timeout=90) as engine:
    engine.configure(OPTIONS)
    for key,board,_ in reference_positions(MATCH_PGN):
        seconds=[[],[]]
        baseline=None
        for i,flag in enumerate((0,1,0,1,1,0,0,1,1,0)):
            engine.configure({"Chip Quiet Filter":bool(flag)})
            start=time.perf_counter()
            result=analyse(engine,board,depth=6,nodes=250000,game=object())
            elapsed=time.perf_counter()-start
            if baseline is None:
                baseline=result
            assert result==baseline
            if i>=2:
                seconds[flag].append(elapsed)
        medians=list(map(median,seconds))
        print(key,medians,1-medians[1]/medians[0])
        report["games"].append(dict(key=key,seconds=seconds,medians=medians,trace=baseline))
Path(sys.argv[2]).write_bytes(gzip.compress(json.dumps(report).encode(),mtime=0))
