#!/usr/bin/env python3
"""Component checks for the logical Deep Blue evaluation configuration."""

from collections import Counter
import subprocess
import sys


def fields(line):
    return dict(item.split("=", 1) for item in line.split()[3:] if "=" in item)


def read_until(proc, prefix):
    lines = []
    for line in proc.stdout:
        lines.append(line.strip())
        if line.startswith("info string " + prefix) or line.startswith(prefix):
            return lines
    raise AssertionError((prefix, lines[-8:]))


def send(proc, *commands):
    proc.stdin.write("\n".join(commands) + "\n")
    proc.stdin.flush()


def eval_position(proc, position=None, command="eval"):
    send(proc, *(["position " + position] if position else []), command)
    lines = read_until(proc, "eval_end")
    result = fields(lines[-1])
    components = {fields(line)["family"]: int(fields(line)["cp"])
                  for line in lines if line.startswith("info string eval_component ")}
    components.update({key: int(value) for key, value in fields(lines[-2]).items()})
    assert sum(components.values()) == int(result["total"]), (components, result)
    assert int(result["fast"]) + int(result["slow"]) == int(result["total"]), result
    assert len(components) == 44, len(components)
    return fields(lines[0]), result, components


def check_config(proc):
    send(proc, "position startpos", "evalconfig")
    lines = read_until(proc, "config_end")
    registers, tables = {}, {}
    for line in lines[1:-1]:
        kind = line.split()[2]
        row = fields(line)
        if kind in {"config_phase", "config_inputs"}:
            continue
        bits = int(row["bits"])
        words = tuple(int(word) for word in row["raw"].split(","))
        assert all(0 <= word < 2**bits for word in words), row["family"]
        key = row["family"], int(row["bank"])
        entries = registers if kind == "config_register" else tables
        assert key not in entries
        entries[key] = bits, words
    assert len(registers) == 54 and sum(len(words) for _, words in tables.values()) == 8096
    assert tables["piece_placement", 0][0] == 10
    assert len(tables["piece_placement", 0][1]) == 1024
    words = tables["piece_placement", 0][1]
    assert words[64 + 12] == 100 and words[9 * 64 + 52] == 100 and words[64] == 0
    for bank in range(8):
        width, words = tables["mobility", bank]
        assert width == 9 and len(words) == 128
        for offset in range(0, 128, 16):
            assert words[offset + 7] == words[offset + 8] == 0
    raw = tables["rooks_on_files", 0][1]
    assert raw == tables["rooks_on_files", 1][1]
    assert len(raw) == 192 and raw[108] & 63 < raw[112] & 63 < raw[116] & 63
    assert Counter(family for family, _ in registers)["rook_seventh"] == 12
    assert registers["evaluation_control", 0] == (32, (0,))
    return fields(lines[0])["checksum"]


