#!/usr/bin/env python3
"""Record NeoBlue's fixed-budget traces on the two published Deep Blue Jr. positions."""

import argparse
import json
import pathlib

try:
    import chess
    import chess.engine
    import chess.pgn
except ImportError:
    raise SystemExit("Install the optional dependency: python -m pip install python-chess")


TECHNICAL_POSITIONS = json.loads((pathlib.Path(__file__).resolve().parents[1]
                                  / "data" / "ibm-junior-depths.json").read_text(encoding="utf-8"))
FIRST_ITERATION = TECHNICAL_POSITIONS["first_iteration"]
COMBINED_RANGE_WIDTH = TECHNICAL_POSITIONS["combined_range_width"]
REFERENCE = {
    (row["game"], row["turn"], row["side"] == "white"):
        (row["maximum_host"], row["minimum_estimated_combined"])
    for row in TECHNICAL_POSITIONS["positions"]
}


def reference_positions(path):
    seen = set()
    with path.open(encoding="utf-8") as pgn:
        game_number = 0
        while game := chess.pgn.read_game(pgn):
            game_number += 1
            board = game.board()
            for move in game.mainline_moves():
                key = (game_number, board.fullmove_number, board.turn)
                if key in REFERENCE:
                    seen.add(key)
                    yield key, board.copy(), move
                board.push(move)
    if seen != REFERENCE.keys():
        raise ValueError("The PGN is missing a published reference position.")


def trace_position(engine, key, board, recorded, nodes):
    game, move_number, color = key
    host_depths, combined_lows = REFERENCE[key]
    print(f"game={game} move={move_number} side={chess.COLOR_NAMES[color]} recorded={recorded}")
    print("depth nb_host nb_combined nb_nodes nb_chip_probes mating_q_checks singular_q_checks "
          "chip_aborts root_ext pawn_ext threat_probes envelope_hits dbjr_host dbjr_combined_est")
    completed = 0
    with engine.analysis(board, chess.engine.Limit(nodes=nodes), game=game) as analysis:
        for info in analysis:
            trace = info.get("string", "")
            if not trace.startswith("trace "):
                continue
            fields = dict(field.split("=", 1) for field in trace.split()[1:])
            depth = int(fields["depth"])
            index = depth - FIRST_ITERATION
            host, combined = "-", "-"
            if 0 <= index < len(host_depths):
                host = host_depths[index]
                combined = f"{combined_lows[index]}-{combined_lows[index] + COMBINED_RANGE_WIDTH}"
            engine_nodes = sum(int(fields[field]) for field in (
                "host_search_nodes", "chip_tail_search_nodes", "chip_tail_qnodes"
            ))
            print(depth, fields["max_host_ply"], fields["max_combined_ply"],
                  engine_nodes, fields["chip_probes"], fields.get("chip_mating_checks", "-"),
                  fields.get("chip_singular_checks", "-"), fields.get("chip_aborts", "-"),
                  fields.get("chip_root_extensions", "-"), fields.get("chip_pawn_extensions", "-"),
                  fields.get("threat_probes", "-"), fields.get("envelope_hits", "-"), host, combined)
            completed += 1
        best = analysis.wait().move
    if best not in board.legal_moves or not completed:
        raise RuntimeError("Expected a legal best move and at least one completed iteration.")
    print(f"bestmove={best}\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("engine", type=pathlib.Path)
    parser.add_argument("--pgn", type=pathlib.Path, default=pathlib.Path(
        "data/kasparov-deep-blue-1997.pgn"))
    parser.add_argument("--nodes", type=int, default=200_000)
    parser.add_argument("--legacy-chip-order", action="store_true")
    parser.add_argument("--legacy-rook-files", action="store_true")
    parser.add_argument("--legacy-extensions", action="store_true")
    parser.add_argument("--chip-job-nodes", type=int)
    parser.add_argument("--chip-mating-checks", type=int, choices=range(5))
    parser.add_argument("--chip-singular-checks", type=int, choices=range(5))
    args = parser.parse_args()
    if args.nodes < 1:
        parser.error("--nodes must be positive")
    if args.chip_job_nodes is not None and not 0 <= args.chip_job_nodes <= 1_000_000:
        parser.error("--chip-job-nodes must be between 0 and 1000000")
    with chess.engine.SimpleEngine.popen_uci(str(args.engine.resolve())) as engine:
        options = {"OwnBook": False, "Mode": "Deterministic", "Hash": 4, "Diagnostics": True}
        if args.legacy_chip_order:
            options["Chip Square Arbitration"] = False
        if args.legacy_rook_files:
            options["Deep Blue Rook Files"] = False
        if args.legacy_extensions:
            options["Historical Extensions"] = False
        if args.chip_job_nodes is not None:
            options["Chip Job Nodes"] = args.chip_job_nodes
        if args.chip_mating_checks is not None:
            options["Chip Mating Checks"] = args.chip_mating_checks
        if args.chip_singular_checks is not None:
            options["Chip Singular Checks"] = args.chip_singular_checks
        engine.configure(options)
        for key, board, recorded in reference_positions(args.pgn):
            trace_position(engine, key, board, recorded, args.nodes)


if __name__ == "__main__":
    main()
