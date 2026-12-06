#!/usr/bin/env python3
"""Build NeoBlue's local endgame knowledge from independently probed WDL data."""

import argparse
import hashlib
import itertools
import json
import struct
from collections import Counter
from pathlib import Path

import chess
import chess.syzygy


def position_key(board):
    pieces = board.piece_map()
    keys = []
    for flip in (0, 7, 56, 63):
        swap = bool(flip & 56)
        atoms = sorted(((p.piece_type + 6 * (p.color == swap)) << 6) | (s ^ flip)
                       for s, p in pieces.items())
        key = 0
        for atom in reversed(atoms):
            key = (key << 10) | atom
        keys.append((key << 1) | int(board.turn == swap))
    return min(keys)


def nearby(square, radius):
    return [s for s in chess.SQUARES if 0 < chess.square_distance(s, square) <= radius]


def rom_positions():
    """Select fortress-shaped regions by geometry, independent of match moves."""
    for file, rank in itertools.product(range(4), (4, 5, 6)):
        pawn = chess.square(file, rank)
        for king in nearby(pawn, 1):
            for defending_rank in range(rank + 1, 8):
                defender = chess.square(file, defending_rank)
                for defending_rook in chess.SQUARES:
                    if chess.square_rank(defending_rook) != rank + 1 and chess.square_file(defending_rook) != file:
                        continue
                    for rook in chess.SQUARES:
                        yield "KRPvKR", {pawn:"P", king:"K", defender:"k", defending_rook:"r", rook:"R"}, 5
            if rank == 4:
                continue
            for major, name in (("q", "KQvKP"), ("r", "KRvKP")):
                for enemy_king in chess.SQUARES:
                    for piece in chess.SQUARES:
                        if chess.square_rank(piece) < rank - 1 and chess.square_file(piece) != file:
                            continue
                        yield name, {pawn:"P", king:"K", enemy_king:"k", piece:major}, 4


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("tablebase", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--positions", type=Path, help="additional FENs, one per line, for host only")
    parser.add_argument("--no-rom", action="store_true", help="omit the geometric ROM sample")
    parser.add_argument("--report", type=Path)
    args = parser.parse_args()
    if args.no_rom and not args.positions:
        parser.error("--no-rom requires --positions")

    entries = {}
    counts = Counter()
    with chess.syzygy.open_tablebase(str(args.tablebase)) as oracle:
        def record(board, family, rom):
            if not board.is_valid() or board.castling_rights or board.ep_square is not None:
                return
            key = position_key(board)
            if key in entries:
                return
            wdl = oracle.probe_wdl(board)
            # Cursed wins and blessed losses are dependent on the rule horizon.
            if abs(wdl) == 1:
                counts[family, "rule-dependent skipped"] += 1
                return
            value = {0: 1, 2: 2, -2: 3}[wdl]
            counts[family, ("draw", "win", "loss")[value - 1]] += 1
            entries[key] = value | (4 if rom and value == 1 else 0)

        if not args.no_rom:
            board = chess.Board(None)
            for family, pieces, size in rom_positions():
                if len(pieces) != size:
                    continue
                board.clear_board()
                for square, symbol in pieces.items():
                    board.set_piece_at(square, chess.Piece.from_symbol(symbol))
                for turn in (chess.WHITE, chess.BLACK):
                    board.turn = turn
                    record(board, family, True)
        if args.positions:
            for line in args.positions.read_text().splitlines():
                if line.strip() and not line.lstrip().startswith("#"):
                    board = chess.Board(line.strip())
                    if not 4 <= len(board.piece_map()) <= 6:
                        parser.error(f"expected a four- to six-piece FEN: {line}")
                    record(board, "host input", False)

    payload = bytearray(b"NBEND001")
    for key, value in sorted(entries.items()):
        payload.extend(struct.pack("<Q", (key << 3) | value))
    args.output.write_bytes(payload)
    report = {
        "records": len(entries),
        "rom_draws": sum(bool(value & 4) for value in entries.values()),
        "counts": {f"{family} {outcome}": count for (family, outcome), count in sorted(counts.items())},
        "sha256": hashlib.sha256(payload).hexdigest(),
        "source_files": {p.name: hashlib.sha256(p.read_bytes()).hexdigest()
                         for p in sorted(args.tablebase.glob("*.rtbw"))},
    }
    if args.report:
        args.report.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(report, indent=2))


if __name__ == "__main__":
    main()
