#!/usr/bin/env python3
"""Derive NeoBlue extended-book offsets from independent pre-rematch games."""

import argparse
import calendar
from collections import Counter, defaultdict
from dataclasses import dataclass
import datetime as dt
import glob
import hashlib
import math
from pathlib import Path
import re

try:
    import chess
    import chess.pgn
except ImportError:
    raise SystemExit("Install the optional dependency: python -m pip install python-chess")


LAST_PREMATCH_DAY = dt.date(1997, 5, 2)
RESULTS = {"1-0": 1.0, "0-1": 0.0, "1/2-1/2": 0.5}
REFERENCE_PLAYER = re.compile(r"\b(?:deep[\s-]*(?:blue|thought)|neoblue)\b", re.IGNORECASE)


def latest_possible_date(raw):
    """Use a known upper bound so partial dates cannot leak match games."""
    parsed = re.fullmatch(r"(\d{4})\.(\d{2}|\?\?)\.(\d{2}|\?\?)", raw)
    if not parsed:
        return None
    year, month, day = parsed.groups()
    try:
        year = int(year)
        month = 12 if month == "??" else int(month)
        day = calendar.monthrange(year, month)[1] if day == "??" else int(day)
        return dt.date(year, month, day)
    except ValueError:
        return None


def rating(headers, key):
    try:
        elo = int(headers.get(key, "0"))
        return elo if elo > 0 else None
    except ValueError:
        return None


def canonical_fen(board):
    # Keep the pseudo-legal EP convention used by NeoBlue's book keys.
    return " ".join(board.fen(en_passant="xfen").split()[:4] + ["0", "1"])


def annotation(nags):
    return int(bool(nags & {1, 3, 5})) - int(bool(nags & {2, 4, 6, 9}))


def game_key(game, board):
    identity = hashlib.blake2b(digest_size=16)
    identity.update(canonical_fen(board).encode("ascii"))
    for field in ("White", "Black"):
        identity.update(game.headers.get(field, "").strip().casefold().encode("utf-8") + b"\0")
    for move in game.mainline_moves():
        identity.update(move.uci().encode("ascii") + b" ")
    return identity.digest()


def observations(node, board, plies, include_variations, played_line=True):
    if not plies:
        return
    choices = node.variations if include_variations else node.variations[:1]
    if not choices:
        return
    fen = canonical_fen(board)
    for index, child in enumerate(choices):
        played = played_line and index == 0
        yield (fen, child.move.uci()), (played, board.turn, annotation(child.nags))
        board.push(child.move)
        yield from observations(child, board, plies - 1, include_variations, played)
        board.pop()


@dataclass(slots=True)
class Evidence:
    count: float = 0.0
    played: int = 0
    player: float = 0.0
    result: float = 0.0
    recency: float = 0.0
    annotations: float = 0.0

    def add(self, played, elo, result, recency, nags):
        weight = 1.0 if played else 0.25
        self.count += weight
        self.played += int(played)
        self.player += weight * elo
        self.result += weight * (result if played else 0.5)
        self.recency += weight * recency
        self.annotations += weight * nags

    def bonus(self, total):
        frequency = 10.0 * math.log((self.count + 0.5) / (total - self.count + 0.5))
        player = 0.015 * (self.player / self.count - 2400.0)
        result = 12.0 * (self.result / self.count - 0.5)
        recency = 6.0 * (self.recency / self.count - 0.5)
        nags = 8.0 * self.annotations / self.count
        return max(-50, min(50, round(frequency + player + result + recency + nags)))


