#!/usr/bin/env python3
"""Regression for the historical extended-book preparation pipeline."""

from pathlib import Path
import re
import subprocess
import sys
import tempfile
import zipfile

try:
    import chess.pgn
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
    pre_match = '[AnnotationDate "1996.12.31"]\n' + game("1996.??.??", "1.e4! (1.d4? d5) e5 2.Nf3")
    junior = '[White "Comp Deep Blue Jr."]\n' + game("1997.03.??", "1.c4")
    late_annotation = '[AnnotationDate "2000.01.01"]\n' + game("1997.01.01", "1.Nf3 (1.b3 b6) d5")
    reference = importer.parents[1] / "data" / "kasparov-deep-blue-1997.pgn"
    with reference.open(encoding="utf-8") as games:
        copied = chess.pgn.read_game(games)
    copied.headers.update({"Date": "1994.01.01", "White": "Player One", "Black": "Player Two",
                           "WhiteElo": "2550", "BlackElo": "2550"})
    pgn.write_text(pre_match + pre_match + game("1997.05.03", "1.h4")
                   + game("1997.05.??", "1.a4") + game("????.??.??", "1.b4") + junior
                   + late_annotation + str(copied) + "\n\n",
                   encoding="utf-8")
    command = [sys.executable, str(importer), str(pgn), "-o", str(book)]
    summary = subprocess.check_output(command, text=True)
    assert "accepted_games=2" in summary and "rejected_dates=3" in summary, summary
    assert "duplicate_games=1" in summary, summary
    assert "rejected_reference=2" in summary, summary
    contents = book.read_text(encoding="utf-8")
    assert "source sha256=" in contents and "period.pgn" in contents
    records = [line.split(" || ") for line in contents.splitlines()
               if line.startswith("EXT")]
    offsets = {row[2]: int(row[3]) for row in records}
    assert offsets["e2e4"] > offsets["d2d4"] and "d7d5" in offsets, offsets
    assert "g1f3" in offsets and not {"h2h4", "a2a4", "b2b4", "c2c4", "b2b3"} & offsets.keys(), offsets
    assert all(row[-1] == "search" for row in records), records
    subprocess.check_call(command + ["--mainline-only"])
    assert " || d2d4 || " not in book.read_text(encoding="utf-8")
    late_cutoff = subprocess.run(command + ["--as-of", "1997-05-11"], capture_output=True)
    assert late_cutoff.returncode == 2
    pgn.write_text("".join(f'[White "Master {index}"]\n' + game("1997.05.01", "1.e4")
                           for index in range(300)), encoding="utf-8")
    subprocess.check_call(command + ["--min-observations", "3"])
    assert re.search(r"e2e4 \|\| (?:4[5-9]|50) \|\| auto", book.read_text(encoding="utf-8"))

    roster = directory / "fide.html"
    roster.write_text("\n".join(f'<a href="x">Master {i}</a> g   USA 2550' for i in range(101)),
                      encoding="utf-8")
    archive = directory / "archive.zip"
    source = ('[Event "Archive"]\n[White "Master 0"]\n[Black "Master 1"]\n'
              '[WhiteElo "2550"]\n[BlackElo "2550"]\n[Date "1996.01.01"]\n'
              '[Result "1-0"]\n\n\n1. c4 e5\n\n2. Nc3 1-0\n\n')
    with zipfile.ZipFile(archive, "w") as compressed:
        compressed.writestr("all.pgn", source + source.replace("Master 1", "Unknown")
                            + source.replace("1996.01.01", "1997.05.03"))
    filtered = directory / "filtered.pgn.gz"
    subprocess.check_call([sys.executable, str(importer.with_name("extract_period_corpus.py")),
                           str(archive), str(roster), str(filtered)])
    result = subprocess.check_output([sys.executable, str(importer), str(filtered), "-o", str(book)], text=True)
    assert "accepted_games=1" in result and "position_move_records=3" in result, result
