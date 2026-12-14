"""Check speculative forecasts independently from automatic book moves."""
from pathlib import Path
import gzip
import json
import sys
from tempfile import TemporaryDirectory
from match_controller_replay import Uci, chess, fields, position, ROOT


def forecast(e, pos):
    e.command(pos, "bookforecast")
    return fields(e.until("info string book_forecast "), "info string book_forecast ")["move"]


def synthetic(exe):
    with TemporaryDirectory() as tmp, Uci(exe) as e:
        path = Path(tmp) / "bonus.book"
        board = chess.Board()
        board.push_uci("e2e4")
        prefix = "EXT || " + board.fen() + " || "
        e.command("setoption name Historical Match value true",
                  "setoption name BookFile value <empty>")
        for bonus, expected in [(8, "e7e5"), (10, "-"), (12, "c7c5")]:
            path.write_text(prefix + "e7e5 || 10 || search\n" +
                            prefix + f"c7c5 || {bonus} || search\n")
            e.command("ucinewgame", f"setoption name Extended Book File value {path}")
            pos = position(board)
            assert forecast(e, pos) == expected
            e.command(pos, "go depth 1")
            assert "info string opening book" not in e.until("bestmove ")
        direct = Path(tmp) / "direct.book"
        direct.write_text("LINE || 1 || e2e4\n")
        e.command("ucinewgame", f"setoption name BookFile value {direct}",
                  "position startpos", "go depth 1")
        assert e.until("bestmove ")[-1] == "bestmove e2e4 ponder c7c5"
        e.command("setoption name Ponder value false", "position startpos", "go depth 1")
        assert e.until("bestmove ")[-1] == "bestmove e2e4"


def archive(exe):
    data = ROOT / "data"
    starts = json.loads(gzip.decompress((data/"search-starts.json.gz").read_bytes()))
    logs = json.loads(gzip.decompress((data/"ibm-1997-history.json.gz").read_bytes()))
    rows = []
    with Uci(exe) as e:
        e.command("setoption name Profile value Most Faithful")
        for game, log in zip(starts, logs["games"], strict=True):
            for s in game["starts"]:
                if s["source"] != "book":
                    continue
                turn = log["turns"][s["turn"]-1]
                history = turn["position"]["history"]
                board = chess.Board(turn["position"]["initial_fen"])
                for move in history[:-1]:
                    board.push_uci(move)
                pred = forecast(e, position(board))
                assert pred == "-" or chess.Move.from_uci(pred) in board.legal_moves
                guess = next(x for x in reversed(turn["events"])
                             if x["kind"] == "guess" and x["line"] < s["line"])
                rows.append((pred, guess["move"], history[-1]))
    assert len(rows) == 59
    print("roots, forecasts, IBM guesses matched, actual replies matched",
          len(rows), sum(p != "-" for p,g,a in rows),
          sum(p == g for p,g,a in rows), sum(p == a for p,g,a in rows))


if __name__ == "__main__":
    synthetic(Path(sys.argv[1]))
    archive(Path(sys.argv[1]))