def build(args):
    stats = defaultdict(Evidence)
    seen = set()
    counts = Counter()
    sources = []
    for name in args.pgn:
        with Path(name).open("rb") as raw:
            digest = hashlib.sha256()
            for block in iter(lambda: raw.read(1024 * 1024), b""):
                digest.update(block)
        sources.append((Path(name).name, digest.hexdigest()))
        with Path(name).open(encoding="utf-8-sig", errors="replace") as stream:
            while (game := chess.pgn.read_game(stream)) is not None:
                headers = game.headers
                date = latest_possible_date(headers.get("Date", ""))
                if date is None or date > args.as_of:
                    counts["date"] += 1
                    continue
                if any(REFERENCE_PLAYER.search(headers.get(color, "")) for color in ("White", "Black")):
                    counts["reference"] += 1
                    continue
                white = rating(headers, "WhiteElo")
                black = rating(headers, "BlackElo")
                if args.min_elo and (white is None or black is None or (white + black) / 2 < args.min_elo):
                    counts["rating"] += 1
                    continue
                result = RESULTS.get(headers.get("Result"))
                if result is None or game.errors:
                    counts["invalid"] += 1
                    continue
                board = game.board()
                identity = game_key(game, board)
                if identity in seen:
                    counts["duplicates"] += 1
                    continue
                seen.add(identity)
                unique = {}
                for key, observation in observations(game, board, args.max_plies, not args.mainline_only):
                    # Prefer a played move if the same edge also appears in commentary.
                    if key not in unique or observation[0] and not unique[key][0]:
                        unique[key] = observation
                recent = math.exp(-(args.as_of - date).days / (365.2425 * 15.0))
                for key, (played, color, nags) in unique.items():
                    elo = (white if color else black) or 2400
                    score = result if color else 1.0 - result
                    stats[key].add(played, elo, score, recent, nags)
                counts["accepted"] += 1

    totals = Counter()
    played_totals = Counter()
    for (fen, _), row in stats.items():
        totals[fen] += row.count
        played_totals[fen] += row.played

    output = Path(args.output)
    output.parent.mkdir(parents=True, exist_ok=True)
    with output.open("w", encoding="utf-8", newline="\n") as stream:
        stream.write("# NeoBlue extended book. Bonuses are clean-room estimates in centipawns.\n")
        stream.write(f"# Latest allowed game date {args.as_of}; accepted games {counts['accepted']}.\n")
        for name, checksum in sorted(sources):
            stream.write(f"# source sha256={checksum} file={name!r}\n")
        for (fen, move), row in sorted(stats.items()):
            bonus = row.bonus(totals[fen])
            direct = bonus >= 45 and row.played >= 50 and row.played >= played_totals[fen] * .65
            action = "auto" if direct else "search"
            stream.write(f"EXT || {fen} || {move} || {bonus} || {action}\n")
    return counts, len(stats)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("pgn", nargs="+", help="independent pre-match PGN files")
    parser.add_argument("-o", "--output", required=True)
    parser.add_argument("--as-of", type=dt.date.fromisoformat, default=LAST_PREMATCH_DAY,
                        help="latest eligible date (default and latest allowed: 1997-05-02)")
    parser.add_argument("--min-elo", type=int, default=2200,
                        help="minimum average rating; 0 also accepts unrated players")
    parser.add_argument("--max-plies", type=int, default=60, help="opening depth in half-moves")
    parser.add_argument("--mainline-only", action="store_true", help="ignore commentary alternatives")
    args = parser.parse_args()
    if args.as_of > LAST_PREMATCH_DAY:
        parser.error("--as-of must precede the first game of the 1997 rematch")
    if args.min_elo < 0 or not 1 <= args.max_plies <= 120:
        parser.error("expected nonnegative --min-elo and --max-plies between 1 and 120")
    paths = []
    for name in args.pgn:
        matches = [name] if Path(name).is_file() else sorted(glob.glob(name))
        if not matches:
            parser.error(f"no PGN files matched {name!r}")
        paths.extend(matches)
    args.pgn = paths
    counts, records = build(args)
    print(f"accepted_games={counts['accepted']} rejected_dates={counts['date']} "
          f"rejected_ratings={counts['rating']} rejected_invalid={counts['invalid']} "
          f"rejected_reference={counts['reference']} "
          f"duplicate_games={counts['duplicates']} position_move_records={records} output={args.output}")


if __name__ == "__main__":
    main()
