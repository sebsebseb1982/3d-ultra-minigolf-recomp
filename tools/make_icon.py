#!/usr/bin/env python3
"""Draw the icon of the port, a green golf ball; no game assets are used."""

from __future__ import annotations

import argparse
import binascii
import itertools
import math
from pathlib import Path
import struct
import zlib

ROOT = Path(__file__).resolve().parents[1]

# Width in pixels, then dimples along the edge of a face of the icosahedron
# that spreads them, their radius and their depth: small pictures get few.
SIZES = (
    (16, 2, 0.24, 0.50),
    (24, 3, 0.18, 0.65),
    (32, 3, 0.18, 0.60),
    (48, 4, 0.14, 0.55),
    (64, 4, 0.14, 0.55),
    (128, 5, 0.112, 0.50),
    (256, 5, 0.112, 0.50),
)
PNG_SIZE = 256  # Stored as a PNG file, as Windows does; the others as bitmaps.

# From the shade to the highlight.
RAMP = (
    (0.00, (6, 62, 28)),
    (0.30, (12, 104, 44)),
    (0.62, (34, 160, 62)),
    (0.88, (112, 214, 104)),
    (1.05, (186, 243, 160)),
    (1.45, (255, 255, 248)),
)

Vector = tuple[float, float, float]


def normalize(vector: Vector) -> Vector:
    length = math.sqrt(sum(value * value for value in vector))
    return tuple(value / length for value in vector)


LIGHT = normalize((-0.50, 0.62, 0.62))
HALFWAY = normalize((LIGHT[0], LIGHT[1], LIGHT[2] + 1))  # With the viewer.


def dimple_centers(frequency: int) -> list[Vector]:
    """Points of a geodesic sphere, turned so that no axis faces the viewer."""
    golden = (1 + math.sqrt(5)) / 2
    corners = []
    for one, two in itertools.product((-1, 1), (-golden, golden)):
        corners += [(0, one, two), (one, two, 0), (two, 0, one)]
    points = set()
    for face in itertools.combinations(corners, 3):
        if any(abs(math.dist(a, b) - 2) > 1e-6 for a, b in itertools.combinations(face, 2)):
            continue
        for i in range(frequency + 1):
            for j in range(frequency + 1 - i):
                weights = (i, j, frequency - i - j)
                point = normalize(tuple(
                    sum(weight * corner[axis] for weight, corner in zip(weights, face))
                    for axis in range(3)))
                points.add(tuple(round(value, 9) + 0.0 for value in point))
    turned = []
    for x, y, z in sorted(points):
        x, z = x * math.cos(0.35) + z * math.sin(0.35), z * math.cos(0.35) - x * math.sin(0.35)
        y, z = y * math.cos(0.25) - z * math.sin(0.25), z * math.cos(0.25) + y * math.sin(0.25)
        turned.append((x, y, z))
    return turned


def ramp_color(light: float) -> tuple[float, float, float]:
    for (low, first), (high, second) in itertools.pairwise(RAMP):
        if light <= high:
            part = max(0.0, (light - low) / (high - low))
            return tuple(a + (b - a) * part for a, b in zip(first, second))
    return RAMP[-1][1]


def shade(x: float, y: float, centers: list[Vector], radius: float, depth: float):
    z = math.sqrt(1 - x * x - y * y)
    normal = (x, y, z)
    for center in centers:
        offset = (center[0] - x, center[1] - y, center[2] - z)
        distance = math.sqrt(sum(value * value for value in offset)) / radius
        if distance < 1:
            # The side of a hollow leans towards its center.
            lean = depth * math.sin(math.pi * distance ** 1.5) / max(distance, 1e-6) / radius
            normal = normalize(tuple(a + b * lean for a, b in zip(normal, offset)))
            break
    diffuse = max(0.0, sum(a * b for a, b in zip(normal, LIGHT)))
    shine = max(0.0, sum(a * b for a, b in zip(normal, HALFWAY))) ** 28
    rim = min(1.0, 0.35 + z * 1.6)  # A dark edge, to stand out on any background.
    return ramp_color((0.14 + 0.86 * diffuse) * rim + 0.55 * shine)


def draw(size: int, frequency: int, radius: float, depth: float) -> list[tuple[int, ...]]:
    """RGBA pixels, from top to bottom."""
    samples = max(4, 96 // size)
    ball = size / 2 - max(0.25, size / 64)
    centers = [center for center in dimple_centers(frequency) if center[2] > -radius]
    pixels = []
    for row in range(size):
        middle = (size / 2 - row - 0.5) / ball
        # The only dimples that this row can show.
        near = [center for center in centers if abs(center[1] - middle) < radius + 1 / ball]
        for column in range(size):
            total = [0.0, 0.0, 0.0]
            covered = 0
            for sub_y, sub_x in itertools.product(range(samples), repeat=2):
                x = (column + (sub_x + 0.5) / samples - size / 2) / ball
                y = (size / 2 - row - (sub_y + 0.5) / samples) / ball
                if x * x + y * y < 1:
                    covered += 1
                    color = shade(x, y, near, radius, depth)
                    total = [a + b for a, b in zip(total, color)]
            alpha = round(255 * covered / samples ** 2)
            pixels.append((*(round(value / max(1, covered)) for value in total), alpha))
    return pixels


def make_png(size: int, pixels: list[tuple[int, ...]]) -> bytes:
    def chunk(kind: bytes, data: bytes) -> bytes:
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", binascii.crc32(kind + data))

    rows = b"".join(
        b"\0" + b"".join(map(bytes, pixels[row * size:(row + 1) * size])) for row in range(size))
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", size, size, 8, 6, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(rows, 9)) + chunk(b"IEND", b""))


def make_bitmap(size: int, pixels: list[tuple[int, ...]]) -> bytes:
    """A 32-bit bitmap from bottom to top, then its mask for old programs."""
    colors, mask = bytearray(), bytearray()
    for row in reversed(range(size)):
        line = pixels[row * size:(row + 1) * size]
        bits = 0
        for red, green, blue, alpha in line:
            colors += bytes((blue, green, red, alpha))
            bits = bits << 1 | (alpha < 128)
        stride = (size + 31) // 32 * 4
        mask += (bits << (stride * 8 - size)).to_bytes(stride, "big")
    header = struct.pack("<IiiHHIIiiII", 40, size, size * 2, 1, 32, 0, len(colors) + len(mask), 0, 0, 0, 0)
    return header + colors + mask


def make_icon() -> bytes:
    images = []
    for size, *dimples in SIZES:
        pixels = draw(size, *dimples)
        images.append(make_png(size, pixels) if size == PNG_SIZE else make_bitmap(size, pixels))
    entries = struct.pack("<HHH", 0, 1, len(images))
    offset = len(entries) + 16 * len(images)
    for (size, *_), image in zip(SIZES, images):
        entries += struct.pack("<BBBBHHII", size % 256, size % 256, 0, 0, 1, 32, len(image), offset)
        offset += len(image)
    return entries + b"".join(images)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path, nargs="?", default=ROOT / "src" / "platform" / "icon.ico")
    args = parser.parse_args()
    args.output.write_bytes(make_icon())


if __name__ == "__main__":
    main()
