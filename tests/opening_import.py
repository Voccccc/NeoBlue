#!/usr/bin/env python3
"""Regression for the historical extended-book preparation pipeline."""

from pathlib import Path
import subprocess
import sys
import tempfile

try:
    import chess  # noqa: F401
except ImportError:
    raise SystemExit(77)


def game(date, moves):
    return (f'[Event "Fixture"]\n[Date "{date}"]\n[WhiteElo "2450"]\n'
            f'[BlackElo "2430"]\n[Result "1-0"]\n\n{moves} 1-0\n\n')


importer = Path(__file__).resolve().parents[1] / "tools" / "build_extended_book.py"
with tempfile.TemporaryDirectory() as directory:
    directory = Path(directory)
    pgn = directory / "period.pgn"
    book = directory / "extended.book"
    pre_match = game("1996.??.??", "1.e4! (1.d4? d5) e5 2.Nf3")
    junior = '[White "Comp Deep Blue Jr."]\n' + game("1997.03.??", "1.c4")
    pgn.write_text(pre_match + pre_match + game("1997.05.03", "1.h4")
                   + game("1997.05.??", "1.a4") + game("????.??.??", "1.b4") + junior,
                   encoding="utf-8")
    command = [sys.executable, str(importer), str(pgn), "-o", str(book)]
    summary = subprocess.check_output(command, text=True)
    assert "accepted_games=1" in summary and "rejected_dates=3" in summary, summary
    assert "duplicate_games=1" in summary, summary
    assert "rejected_reference=1" in summary, summary
    contents = book.read_text(encoding="utf-8")
    assert "source sha256=" in contents and "period.pgn" in contents
    records = [line.split(" || ") for line in contents.splitlines()
               if line.startswith("EXT")]
    offsets = {row[2]: int(row[3]) for row in records}
    assert offsets["e2e4"] > offsets["d2d4"] and "d7d5" in offsets, offsets
    assert not {"h2h4", "a2a4", "b2b4", "c2c4"} & offsets.keys(), offsets
    assert all(row[-1] == "search" for row in records), records
    subprocess.check_call(command + ["--mainline-only"])
    assert " || d2d4 || " not in book.read_text(encoding="utf-8")
    late_cutoff = subprocess.run(command + ["--as-of", "1997-05-11"], capture_output=True)
    assert late_cutoff.returncode == 2
