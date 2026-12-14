"""UCI cross-turn regression tests using a synthetic pawn ending."""
from pathlib import Path
import sys
from match_controller_replay import Uci, chess
from memory_study import configure, extract, search

FEN = "7k/7p/8/8/8/8/P6P/K7 w - - 0 1"
ROOT = "position fen " + FEN
GO = "go depth 8 nodes 200000"


def seed(engine, mode="Resume"):
    configure(engine, mode)
    r = search(engine, ROOT, GO)
    assert r["memory"]["hit"] == "0" and r["depth"] == 8, r
    assert len(r["pv"]) >= 3 and r["pv"][0] == r["best"]
    return r["pv"]


def follow(pv):
    return ROOT + " moves " + " ".join(pv[:2])


def test(exe):
    with Uci(exe) as e:
        for mode, first in [("Hints", "3"), ("Resume", "5")]:
            pv = seed(e, mode)
            r = search(e, follow(pv), GO)
            m = r["memory"]
            assert (m["hit"], m["hint"], m["first"]) == ("1", pv[2], first), r
            print(mode, r["depth"], r["nodes"], r["best"])
        pv = seed(e)
        r = search(e, follow(pv), "go depth 4 nodes 1")
        assert r["memory"]["first"] == "4" and r["best"] == pv[2], r
        for reset in ["ucinewgame", "setoption name Clear Hash",
                      "setoption name Hash value 8",
                      "setoption name Profile value Historical Match\nsetoption name Profile value Custom"]:
            pv = seed(e)
            e.command(reset)
            assert search(e, follow(pv), GO)["memory"]["hit"] == "0"
        for isolated in (True, False):
            pv = seed(e)
            board = chess.Board(FEN)
            board.push_uci(pv[0])
            other = next(m.uci() for m in board.legal_moves if m.uci() != pv[1])
            board.push_uci(pv[1])
            pos = "position fen " + board.fen() if isolated else follow([pv[0], other])
            assert search(e, pos, GO)["memory"]["hit"] == "0"
        pv = seed(e)
        e.command(follow(pv), "go infinite")
        lines = e.until("info depth 3 ")
        e.command("stop")
        assert not any("search_memory" in line for line in lines + e.until("bestmove "))
        e.command(follow(pv), "go depth 3 searchmoves " + pv[2])
        assert not any("search_memory" in line for line in e.until("bestmove "))
        for release in ("stop", "ponderhit"):
            e.command(follow(pv), "go ponder depth 8")
            lines = e.until("info depth 8 ")
            e.command(release)
            r = extract(lines + e.until("bestmove "))
            assert r["memory"]["hit"] == "1" and r["memory"]["ponder"] == "1", r
        assert len(r["pv"]) >= 3
        next_pos = follow(pv) + " " + " ".join(r["pv"][:2])
        assert search(e, next_pos, GO)["memory"]["hint"] == r["pv"][2]
        configure(e, "Off")
        e.command(follow(pv), GO)
        lines = e.until("bestmove ")
        assert not any("search_memory" in line for line in lines)
        print("Off", extract(lines)["nodes"], lines[-1])


if __name__ == "__main__":
    test(Path(sys.argv[1]))
