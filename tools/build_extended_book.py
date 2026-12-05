#!/usr/bin/env python3
"""Derive NeoBlue extended-book offsets from independent pre-rematch games."""

import argparse
import calendar
from collections import Counter, defaultdict
from dataclasses import dataclass
import datetime as dt
import glob
import gzip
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
ROOT = Path(__file__).resolve().parents[1]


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


def game_key(board, moves):
    identity = hashlib.blake2b(digest_size=16)
    identity.update(canonical_fen(board).encode("ascii"))
    for move in moves:
        identity.update(move.uci().encode("ascii") + b" ")
    return identity.digest()


def held_out_scores():
    # Validation PGNs are read solely to reject full copied scores, even if
    # names and dates were changed. Genuine opening transpositions stay usable.
    names = ("kasparov-deep-blue-1997.pgn", "kasparov-deep-blue-1996.pgn",
             "deep-blue-jr-1997.pgn", "deep-blue-prototype-1995.pgn")
    scores = set()
    for filename in names:
        with (ROOT / "data" / filename).open(encoding="utf-8") as stream:
            while game := chess.pgn.read_game(stream):
                if game.errors:
                    raise ValueError(f"invalid exclusion fixture {filename}")
                scores.add(game_key(game.board(), game.mainline_moves()))
    return scores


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
    result: float = 0.0
    recency: float = 0.0
    annotations: float = 0.0

    def add(self, played, elo, result, recency, nags):
        strength = min(2.5, max(.5, 2 ** ((elo - 2400) / 400)))
        weight = (1.0 if played else 0.25) * strength * (0.5 + 0.5 * recency)
        self.count += weight
        self.played += int(played)
        self.result += weight * (result if played else 0.5)
        self.recency += weight * recency
        self.annotations += weight * nags

    def bonus(self, total):
        relative = 14.0 * math.log((self.count + 0.5) / (max(0.0, total - self.count) + 0.5))
        absolute = min(22.0, 22.0 * math.log1p(self.played) / math.log1p(2000))
        result = 20.0 * (self.result / self.count - 0.5)
        recency = 12.0 * (self.recency / self.count - 0.5)
        nags = 8.0 * self.annotations / self.count
        confidence = self.count / (self.count + 8)
        score = confidence * (max(-24.0, min(24.0, relative)) + absolute + result + recency + nags)
        return max(-50, min(50, round(score)))


def build(args):
    stats = defaultdict(Evidence)
    seen = set()
    counts = Counter()
    sources = []
    excluded_scores = held_out_scores()
    for name in args.pgn:
        with Path(name).open("rb") as raw:
            digest = hashlib.sha256()
            for block in iter(lambda: raw.read(1024 * 1024), b""):
                digest.update(block)
        sources.append((Path(name).name, digest.hexdigest()))
        open_pgn = gzip.open if Path(name).suffix == ".gz" else open
        with open_pgn(name, "rt", encoding="utf-8-sig", errors="replace") as stream:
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
                if result is None or game.errors or game.board().fen() != chess.STARTING_FEN:
                    counts["invalid"] += 1
                    continue
                board = game.board()
                if not game.variations:
                    counts["invalid"] += 1
                    continue
                score_fingerprint = game_key(board, game.mainline_moves())
                if score_fingerprint in excluded_scores:
                    counts["reference"] += 1
                    continue
                names = tuple(headers.get(color, "").strip().casefold() for color in ("White", "Black"))
                identity = (score_fingerprint, names)
                if identity in seen:
                    counts["duplicates"] += 1
                    continue
                seen.add(identity)
                unique = {}
                annotation_date = latest_possible_date(headers.get("AnnotationDate", ""))
                use_annotations = (not args.mainline_only and annotation_date is not None
                                   and date <= annotation_date <= args.as_of)
                for key, observation in observations(game, board, args.max_plies,
                                                     use_annotations):
                    # Prefer a played move if the same edge also appears in commentary.
                    if not use_annotations:
                        observation = (*observation[:2], 0)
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
    emitted = 0
    with output.open("w", encoding="utf-8", newline="\n") as stream:
        stream.write("# NeoBlue extended book. Bonuses are clean-room estimates in centipawns.\n")
        stream.write(f"# Latest allowed game date {args.as_of}; accepted games {counts['accepted']}.\n")
        for name, checksum in sorted(sources):
            stream.write(f"# source sha256={checksum} file={name!r}\n")
        if args.attribution:
            stream.write(f"# {args.attribution}\n")
        for (fen, move), row in sorted(stats.items()):
            if row.played < args.min_observations:
                continue
            bonus = row.bonus(totals[fen])
            direct = bonus >= 45 and row.played >= 50 and row.played >= played_totals[fen] * .65
            action = "auto" if direct else "search"
            stream.write(f"EXT || {fen} || {move} || {bonus} || {action}\n")
            emitted += 1
    return counts, emitted


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("pgn", nargs="+", help="independent pre-match PGN files")
    parser.add_argument("-o", "--output", required=True)
    parser.add_argument("--as-of", type=dt.date.fromisoformat, default=LAST_PREMATCH_DAY,
                        help="latest eligible date (default and latest allowed: 1997-05-02)")
    parser.add_argument("--min-elo", type=int, default=2200,
                        help="minimum average rating; 0 also accepts unrated players")
    parser.add_argument("--max-plies", type=int, default=60, help="opening depth in half-moves")
    parser.add_argument("--mainline-only", action="store_true", help="ignore annotations and commentary alternatives")
    parser.add_argument("--min-observations", type=int, default=0,
                        help="minimum distinct played observations per exported edge")
    parser.add_argument("--attribution", help="one-line source and license notice for the derived book")
    args = parser.parse_args()
    if args.as_of > LAST_PREMATCH_DAY:
        parser.error("--as-of must precede the first game of the 1997 rematch")
    if (min(args.min_elo, args.min_observations) < 0 or not 1 <= args.max_plies <= 120
        or args.attribution and len(args.attribution.splitlines()) != 1):
        parser.error("expected nonnegative rating and observation limits, 1–120 plies, and one-line attribution")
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
