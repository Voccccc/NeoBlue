#!/usr/bin/env python3
"""Validate the prepared book on a legal opening and the incomplete-search path."""

import json
from pathlib import Path
import subprocess
import sys
import tempfile

try:
    import chess
    import chess.engine
except ImportError:
    raise SystemExit(77)


engine = Path(sys.argv[1]).resolve()
tool = Path(__file__).resolve().parents[1] / "tools" / "prepare_opening.py"
with tempfile.TemporaryDirectory() as temporary:
    folder = Path(temporary)
    raw, report, reviewed = (folder / name for name in ("raw.book", "review.json", "reviewed.book"))
    raw.write_text("LINE || 7 || e2e4 c7c5\nLINE || 2 || e2e4 e7e5\n", encoding="utf-8")
    command = [sys.executable, str(tool), str(engine), str(raw),
               "--report", str(report), "--approved-book", str(reviewed), "--margin", "3000"]
    subprocess.run([*command, "--depth", "1", "--nodes", "20000"], check=True, timeout=45)
    result = json.loads(report.read_text())
    assert result["summary"] == {"approved": 3}, result
    rows = {row["move"]: row for row in result["rows"]}
    assert rows["e2e4"]["weight"] == 9 and rows["c7c5"]["history"] == ["e2e4"], rows
    board = chess.Board()
    board.push_uci("e2e4")
    with chess.engine.SimpleEngine.popen_uci(str(engine)) as player:
        player.configure({"BookFile": str(reviewed)})
        result = player.play(board, chess.engine.Limit(depth=1))
        assert result.move == chess.Move.from_uci("c7c5"), result
    subprocess.run([*command, "--depth", "4", "--nodes", "1"], check=True, timeout=45)
    assert json.loads(report.read_text())["summary"] == {"incomplete": 3}
    assert len(reviewed.read_text().splitlines()) == 1
