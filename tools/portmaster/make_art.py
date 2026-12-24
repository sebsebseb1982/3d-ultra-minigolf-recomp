#!/usr/bin/env python3
"""Generate original placeholder PNG artwork; no game assets are used."""

from __future__ import annotations

import argparse
import binascii
from pathlib import Path
import struct
import zlib


def chunk(kind: bytes, data: bytes) -> bytes:
    return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", binascii.crc32(kind + data) & 0xFFFFFFFF)


def write_png(path: Path, width: int, height: int) -> None:
    rows = []
    for y in range(height):
        row = bytearray([0])
        for x in range(width):
            green = 80 + (y * 70 // max(1, height - 1))
            red = 20 + (x * 25 // max(1, width - 1))
            blue = 35 + ((x + y) * 20 // max(1, width + height - 2))
            # Original generic golf motif: ball and flag.
            if (x - int(width * 0.68)) ** 2 + (y - int(height * 0.68)) ** 2 < max(4, width // 80) ** 2:
                red, green, blue = 235, 235, 225
            if abs(x - int(width * 0.30)) <= max(1, width // 200) and int(height * 0.20) < y < int(height * 0.68):
                red, green, blue = 230, 230, 230
            if int(width * 0.30) <= x < int(width * 0.43) and int(height * 0.20) <= y < int(height * 0.31):
                if x < int(width * 0.30) + (y - int(height * 0.20)) // 2:
                    red, green, blue = 190, 45, 45
            row.extend((red, green, blue))
        rows.append(bytes(row))
    header = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    payload = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", zlib.compress(b"".join(rows), 9)) + chunk(b"IEND", b"")
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(payload)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    write_png(args.output / "screenshot.png", 640, 480)
    write_png(args.output / "cover.png", 400, 300)


if __name__ == "__main__":
    main()
