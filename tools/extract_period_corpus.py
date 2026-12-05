#!/usr/bin/env python3
"""Filter the Figshare all.pgn archive using the January 1997 FIDE GM roster."""

import argparse
from collections import Counter
from datetime import date
import gzip
import html
from pathlib import Path
import re
import unicodedata
import zipfile

from build_extended_book import LAST_PREMATCH_DAY, latest_possible_date


GM_ENTRY = re.compile(r'<a\b[^>]*>([^<]+)</a>\s+g\s+[A-Z]{3}\s+(\d+)')
TAG = re.compile(rb'^\[(\w+) "([^\r\n]*)"\]\r?$', re.MULTILINE)
EVENT = b'\n[Event "'
BLANK_LINE = re.compile(rb'\r?\n(?:[ \t]*\r?\n)+')


def normalized_player(name):
    normalized = unicodedata.normalize("NFKD", html.unescape(name).casefold())
    letters = "".join(ch for ch in normalized if not unicodedata.combining(ch))
    return " ".join(re.findall(r"\w+", letters.replace("_", " ")))


def roster(path):
    entries = GM_ENTRY.findall(path.read_text(encoding="latin-1"))
    names = Counter(normalized_player(name) for name, _ in entries)
    if len(names) < 100:
        raise ValueError("could not identify the January 1997 FIDE grandmaster entries")
    return {name for name, count in names.items() if count == 1}


def records(source):
    partial = b"\n"
    while block := source.read(4 * 1024 * 1024):
        *whole, partial = (partial + block).split(EVENT)
        for record in whole:
            if record.strip():
                yield EVENT[1:] + record
    if partial.strip():
        yield EVENT[1:] + partial


def decode(raw):
    try:
        return raw.decode("utf-8")
    except UnicodeDecodeError:
        return raw.decode("latin-1")


def extract(args):
    names = roster(args.roster)
    counts = Counter()
    with (zipfile.ZipFile(args.archive) as archive, archive.open("all.pgn") as source,
          args.output.open("wb") as output, gzip.GzipFile(mode="wb", fileobj=output, mtime=0) as compressed):
        for record in records(source):
            counts["scanned"] += 1
            # Scan only the leading headers. Nearly all records fail the date filter.
            raw_headers = BLANK_LINE.split(record[:4096], maxsplit=1)[0]
            headers = dict(TAG.findall(raw_headers))
            raw_date = headers.get(b"Date", b"")
            if not b"1990" <= raw_date[:4] <= b"1997":
                continue
            last = latest_possible_date(decode(raw_date))
            if last is None or not args.since <= last <= args.as_of:
                continue
            counts["period"] += 1
            if not all(normalized_player(decode(headers.get(color, b""))) in names
                       for color in (b"White", b"Black")):
                continue
            counts["both_gm"] += 1
            if not all(headers.get(tag, b"").isdigit() for tag in (b"WhiteElo", b"BlackElo")):
                continue
            # Preserve the full line for leakage and duplicate checks. The
            # archive uses extra blank lines that a PGN reader treats as EOF.
            parts = BLANK_LINE.split(record.strip(), maxsplit=1)
            if len(parts) != 2:
                continue
            header, moves = parts
            moves = BLANK_LINE.sub(b"\n", moves)
            compressed.write(decode(header + b"\n\n" + moves).encode("utf-8") + b"\n\n")
            counts["exported"] += 1
    print(f"gm_roster={len(names)} " + " ".join(f"{key}={value}" for key, value in counts.items()))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    parser.add_argument("roster", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--since", type=date.fromisoformat, default=date(1990, 1, 1))
    parser.add_argument("--as-of", type=date.fromisoformat, default=LAST_PREMATCH_DAY)
    args = parser.parse_args()
    if not date(1990, 1, 1) <= args.since <= args.as_of <= LAST_PREMATCH_DAY:
        parser.error("the date range must fall between 1990-01-01 and 1997-05-02")
    extract(args)


if __name__ == "__main__":
    main()
