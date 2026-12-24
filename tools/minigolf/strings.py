"""Extract ASCII and UTF-16LE strings with their original file offsets."""

from __future__ import annotations

import argparse
import json
from pathlib import Path
import re
import sys
from typing import Iterable, Iterator


def extract_strings(data: bytes, minimum: int = 4, utf16: bool = False) -> Iterator[dict[str, object]]:
    if minimum < 1:
        raise ValueError("minimum string length must be positive")
    if utf16:
        pattern = re.compile(rb"(?:[\x20-\x7e]\x00){" + str(minimum).encode() + rb",}")
        encoding = "utf-16le"
        kind = "utf16le"
    else:
        pattern = re.compile(rb"[\x20-\x7e]{" + str(minimum).encode() + rb",}")
        encoding = "ascii"
        kind = "ascii"
    for match in pattern.finditer(data):
        yield {
            "offset": match.start(),
            "kind": kind,
            "text": match.group().decode(encoding),
        }


def main(argv: Iterable[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("target", type=Path)
    parser.add_argument("--minimum", type=int, default=4)
    parser.add_argument("--utf16", action="store_true")
    parser.add_argument("--filter", help="Case-insensitive regular expression filter")
    parser.add_argument("--output", type=Path)
    parser.add_argument("--json", action="store_true")
    args = parser.parse_args(argv)
    try:
        data = args.target.read_bytes()
        pattern = re.compile(args.filter, re.IGNORECASE) if args.filter else None
        records = [
            record
            for record in extract_strings(data, args.minimum, args.utf16)
            if pattern is None or pattern.search(str(record["text"]))
        ]
    except (OSError, ValueError, re.error) as error:
        parser.exit(1, f"error: {error}\n")
    if args.json:
        output = json.dumps(records, indent=2, ensure_ascii=False) + "\n"
    else:
        output = "".join(
            f"0x{record['offset']:08x} {record['text']}\n" for record in records
        )
    if args.output:
        args.output.parent.mkdir(parents=True, exist_ok=True)
        args.output.write_text(output, encoding="utf-8", newline="\n")
    else:
        sys.stdout.write(output)
    print(f"Extracted {len(records)} strings", file=sys.stderr)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
