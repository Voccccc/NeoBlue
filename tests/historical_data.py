#!/usr/bin/env python3
"""Check the versioned historical dataset without requiring network access."""

from accuracy_benchmark import MATCH_PGN, ROOT, ibm_log_overlap, load_games, read_json


archive = ROOT / "data" / "ibm-1997-history.json.gz"
data = read_json(archive)
manifest = read_json(ROOT / "data" / "ibm-1997-archive.json")
games = load_games(MATCH_PGN, 6, 260)
assert len(data["official_pgn"]) == len(games) == len(data["games"]) == len(data["cleaned_games"])
for pgn, full, clean, official, source in zip(
    games, data["games"], data["cleaned_games"], data["official_pgn"], manifest["games"]
):
    assert full["sha256"] == source["full"]["sha256"]
    assert clean["sha256"] == source["cleaned"]["sha256"]
    assert official["sha256"] == source["pgn"]["sha256"]
    assert len(pgn) == len(full["turns"]) == len(clean["turns"]) == source["played_moves"]
    for position, recorded, abridged in zip(pgn, full["turns"], clean["turns"]):
        assert position.recorded.uci() == recorded["move"] == abridged["move"]
        assert position.board.fen() == recorded["position"]["fen"]
        assert [move.uci() for move in position.board.move_stack] == recorded["position"]["history"]
        for field in ("turn", "side", "remaining_seconds", "moves_to_control"):
            assert recorded[field] == abridged[field]

anchor = next(turn for turn in data["games"][1]["turns"] if turn["turn"] == 37)
score = next(event for event in anchor["events"] if event.get("logged_t") == 182 and event["kind"] == "score")
assert score["scope"] == "played" and score["iteration"][0] == 11 and score["score"] == 37
assert score["work_counters"]["ni"]["printed"] == "89.54M"
assert score["pv"]["moves"][:3] == ["c2e4", "c8b8", "g2g3"]
candidates = next(position.record() for position in games[1] if position.board.fullmove_number == 37)
candidates["iterations"] = {11: {"move": "c2e4", "pv": ["c2e4", "c8b8"], "score": {"cp": 37}}}
comparison = ibm_log_overlap(archive, [candidates])
assert comparison["paired"] == comparison["agreed"] == 1 and comparison["sum_prefix_plies"] == 2
print("Verified archive hashes, full histories, clock markers and a source-backed PV")
