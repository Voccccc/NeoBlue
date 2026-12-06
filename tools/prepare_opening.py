#!/usr/bin/env python3
"""Review a period repertoire with NeoBlue before loading it for play."""

import argparse
from collections import Counter
import hashlib
import json
from pathlib import Path

import chess
import chess.engine


def candidates(path):
    nodes = {}

    def add(board, move, weight):
        if weight <= 0 or not board.is_valid():
            raise ValueError("expected a positive weight and a legal chess position")
        fen = board.fen(en_passant="fen")
        _, moves = nodes.setdefault(" ".join(fen.split()[:4]), (board.copy(), Counter()))
        moves[move] = min(100_000_000, moves[move] + min(weight, 100_000))

    for index, raw in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        row = raw.strip()
        if not row or row.startswith("#"):
            continue
        try:
            parts = row.split(" || ")
            if parts[0] == "LINE":
                _, weight, moves = parts
                board = chess.Board()
                for token in moves.split():
                    move = board.parse_uci(token)
                    add(board, move, int(weight))
                    board.push(move)
            else:
                fen, candidate = parts
                move, *weight = candidate.split()
                if len(weight)>1:
                    raise ValueError("expected a move and optional weight")
                board = chess.Board(fen)
                add(board, board.parse_uci(move), int(weight[0]) if weight else 1)
        except ValueError as error:
            raise ValueError(f"{path}:{index}: {error}") from error
    if not nodes:
        raise ValueError(f"{path}: no repertoire candidates")
    return nodes.values()


def prepare(engine_path, book, depth, nodes, margin):
    options = {"Mode": "Deterministic", "Threads": 1, "Hash": 4, "OwnBook": False,
               "Reconstructed Host": True, "Chip Evaluation": True}
    limit = chess.engine.Limit(depth=depth, nodes=nodes)
    rows, approved = [], []
    with chess.engine.SimpleEngine.popen_uci(str(engine_path.resolve()), timeout=60) as engine:
        engine.configure(options)

        def run(board, move=None):
            result = engine.analyse(board, limit, game=object(), root_moves=[move] if move else None)
            pv = result.get("pv", [])
            value = result.get("score")
            return {"depth": result.get("depth", 0), "nodes": result.get("nodes", 0),
                    "score": value.pov(board.turn).score(mate_score=30000) if value is not None else None,
                    "pv": [m.uci() for m in pv]}

        for board, moves in candidates(book):
            best = run(board)
            fen = board.fen(en_passant="fen")
            history = [m.uci() for m in board.move_stack]
            for move, weight in sorted(moves.items(), key=lambda item: item[0].uci()):
                check = best if best["pv"][:1] == [move.uci()] else run(board, move)
                complete = (min(best["depth"], check["depth"]) >= depth
                            and best["score"] is not None and check["score"] is not None
                            and check["pv"][:1] == [move.uci()] and bool(best["pv"]))
                gap = max(0, best["score"] - check["score"]) if complete else None
                status = "incomplete" if gap is None else "review" if gap > margin else "approved"
                rows.append({"fen": fen, "history": history, "move": move.uci(), "weight": weight,
                             "status": status, "gap": gap, "best": best, "candidate": check})
                if status == "approved":
                    # The engine caps each record, while transposed line weights accumulate.
                    approved.extend(f"{fen} || {move.uci()} {min(weight-offset,100_000)}"
                                    for offset in range(0, weight, 100_000))
    return {
        "settings": {"depth": depth, "nodes": nodes, "review_margin": margin, "uci": options},
        "engine_sha256": hashlib.sha256(engine_path.read_bytes()).hexdigest(),
        "book_sha256": hashlib.sha256(book.read_bytes()).hexdigest(),
        "summary": dict(Counter(row["status"] for row in rows)),
        "rows": rows,
    }, approved


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("engine", type=Path)
    parser.add_argument("repertoire", type=Path)
    parser.add_argument("--depth", type=int, default=5)
    parser.add_argument("--nodes", type=int, default=500_000)
    parser.add_argument("--margin", type=int, default=35)
    parser.add_argument("--report", type=Path, required=True)
    parser.add_argument("--approved-book", type=Path)
    args = parser.parse_args()
    if args.depth < 1 or args.nodes < 1 or args.margin < 0:
        parser.error("depth and nodes must be positive and margin must be nonnegative")
    paths = [p.resolve() for p in (args.engine, args.repertoire, args.report, args.approved_book) if p]
    if len(set(paths)) != len(paths):
        parser.error("use separate paths for inputs, report and approved book")
    report, approved = prepare(args.engine, args.repertoire, args.depth, args.nodes, args.margin)
    args.report.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    if args.approved_book:
        header = f"# NeoBlue pregame review at depth {args.depth}, {args.nodes} visits, {args.margin} cp margin."
        args.approved_book.write_text("\n".join([header, *approved]) + "\n", encoding="utf-8")
    print(json.dumps(report["summary"], sort_keys=True))


if __name__ == "__main__":
    main()
