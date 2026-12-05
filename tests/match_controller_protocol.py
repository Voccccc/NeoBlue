#!/usr/bin/env python3
"""Check match protocol, clock boundaries, review branching and book pondering."""

import sys
from pathlib import Path

from match_controller_replay import Uci, chess, fields, state


with Uci(Path(sys.argv[1])) as e:
    e.command("setoption name Historical Match value true",
              "setoption name Diagnostics value true",
              "setoption name OwnBook value false",
              "setoption name Move Overhead value 0",
              "setoption name Match Clock Rate value 100000000")
    fixture = "7k/7p/8/8/8/8/P6P/K7 w - - 0 "
    for turn, award, next_control in ((40, 3600000, "20"), (60, 1800000, "0")):
        e.command("ucinewgame", "position fen "+fixture+str(turn), "matchclock 10000 20000",
                  "go depth 1")
        lines = e.until("bestmove ")
        played = lines[-1].split()[1]
        assert fields(lines, "info string clock ")["normal_ms"] == "5000"
        e.command("position fen "+fixture+str(turn)+" moves "+played, "matchcommit")
        s = state(e)
        assert s["confirmed"] == "1" and s["white_ms"] == str(10000+award), s
        assert s["black_ms"] == "20000" and s["moves_to_control"] == "1", s
        board = chess.Board(fixture+str(turn))
        board.push_uci(played)
        reply = next(iter(board.legal_moves)).uci()
        e.command("position fen "+fixture+str(turn)+" moves "+played+" "+reply, "matchcommit")
        s = state(e)
        assert s["black_ms"] == str(20000+award) and s["moves_to_control"] == next_control, s

    e.command("ucinewgame", "position startpos", "go depth 1")
    played = e.until("bestmove ")[-1].split()[1]
    e.command("position startpos moves "+played+" e7e5", "go ponder depth 1")
    e.until("info depth 1 ")
    e.command("isready")
    assert not any(line.startswith("bestmove ") for line in e.until("readyok"))
    e.command("matchclock 6000 7000 3000 5000 250", "ponderhit")
    lines = e.until("bestmove ")
    assert fields(lines, "info string match_search ")["ponder"] == "hit"
    assert fields(lines, "info string clock ")["ponder_credit_ms"] == "250"
    s = state(e)
    assert s["hits"] == "1" and s["confirmed"] == "1" and s["white_ms"] == "6000", s

    e.command("ucinewgame", "position startpos", "go depth 1")
    played = e.until("bestmove ")[-1].split()[1]
    e.command("position startpos moves "+played+" e7e5", "go ponder depth 1")
    e.until("info depth 1 ")
    e.command("stop")
    e.until("bestmove ")
    e.command("position startpos moves "+played+" d7d5", "go depth 1")
    e.until("bestmove ")
    s = state(e)
    assert s["hits"] == "0" and s["misses"] == "1" and s["confirmed"] == "1", s

    cycle = "g1f3 g8f6 f3g1 f6g8"
    e.command("ucinewgame", f"position startpos moves {cycle} {cycle}", "matchcommit")
    assert state(e)["repetitions"] == "3"
    e.command("position startpos moves e2e4 e7e9", "matchcommit")
    assert state(e)["ply"] == "8"
    e.command("position startpos", "matchcommit")
    s = state(e)
    assert s["repetitions"] == "1" and s["ply"] == "0" and s["hits"] == "0", s

    e.command("setoption name OwnBook value true", "ucinewgame",
              "position startpos", "go ponder depth 1", "isready")
    assert not any(line.startswith("bestmove ") for line in e.until("readyok"))
    e.command("ponderhit")
    lines = e.until("bestmove ")
    assert fields(lines, "info string book_decision ")["source"] == "repertoire"
    assert lines[-1].split()[1] == "e2e4"
    e.command("position startpos moves e2e4", "matchcommit")
    assert state(e)["book"] == "1"
    e.command("setoption name OwnBook value false", "position startpos", "go depth 1")
    assert fields(e.until("bestmove "), "info string book_decision ")["source"] == "repertoire"
    e.command("ucinewgame", "position startpos", "go depth 1")
    assert not fields(e.until("bestmove "), "info string book_decision ")

    e.command("setoption name OwnBook value false",
              "setoption name Match Clock Rate value 0",
              "setoption name Cluster Simulation value Deterministic",
              "ucinewgame", "position startpos", "matchclock -1 -1 2 4 0", "go depth 6 nodes 60000")
    lines = e.until("bestmove ")
    assert fields(lines, "info string match_search ")["clock_source"] == "cluster", lines
    assert fields(lines, "info string clock ")["timeout"] == "1", lines

    e.command("setoption name Cluster Simulation value Off", "setoption name Mode value Deterministic",
              "position startpos", "go wtime 1 btime 1 depth 1")
    lines = e.until("bestmove ")
    assert not fields(lines, "info string match_search ")
    assert any(line.startswith("info depth 1 ") for line in lines)