with subprocess.Popen([sys.argv[1]], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                      text=True, bufsize=1) as engine:
    checksum = check_config(engine)
    root, result, terms = eval_position(engine)
    assert root["checksum"] == checksum and result["total"] == "8"
    assert terms["material"] == terms["mobility"] == terms["pawn_shelter"] == 0
    leaf, _, terms = eval_position(engine, command="eval moves e2e4 e7e5 g1f3")
    assert leaf["checksum"] == checksum and terms["development"] > 0
    sparse, result, terms = eval_position(engine, "fen 4k3/8/8/3P4/3P4/8/8/3RK3 w - - 0 1")
    assert sparse["checksum"] != checksum
    assert terms["multiple_pawns"] < 0 and terms["passed_pawns"] > 0
    assert terms["rook_behind_passed"] > 0
    _, _, storm = eval_position(engine, "fen rq4k1/8/6P1/8/8/8/8/RQ4K1 w - - 0 1")
    assert storm["pawn_storm"] > 0 and storm["mobility"] != 0
    _, _, opposite = eval_position(engine, "fen 4k3/8/8/3P4/8/2B5/2b5/4K3 w - - 0 1")
    assert opposite["opposite_bishop_reduction"] < 0
    king, _, terms = eval_position(engine, "fen 4r1k1/8/8/8/8/8/4N3/4K3 w - - 0 1")
    assert terms["pinned"] < 0
    _, _, opposing = eval_position(engine, "fen 4k3/4n3/8/8/8/8/8/4R1K1 b - - 0 1")
    for name, value in terms.items():
        assert opposing[name] == -value, (name, value, opposing[name])
    lever = "fen 4k3/8/8/p1p5/1P6/8/8/1R2K3 w - - 0 1"
    locked = "fen 4k3/8/8/p1p5/8/1P6/8/1R2K3 w - - 0 1"
    assert eval_position(engine, lever)[2]["rooks_on_files"] > eval_position(engine, locked)[2]["rooks_on_files"]
    # Replaying a queen exchange changes the leaf phase while retaining the root upload.
    exchange = "fen 4k3/8/3q4/8/8/3Q4/8/4K3 w - - 0 1"
    a, _, _ = eval_position(engine, exchange)
    b, _, _ = eval_position(engine, command="eval moves d3d6")
    assert a["checksum"] == b["checksum"] and a["leaf_phase"] == "8" and b["leaf_phase"] == "4"
    send(engine, "eval moves d3d8")
    assert "illegal move" in read_until(engine, "eval_error")[-1]
    send(engine, "setoption name Chip Evaluation value true", "setoption name OwnBook value false",
         "setoption name Mode value Deterministic", "setoption name Diagnostics value true")
    for window in (0, 32):
        send(engine, "position startpos", f"setoption name Chip Fast Window value {window}", "go depth 2")
        report = read_until(engine, "bestmove")
        stats = next(fields(line) for line in report if line.startswith("info string chip_eval "))
        assert int(stats["fast_tests"]) > 0 and int(stats["slow_tests"]) > 0
        if window == 0:
            assert stats["fast_tests"] == stats["slow_tests"]
        else:
            assert int(stats["fast_tests"]) > int(stats["slow_tests"])
    send(engine, "setoption name Reconstructed Host value true",
         "setoption name Three Piece Endgames value false", "setoption name Chip Fast Window value 0")
    for option, fen, move, depth, field in (
        ("Chip Sixth Rank Pawn Extension", "7k/8/8/4P3/8/8/8/K7 w - - 0 1", "e5e6", 1, "chip_pawn_extensions"),
        ("Chip Multiple Or Pinned Hung Extension", "7k/8/n7/8/3b4/8/8/R6K w - - 0 1", "a1a4",
         1, "chip_hung_extensions"),
        ("Chip Consecutive Hung Extension", "7k/n7/8/8/3b4/8/8/R6K w - - 0 1", "a1a4",
         3, "chip_hung_extensions"),
    ):
        for enabled in ("false", "true"):
            send(engine, f"setoption name {option} value {enabled}", f"position fen {fen}",
                 f"go depth {depth} searchmoves {move}")
            report = read_until(engine, "bestmove")
            stats = next(fields(line) for line in report if line.startswith("info string trace "))
            assert (int(stats[field]) > 0) == (enabled == "true"), report
        send(engine, f"setoption name {option} value false")
    send(engine, "setoption name Three Piece Endgames value true")
    # Both sides castle, then Black moves its rook away from the king wing.
    castle = "fen 4k2r/6pp/8/8/8/4p3/P4PQ1/4K2R w Kk - 0 1 moves e1g1 e8g8 f2e3 f8e8"
    _, _, old_castle = eval_position(engine, castle)
    send(engine, "setoption name Historical Evaluation Interactions value true")
    _, _, combined = eval_position(engine, castle)
    assert old_castle["rook_king_pressure"] == 0
    assert combined["rook_king_pressure"] > 0
    assert combined["rooks_on_files"] < old_castle["rooks_on_files"]
    low_material = castle.replace("P4PQ1", "P4P2")
    _, _, reduced = eval_position(engine, low_material)
    assert 0 <= reduced["rook_king_pressure"] < combined["rook_king_pressure"]
    before_castle = castle.replace("e8g8 f2e3 f8e8", "h7h6 f2e3")
    _, _, prospective = eval_position(engine, before_castle)
    _, _, no_rights = eval_position(engine, before_castle.replace("w Kk", "w K"))
    assert prospective["rook_king_pressure"] > 0 and no_rights["rook_king_pressure"] == 0

    send(engine, "setoption name Historical Two Part Scores value true",
         "setoption name Chip Fast Window value 0",
         "position fen 7k/8/8/8/8/8/4Q3/K7 w - - 0 1 moves a1a2 h8g8 a2a1 g8h8 a1a2 h8g8 a2a1")
    for cluster in ("Off", "Deterministic"):
        send(engine, f"setoption name Cluster Simulation value {cluster}")
        for preference in (1, -1):
            send(engine, f"setoption name Draw Preference value {preference}", "go searchmoves g8h8 depth 1")
            report = read_until(engine, "bestmove")
            assert report[-1].split()[1] == "g8h8"
            assert any(" score cp 0 " in line for line in report), report
            pair = next(fields(line) for line in report if line.startswith("info string score_words "))
            assert pair["primary"] == "0" and int(pair["secondary"]) == preference * 4, pair
    send(engine, "quit")
    assert engine.wait(timeout=10) == 0
print("Verified configuration widths, root lifetime, component scores and both chip evaluation paths")
