#!/usr/bin/env python3
import re
import subprocess
import sys
import tempfile
from pathlib import Path

engine = sys.argv[1]
proc = subprocess.Popen([engine], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                        stderr=subprocess.PIPE, text=True, bufsize=1)

def until(prefix):
    lines = []
    while True:
        line = proc.stdout.readline()
        if not line:
            raise RuntimeError(f"engine exited before {prefix}: {lines}")
        lines.append(line.strip())
        if line.startswith(prefix):
            return lines

try:
    proc.stdin.write("uci\n")
    proc.stdin.flush()
    lines = until("uciok")
    assert any(x.startswith("id name") for x in lines)
    assert ("option name Profile type combo default Custom var Custom var Compatibility "
            "var Historical Match var Reconstructed Analysis") in lines
    proc.stdin.write("setoption name Profile value Reconstructed Analysis\n")
    proc.stdin.write("setoption name OwnBook value true\nposition startpos\ngo depth 1\n")
    proc.stdin.flush()
    profile_analysis = until("bestmove")
    assert any(line.startswith("info string host_trace ") for line in profile_analysis), profile_analysis
    assert not any("opening book" in line for line in profile_analysis), profile_analysis
    proc.stdin.write("setoption name Profile value Historical Match\n")
    proc.stdin.write("position startpos\ngo searchmoves g1f3 depth 1\n")
    proc.stdin.flush()
    profile_match = until("bestmove")
    assert any(line.startswith("info string score_words ") for line in profile_match), profile_match
    assert any(line.startswith("info string sp_summary ") for line in profile_match), profile_match
    proc.stdin.write("setoption name Profile value Compatibility\n")
    proc.stdin.write("setoption name OwnBook value false\nposition startpos\ngo depth 1\n")
    proc.stdin.flush()
    assert any("opening book" in line for line in until("bestmove"))
    proc.stdin.write("setoption name Profile value Custom\nposition startpos\ngo depth 1\n")
    proc.stdin.flush()
    assert not any("opening book" in line for line in until("bestmove"))
    proc.stdin.write("setoption name OwnBook value false\n")
    proc.stdin.write("isready\n")
    proc.stdin.flush()
    until("readyok")
    proc.stdin.write("setoption name Mode value Deterministic\n")
    proc.stdin.write("setoption name Deterministic Nodes value 3000\n")
    proc.stdin.write("position startpos moves e2e4 e7e5\n")
    proc.stdin.write("go nodes 3000\n")
    proc.stdin.flush()
    result = until("bestmove")[-1]
    assert re.match(r"bestmove ([a-h][1-8][a-h][1-8][qrbn]?|0000)", result), result
    proc.stdin.write("setoption name Mode value Unrestricted\n")
    proc.stdin.write("setoption name Threads value 3\n")
    proc.stdin.write("position startpos\ngo depth 3\n")
    proc.stdin.flush()
    threaded = until("bestmove")[-1]
    assert re.match(r"bestmove ([a-h][1-8][a-h][1-8][qrbn]?|0000)", threaded), threaded
    proc.stdin.write("setoption name Mode value Deterministic\n")
    proc.stdin.write("position startpos\ngo searchmoves g1f3 depth 2\n")
    proc.stdin.flush()
    restricted = until("bestmove")[-1]
    assert restricted.split()[:2] == ["bestmove", "g1f3"], restricted
    proc.stdin.write("setoption name OwnBook value true\n")
    proc.stdin.write("setoption name BookFile value data/period-repertoire.book\n")
    proc.stdin.write("position startpos\ngo depth 1\n")
    proc.stdin.flush()
    seed_book = until("bestmove")[-1]
    assert seed_book == "bestmove e2e4", seed_book
    ext_book = tempfile.NamedTemporaryFile(mode="w", encoding="utf-8", delete=False)
    try:
        ext_book.write("EXT || rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1 || h2h4 || 40\n")
        ext_book.close()
        proc.stdin.write(f"setoption name BookFile value {ext_book.name}\n")
        proc.stdin.write("position startpos\ngo depth 1\n")
        proc.stdin.flush()
        ext_lines = until("bestmove")
        assert ext_lines[-1] == "bestmove h2h4", ext_lines[-1]
        assert not any("opening book" in x for x in ext_lines), ext_lines
    finally:
        Path(ext_book.name).unlink(missing_ok=True)
    book = tempfile.NamedTemporaryFile(mode="w", encoding="utf-8", delete=False)
    try:
        book.write("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1 || e2e4 7\n")
        book.close()
        proc.stdin.write("setoption name OwnBook value true\n")
        proc.stdin.write(f"setoption name BookFile value {book.name}\n")
        proc.stdin.write("position startpos\ngo depth 1\n")
        proc.stdin.flush()
        book_lines = until("bestmove")
        assert book_lines[-1] == "bestmove e2e4", book_lines[-1]
        assert any("opening book" in x for x in book_lines), book_lines
    finally:
        Path(book.name).unlink(missing_ok=True)
    with tempfile.TemporaryDirectory() as files:
        files = Path(files)
        overrides = files / "override.book"
        extended = files / "extended.book"
        fen = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1"
        overrides.write_text(f"{fen} || g1f3 1\n", encoding="utf-8")
        extended.write_text(f"EXT || {fen} || d2d4 || 50 || auto\n", encoding="utf-8")
        proc.stdin.write("setoption name Diagnostics value true\n")
        proc.stdin.write("setoption name BookFile value data/period-repertoire.book\n")
        proc.stdin.write(f"setoption name Extended Book File value {extended}\n")
        proc.stdin.write(f"setoption name Book Override File value {overrides}\n")
        proc.stdin.write("position startpos\ngo depth 1\n")
        proc.stdin.flush()
        lines = until("bestmove")
        assert lines[-1] == "bestmove g1f3" and "info string book_decision source=override move=g1f3" in lines, lines
        proc.stdin.write("setoption name Book Override File\nposition startpos\ngo depth 1\n")
        proc.stdin.flush()
        lines = until("bestmove")
        assert lines[-1] == "bestmove e2e4" and "info string book_decision source=repertoire move=e2e4" in lines, lines
        proc.stdin.write("setoption name BookFile\nposition startpos\ngo depth 1\n")
        proc.stdin.flush()
        lines = until("bestmove")
        assert lines[-1] == "bestmove d2d4" and "info string book_decision source=extended_auto move=d2d4" in lines, lines
        extended.write_text(f"EXT || {fen} || d2d4 || 50 || search\n", encoding="utf-8")
        proc.stdin.write(f"setoption name Extended Book File value {extended}\n")
        proc.stdin.write("position startpos\ngo depth 1\n")
        proc.stdin.flush()
        lines = until("bestmove")
        assert lines[-1] == "bestmove d2d4" and "info string opening book" not in lines, lines
        assert "info string book_offset move=d2d4 cp=50" in lines, lines
        def restricted_score():
            proc.stdin.write("position startpos\ngo searchmoves d2d4 depth 1\n")
            proc.stdin.flush()
            return next(int(match.group(1)) for line in until("bestmove")
                        if (match := re.search(r"score cp (-?\d+)", line)))

        positive_score = restricted_score()
        proc.stdin.write("setoption name OwnBook value false\n")
        base_score = restricted_score()
        assert positive_score == base_score + 50, (base_score, positive_score)
        extended.write_text(f"EXT || {fen} || d2d4 || -30 || search\n", encoding="utf-8")
        proc.stdin.write(f"setoption name Extended Book File value {extended}\n")
        proc.stdin.write("setoption name OwnBook value true\n")
        assert restricted_score() == base_score - 30
        mate = "7k/5K2/6Q1/8/8/8/8/8 w - - 0 1"
        extended.write_text(f"EXT || {mate} || g6g7 || -50 || search\n", encoding="utf-8")
        proc.stdin.write(f"setoption name Extended Book File value {extended}\n")
        proc.stdin.write(f"position fen {mate}\ngo searchmoves g6g7 depth 1\n")
        proc.stdin.flush()
        lines = until("bestmove")
        assert any("score mate 1 " in line for line in lines), lines
    proc.stdin.write("setoption name OwnBook value false\n")
    proc.stdin.write("setoption name Diagnostics value false\n")
    proc.stdin.write("setoption name Mode value Unrestricted\n")
    proc.stdin.write("position startpos\ngo infinite\n")
    proc.stdin.flush()
    until("info depth")
    proc.stdin.write("stop\n")
    proc.stdin.flush()
    interrupted = until("bestmove")[-1]
    assert re.match(r"bestmove ([a-h][1-8][a-h][1-8][qrbn]?|0000)", interrupted), interrupted
    proc.stdin.write("setoption name Mode value 1997\n")
    proc.stdin.write("setoption name Diagnostics value true\n")
    proc.stdin.write("position startpos\ngo wtime 1600 btime 1600 movestogo 4\n")
    proc.stdin.flush()
    timed_lines = until("bestmove")
    assert any(line.startswith("info string clock normal_ms=170 hard_ms=503") for line in timed_lines), timed_lines
    proc.stdin.write("position startpos\ngo ponder movetime 100\n")
    proc.stdin.flush()
    until("info depth")
    proc.stdin.write("ponderhit\n")
    proc.stdin.flush()
    ponder_lines = until("bestmove")
    assert any(line.startswith("info string clock normal_ms=70 hard_ms=70") for line in ponder_lines), ponder_lines
    proc.stdin.write("position startpos\ngo ponder depth 1\n")
    proc.stdin.flush()
    until("info depth 1")
    proc.stdin.write("isready\n")
    proc.stdin.flush()
    assert not any(line.startswith("bestmove") for line in until("readyok"))
    proc.stdin.write("stop\n")
    proc.stdin.flush()
    until("bestmove")
    proc.stdin.write("quit\n")
    proc.stdin.flush()
    proc.wait(timeout=10)
    print("UCI handshake, ready, options, position, deterministic and threaded search: OK")
finally:
    if proc.poll() is None:
        proc.kill()
