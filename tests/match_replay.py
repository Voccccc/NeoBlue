#!/usr/bin/env python3
"""Legality/agreement diagnostic over all six 1997 match scores.

Requires python-chess. Does not constrain engine moves to the historical score.
"""
import argparse
from collections import Counter
import pathlib
import subprocess
import sys

try:
    import chess
    import chess.pgn
except ImportError:
    raise SystemExit("Install the optional dependency: python -m pip install python-chess")


def read_until(proc, marker):
    lines = []
    while True:
        line = proc.stdout.readline()
        if not line:
            raise RuntimeError(f"engine exited before {marker}: {lines[-10:]}")
        line = line.strip()
        lines.append(line)
        if line.startswith(marker):
            return lines


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("engine", help="path to neoblue executable")
    parser.add_argument("--pgn", default="data/kasparov-deep-blue-1997.pgn")
    parser.add_argument("--stride", type=int, default=1, help="query every Nth ply (default: all)")
    parser.add_argument("--depth", type=int, default=1)
    args = parser.parse_args()
    pgn_path = pathlib.Path(args.pgn)
    proc = subprocess.Popen([args.engine], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                            stderr=subprocess.PIPE, text=True, bufsize=1)
    proc.stdin.write("uci\n")
    proc.stdin.flush()
    read_until(proc, "uciok")
    proc.stdin.write("setoption name OwnBook value false\n")
    proc.stdin.write("isready\n")
    proc.stdin.flush()
    read_until(proc, "readyok")
    games = 0
    queried = Counter()
    agrees = Counter()
    try:
        with pgn_path.open(encoding="utf-8") as f:
            while (game := chess.pgn.read_game(f)) is not None:
                games += 1
                board = game.board()
                for ply, historical in enumerate(game.mainline_moves()):
                    if ply % max(1, args.stride) == 0:
                        proc.stdin.write(f"position fen {board.fen()}\ngo depth {args.depth}\n")
                        proc.stdin.flush()
                        lines = read_until(proc, "bestmove")
                        best = lines[-1].split()[1]
                        move = chess.Move.from_uci(best) if best != "0000" else None
                        if move not in board.legal_moves:
                            raise AssertionError(f"illegal engine move {best} at game {games}, ply {ply}")
                        player = game.headers["White" if board.turn else "Black"]
                        queried[player] += 1
                        if move == historical:
                            agrees[player] += 1
                    if historical not in board.legal_moves:
                        raise AssertionError(f"illegal PGN move at game {games}, ply {ply}: {historical}")
                    board.push(historical)
    finally:
        proc.stdin.write("quit\n")
        proc.stdin.flush()
        proc.wait(timeout=10)
    if games != 6:
        raise AssertionError(f"expected six games, found {games}")
    total = sum(queried.values())
    matched = sum(agrees.values())
    print(f"games={games} queried_positions={total} legal_engine_moves={total}")
    print(f"historical_move_agreement={matched}/{total} ({(100 * matched / total if total else 0):.1f}%)")
    for player, count in sorted(queried.items()):
        print(f"{player}: {agrees[player]}/{count} ({100 * agrees[player] / count:.1f}%)")
    print("Agreement is diagnostic only; it is not a strength or fidelity pass criterion.")


if __name__ == "__main__":
    main()
