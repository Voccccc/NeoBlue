"""Synthetic controls for the experimental chip pin-pressure model."""
import subprocess
import sys

with subprocess.Popen([sys.argv[1]], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True) as engine:
    def pin(fen):
        print("position fen " + fen + "\neval", file=engine.stdin, flush=True)
        score = None
        for line in engine.stdout:
            if line.startswith("info string eval_component family=pinned "):
                score = int(line.rsplit("=", 1)[1])
            if line.startswith("info string eval_end "):
                assert score is not None
                return score
        raise AssertionError("missing evaluation")

    # An exposed rook behind the knight is a target. A king defending that
    # rook makes a queen-for-rook exchange unattractive.
    assert pin("4q1k1/8/8/8/8/8/4N3/K3R3 w - - 0 1") < 0
    assert pin("4q1k1/8/8/8/8/8/4N3/3KR3 w - - 0 1") == 0
    assert pin("3kr3/4n3/8/8/8/8/8/4Q1K1 b - - 0 1") == 0
    # A second attacker increases net pressure on a king pin.
    lone = pin("4r1k1/8/8/8/8/8/4N3/4K3 w - - 0 1")
    extra = pin("4r1k1/8/8/1b6/8/8/4N3/4K3 w - - 0 1")
    assert extra < lone < 0
    print("quit", file=engine.stdin, flush=True)
    assert engine.wait(timeout=10)==0
