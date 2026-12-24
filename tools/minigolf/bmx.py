"""Bounded reader and decoder for BMX-like sprite resources.

There is no magic in this format.  A uint32 count is followed by 16-byte
entries containing an offset relative to the offset field itself, coordinates,
dimensions, an unknown uint16, and a compression uint16.

The compression value is made of two parts, as tested by ``FUN_004098d0``.  If
its low nibble is 0xd the pixels are run-length encoded and the remaining bits
select an outer packing; otherwise the whole value selects that packing.  Zero
means "not packed" and 6 means LZO1X behind two uint32 sizes:

    0 raw    6 LZO1X(raw)    13 RLE    109 LZO1X(RLE)

Pixels are palette indices and index 0 is transparent.  Some resources hold
depth maps instead: one uint16 per *opaque* pixel of the sprite with the same
index in a companion resource.  Nothing in the entry itself tells them apart.

All directory bounds are checked before allocating the entry list.  Duplicate
targets and targets exactly at EOF are valid; no ordering or payload-size
assumption is imposed.  Compression values, including unknown ones, are kept
as metadata rather than rejected or interpreted.
"""

from __future__ import annotations

import argparse
from concurrent.futures import ProcessPoolExecutor
from dataclasses import dataclass
import json
import os
from pathlib import Path
import struct
from typing import BinaryIO, Iterable, Mapping
import zlib

from .lzo import LzoError, decompress_lzo1x
from .palette import course_palette, load_exe_palette
from .rbx import RbxArchive

COUNT_SIZE = 4
DIRECTORY_ENTRY_SIZE = 16
# The original code zero-extends x/y (xor + mov cx/ax), so keep them unsigned.
DIRECTORY_ENTRY = struct.Struct("<IHHHHHH")
MAX_ENTRIES = 100_000
DEFAULT_MAX_INPUT_SIZE = 256 * 1024 * 1024
OBSERVED_COMPRESSIONS = frozenset({0, 6, 13, 109})
PACKED_HEADER = struct.Struct("<II")
RLE_NIBBLE = 0xD
PACKING_NONE = 0
PACKING_LZO1X = 6
# Largest observed payload: a 640x480 depth map, two bytes per pixel.
MAX_UNPACKED_SIZE = 16 * 1024 * 1024

assert DIRECTORY_ENTRY.size == DIRECTORY_ENTRY_SIZE


class BmxError(ValueError):
    """A BMX-like directory is malformed or exceeds a safety limit."""


@dataclass(frozen=True)
class BmxEntry:
    index: int
    offset_field_offset: int
    relative_offset: int
    target_offset: int
    x: int
    y: int
    width: int
    height: int
    unknown: int
    compression: int

    @property
    def is_empty(self) -> bool:
        """Empty sprites have no payload: their target is the next sprite's."""
        return self.width == 0 or self.height == 0

    @property
    def is_rle(self) -> bool:
        return self.compression & 0xF == RLE_NIBBLE

    @property
    def packing(self) -> int:
        return self.compression >> 4 if self.is_rle else self.compression

    def as_dict(self) -> dict[str, object]:
        return {
            "index": self.index,
            "offset_field_offset": self.offset_field_offset,
            "relative_offset": self.relative_offset,
            "target_offset": self.target_offset,
            "x": self.x,
            "y": self.y,
            "width": self.width,
            "height": self.height,
            "unknown": self.unknown,
            "compression": self.compression,
        }


@dataclass(frozen=True)
class BmxFile:
    entries: tuple[BmxEntry, ...]
    data_offset: int
    file_size: int
    warnings: tuple[str, ...]

    @property
    def count(self) -> int:
        return len(self.entries)

    @property
    def compression_values(self) -> tuple[int, ...]:
        return tuple(sorted({entry.compression for entry in self.entries}))

    @property
    def duplicate_target_count(self) -> int:
        """Number of references beyond the first for each duplicated target."""
        targets = [entry.target_offset for entry in self.entries]
        return len(targets) - len(set(targets))

    @property
    def targets_at_eof(self) -> int:
        """Targets equal to EOF, accepted for empty sprites without decoding."""
        return sum(entry.target_offset == self.file_size for entry in self.entries)

    def compression_counts(self) -> dict[int, int]:
        counts: dict[int, int] = {}
        for entry in self.entries:
            counts[entry.compression] = counts.get(entry.compression, 0) + 1
        return dict(sorted(counts.items()))

    def as_dict(self, *, include_entries: bool = True) -> dict[str, object]:
        result: dict[str, object] = {
            "format": "BMX-like directory",
            "count": self.count,
            "data_offset": self.data_offset,
            "file_size": self.file_size,
            "compression_values": list(self.compression_values),
            "compression_counts": {
                str(key): value for key, value in self.compression_counts().items()
            },
            "duplicate_target_count": self.duplicate_target_count,
            "targets_at_eof": self.targets_at_eof,
            "observed_compressions": sorted(OBSERVED_COMPRESSIONS),
            "decoding_implemented": set(self.compression_values)
            <= OBSERVED_COMPRESSIONS,
            "warnings": list(self.warnings),
        }
        if include_entries:
            result["entries"] = [entry.as_dict() for entry in self.entries]
        return result


def _validate_limit(value: int, name: str) -> None:
    if not isinstance(value, int) or isinstance(value, bool) or value < 0:
        raise ValueError(f"{name} must be a non-negative integer")


def _directory_offset(count: int, file_size: int, max_entries: int) -> int:
    if count > max_entries:
        raise BmxError(f"Too many BMX entries: {count}; limit is {max_entries}")
    data_offset = COUNT_SIZE + count * DIRECTORY_ENTRY_SIZE
    if data_offset > file_size:
        raise BmxError(
            f"Truncated BMX directory: {count} entries require "
            f"{data_offset} bytes, input has {file_size}"
        )
    return data_offset


def _validate_target(
    index: int,
    field_offset: int,
    relative_offset: int,
    data_offset: int,
    file_size: int,
) -> int:
    # Python integers prevent the uint32 addition from wrapping around.
    target_offset = field_offset + relative_offset
    if target_offset < data_offset:
        raise BmxError(
            f"Invalid target 0x{target_offset:x} for BMX entry {index}: "
            f"it precedes data offset 0x{data_offset:x}"
        )
    if target_offset > file_size:
        raise BmxError(
            f"Invalid target 0x{target_offset:x} for BMX entry {index}: "
            f"it exceeds EOF 0x{file_size:x}"
        )
    return target_offset


def _make_entry(
    index: int, field_offset: int, values: tuple[int, ...]
) -> BmxEntry:
    relative_offset, x, y, width, height, unknown, compression = values
    return BmxEntry(
        index=index,
        offset_field_offset=field_offset,
        relative_offset=relative_offset,
        target_offset=field_offset + relative_offset,
        x=x,
        y=y,
        width=width,
        height=height,
        unknown=unknown,
        compression=compression,
    )


def _build_file(
    entries: list[BmxEntry], data_offset: int, file_size: int
) -> BmxFile:
    warnings: list[str] = []
    unknown_compressions = sorted(
        {entry.compression for entry in entries} - OBSERVED_COMPRESSIONS
    )
    if unknown_compressions:
        warnings.append(
            "Unknown compression value(s) "
            + ", ".join(str(value) for value in unknown_compressions)
            + " preserved as metadata; these sprites cannot be decoded"
        )
    if not entries:
        warnings.append(
            "Empty BMX-like directory is structurally valid but not specific "
            "enough for resource classification"
        )
    return BmxFile(
        entries=tuple(entries),
        data_offset=data_offset,
        file_size=file_size,
        warnings=tuple(warnings),
    )


def _read_exact(stream: BinaryIO, size: int, description: str) -> bytes:
    data = stream.read(size)
    if len(data) != size:
        raise BmxError(
            f"Truncated BMX {description}: wanted {size}, got {len(data)}"
        )
    return data


def parse_bmx(
    data: bytes | bytearray | memoryview,
    *,
    max_input_size: int = DEFAULT_MAX_INPUT_SIZE,
    max_entries: int = MAX_ENTRIES,
) -> BmxFile:
    """Parse a bounded in-memory BMX-like directory without reading payloads.

    The first pass validates every target before the second pass allocates any
    ``BmxEntry`` objects.  Python integer arithmetic prevents uint32 offset
    addition from wrapping around and accidentally accepting an invalid target.
    """
    _validate_limit(max_input_size, "max_input_size")
    _validate_limit(max_entries, "max_entries")
    file_size = len(data)
    if file_size > max_input_size:
        raise BmxError(
            f"BMX input has {file_size} bytes; limit is {max_input_size} bytes"
        )
    if file_size < COUNT_SIZE:
        raise BmxError(
            f"Truncated BMX count: expected 4 bytes, got {file_size}"
        )

    count = struct.unpack_from("<I", data, 0)[0]
    data_offset = _directory_offset(count, file_size, max_entries)

    # Validate all targets before allocating the entry list or any payload buffer.
    for index in range(count):
        field_offset = COUNT_SIZE + index * DIRECTORY_ENTRY_SIZE
        relative_offset = struct.unpack_from("<I", data, field_offset)[0]
        _validate_target(
            index, field_offset, relative_offset, data_offset, file_size
        )

    entries: list[BmxEntry] = []
    for index in range(count):
        field_offset = COUNT_SIZE + index * DIRECTORY_ENTRY_SIZE
        values = DIRECTORY_ENTRY.unpack_from(data, field_offset)
        entries.append(_make_entry(index, field_offset, values))
    return _build_file(entries, data_offset, file_size)


def read_bmx(
    path: Path,
    *,
    max_input_size: int = DEFAULT_MAX_INPUT_SIZE,
    max_entries: int = MAX_ENTRIES,
) -> BmxFile:
    """Stream only the count and directory fields, never the sprite payloads.

    Count and directory bounds are checked before directory reads.  Every target
    is then validated using 4-byte reads before the entry list is allocated;
    the second pass reads only 16 bytes per entry.  File size changes are
    rejected rather than silently parsing a growing or shrinking input.
    """
    _validate_limit(max_input_size, "max_input_size")
    _validate_limit(max_entries, "max_entries")
    path = Path(path)
    with path.open("rb") as stream:
        file_size = os.fstat(stream.fileno()).st_size
        if file_size > max_input_size:
            raise BmxError(
                f"BMX input {path} exceeds the {max_input_size}-byte limit"
            )
        count = struct.unpack(
            "<I", _read_exact(stream, COUNT_SIZE, "count")
        )[0]
        data_offset = _directory_offset(count, file_size, max_entries)

        for index in range(count):
            field_offset = COUNT_SIZE + index * DIRECTORY_ENTRY_SIZE
            stream.seek(field_offset)
            relative_offset = struct.unpack(
                "<I",
                _read_exact(stream, 4, f"offset of entry {index}"),
            )[0]
            _validate_target(
                index, field_offset, relative_offset, data_offset, file_size
            )

        entries: list[BmxEntry] = []
        for index in range(count):
            field_offset = COUNT_SIZE + index * DIRECTORY_ENTRY_SIZE
            stream.seek(field_offset)
            values = DIRECTORY_ENTRY.unpack(
                _read_exact(stream, DIRECTORY_ENTRY_SIZE, f"entry {index}")
            )
            # Revalidate in case a concurrently modified file changed a field.
            _validate_target(
                index,
                field_offset,
                values[0],
                data_offset,
                file_size,
            )
            entries.append(_make_entry(index, field_offset, values))
        if os.fstat(stream.fileno()).st_size != file_size:
            raise BmxError(f"BMX input {path} changed size while being read")
    return _build_file(entries, data_offset, file_size)


def _unpack(data: bytes, entry: BmxEntry, raw_size: int | None) -> bytes:
    """Remove the outer packing.  ``raw_size`` bounds unpacked, non-RLE data."""
    start = entry.target_offset
    if entry.packing == PACKING_NONE:
        if raw_size is None:
            return data[start:]
        if start + raw_size > len(data):
            raise BmxError(f"Truncated payload for BMX entry {entry.index}")
        return data[start : start + raw_size]
    if entry.packing != PACKING_LZO1X:
        raise BmxError(
            f"Unsupported compression {entry.compression} for BMX entry {entry.index}"
        )
    if start + PACKED_HEADER.size > len(data):
        raise BmxError(f"Truncated packed header for BMX entry {entry.index}")
    packed_size, unpacked_size = PACKED_HEADER.unpack_from(data, start)
    start += PACKED_HEADER.size
    if start + packed_size > len(data):
        raise BmxError(f"Truncated packed payload for BMX entry {entry.index}")
    if unpacked_size > MAX_UNPACKED_SIZE:
        raise BmxError(
            f"BMX entry {entry.index} declares {unpacked_size} unpacked bytes; "
            f"limit is {MAX_UNPACKED_SIZE}"
        )
    try:
        return decompress_lzo1x(data[start : start + packed_size], unpacked_size)
    except LzoError as error:
        raise BmxError(f"BMX entry {entry.index}: {error}") from error


def _decode_rle(data: bytes, width: int, height: int) -> tuple[bytes, int]:
    """Decode rows of runs, returning the pixels and the bytes consumed.

    A control byte holds a 7-bit length; bit 7 selects a repeated byte rather
    than literals, and a zero length ends the row.  Rows may stop early, the
    remaining pixels being transparent.
    """
    pixels = bytearray(width * height)
    position = 0
    for row in range(height):
        column = row * width
        row_end = column + width
        while True:
            if position >= len(data):
                raise BmxError("Truncated RLE row")
            control = data[position]
            position += 1
            length = control & 0x7F
            if length == 0:
                break
            if column + length > row_end:
                raise BmxError("RLE row exceeds the sprite width")
            size = 1 if control & 0x80 else length
            chunk = data[position : position + size]
            if len(chunk) != size:
                raise BmxError("Truncated RLE run")
            pixels[column : column + length] = (
                chunk * length if control & 0x80 else chunk
            )
            position += size
            column += length
    return bytes(pixels), position


def decode_image(data: bytes, entry: BmxEntry) -> bytes:
    """Return ``width * height`` palette indices; index 0 is transparent."""
    if entry.is_empty:
        return b""
    expected = entry.width * entry.height
    if expected > MAX_UNPACKED_SIZE:
        raise BmxError(f"BMX entry {entry.index} is too large")
    if not entry.is_rle:
        pixels = _unpack(data, entry, expected)
        if len(pixels) != expected:
            raise BmxError(
                f"BMX entry {entry.index} holds {len(pixels)} bytes instead of "
                f"{expected}; it may be a depth map"
            )
        return pixels
    runs = _unpack(data, entry, None)
    pixels, consumed = _decode_rle(runs, entry.width, entry.height)
    if entry.packing != PACKING_NONE and consumed != len(runs):
        raise BmxError(
            f"BMX entry {entry.index} has {len(runs) - consumed} byte(s) after its rows"
        )
    return pixels


def decode_depth(data: bytes, entry: BmxEntry, opaque_count: int) -> tuple[int, ...]:
    """Return one depth per opaque pixel of the companion sprite, in row order.

    The engine never reads the depth entry's own dimensions; ``opaque_count``
    comes from the companion image.
    """
    if entry.is_rle:
        raise BmxError(f"BMX entry {entry.index} is an RLE image, not a depth map")
    if not 0 <= 2 * opaque_count <= MAX_UNPACKED_SIZE:
        raise BmxError(f"Invalid opaque pixel count {opaque_count}")
    if opaque_count == 0 and entry.is_empty:
        return ()
    values = _unpack(data, entry, 2 * opaque_count)
    if len(values) != 2 * opaque_count:
        raise BmxError(
            f"Depth entry {entry.index} holds {len(values)} bytes; its companion "
            f"has {opaque_count} opaque pixels"
        )
    return struct.unpack(f"<{opaque_count}H", values)


def _payload_size(data: bytes, parsed: BmxFile, entry: BmxEntry) -> int:
    """Unpacked size of a non-RLE entry, without unpacking it."""
    if entry.is_empty:
        return 0
    if entry.packing != PACKING_LZO1X:
        # Raw payloads have no size field; they extend to the next target.
        following = (
            other.target_offset
            for other in parsed.entries
            if other.target_offset > entry.target_offset
        )
        return min(following, default=len(data)) - entry.target_offset
    if entry.target_offset + PACKED_HEADER.size > len(data):
        raise BmxError(f"Truncated packed header for BMX entry {entry.index}")
    return PACKED_HEADER.unpack_from(data, entry.target_offset)[1]


def holds_depth(data: bytes, parsed: BmxFile) -> bool:
    """Whether any entry cannot be an image because of its unpacked size.

    Full-screen depth maps are stored with a doubled width and therefore are
    not detected; only a caller knowing their role can tell.
    """
    return any(
        not entry.is_rle
        and _payload_size(data, parsed, entry) != entry.width * entry.height
        for entry in parsed.entries
    )


@dataclass
class VerifyReport:
    """Totals comparable with the output of ``minigolf-data bmx-verify``."""

    resources: int = 0
    images: int = 0
    empty: int = 0
    depth_maps: int = 0
    crc32: int = 0

    def summary(self, name: str) -> str:
        return (
            f"{name}: {self.resources} resources, {self.images} images, "
            f"{self.empty} empty, {self.depth_maps} depth maps, crc32 {self.crc32:08x}"
        )


def verify_resources(resources: Mapping[str, bytes]) -> VerifyReport:
    """Decode every entry of an archive's BMX resources, pairing depth maps."""
    report = VerifyReport()
    parsed = {name: parse_bmx(data) for name, data in resources.items()}
    opaque: dict[str, list[int]] = {}
    for name, sprites in parsed.items():
        report.resources += 1
        if holds_depth(resources[name], sprites):
            continue
        counts = opaque[name] = []
        for entry in sprites.entries:
            pixels = decode_image(resources[name], entry)
            report.empty += entry.is_empty
            report.images += not entry.is_empty
            report.crc32 = zlib.crc32(pixels, report.crc32)
            counts.append(len(pixels) - pixels.count(0))
    for name, sprites in parsed.items():
        if name in opaque:
            continue
        data = resources[name]
        sizes = [_payload_size(data, sprites, entry) for entry in sprites.entries]
        companion = next(
            (counts for counts in opaque.values() if [2 * n for n in counts] == sizes),
            None,
        )
        if companion is None:
            raise BmxError(f"No image resource matches the depth maps of {name}")
        for entry, count in zip(sprites.entries, companion):
            values = decode_depth(data, entry, count)
            report.depth_maps += 1
            report.crc32 = zlib.crc32(
                struct.pack(f"<{len(values)}H", *values), report.crc32
            )
    return report


def encode_png(width: int, height: int, pixels: bytes, palette: bytes) -> bytes:
    """Encode palette indices as an indexed PNG with index 0 transparent."""
    if len(pixels) != width * height or len(palette) != 768 or not pixels:
        raise ValueError("Pixel or palette data does not match the image")

    def chunk(kind: bytes, body: bytes) -> bytes:
        checksum = zlib.crc32(kind + body)
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", checksum)

    rows = b"".join(
        b"\0" + pixels[row * width : (row + 1) * width] for row in range(height)
    )
    return (
        b"\x89PNG\r\n\x1a\n"
        + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 3, 0, 0, 0))
        + chunk(b"PLTE", palette)
        + chunk(b"tRNS", b"\0")
        + chunk(b"IDAT", zlib.compress(rows))
        + chunk(b"IEND", b"")
    )


def _read_input(
    path: Path, resource: str | None, max_input_size: int
) -> tuple[bytes, bytes | None]:
    """Return the BMX data and, for an archive, its RMP resource if any."""
    if resource is None:
        if path.stat().st_size > max_input_size:
            raise BmxError(f"BMX input {path} exceeds the {max_input_size}-byte limit")
        return path.read_bytes(), None
    data = rmp = None
    with RbxArchive(path) as archive:
        for entry in archive.entries:
            if entry.name.upper() == resource.upper():
                data = archive.read_entry(entry)
            elif entry.name.upper().endswith(".RMP"):
                rmp = archive.read_entry(entry)
    if data is None:
        raise BmxError(f"No resource {resource!r} in {path}")
    return data, rmp


def export_png(data: bytes, palette: bytes, output: Path, stem: str) -> int:
    """Write each non-empty sprite to a new PNG, never replacing a file."""
    parsed = parse_bmx(data)
    images = [
        (entry, decode_image(data, entry))
        for entry in parsed.entries
        if not entry.is_empty
    ]
    output.mkdir(parents=True, exist_ok=True)
    for entry, pixels in images:
        with (output / f"{stem}-{entry.index:03d}.png").open("xb") as stream:
            stream.write(encode_png(entry.width, entry.height, pixels, palette))
    return len(images)


def _verify_archive(path: Path) -> VerifyReport:
    from .resources import classify_resource

    resources = {}
    with RbxArchive(path) as archive:
        for entry in archive.entries:
            data = archive.read_entry(entry)
            if classify_resource(entry.name, data).kind == "BMX-like":
                resources[entry.name] = data
    return verify_resources(resources)


def _print_info(path: Path, parsed: BmxFile) -> None:
    print(f"Path: {path}")
    print("Format: BMX-like directory (empirical; no magic)")
    print(f"Entries: {parsed.count}")
    print(f"Data offset: 0x{parsed.data_offset:x}")
    print(f"File size: 0x{parsed.file_size:x}")
    print(f"Compression values: {list(parsed.compression_values)}")
    print(f"Duplicate target references: {parsed.duplicate_target_count}")
    print(f"Targets at EOF: {parsed.targets_at_eof}")
    print("Payloads: not decoded by this command; use 'export' or 'verify'")
    for entry in parsed.entries:
        print(
            f"  [{entry.index}] field=0x{entry.offset_field_offset:x} "
            f"relative=0x{entry.relative_offset:x} "
            f"target=0x{entry.target_offset:x} x={entry.x} y={entry.y} "
            f"width={entry.width} height={entry.height} "
            f"unknown={entry.unknown} compression={entry.compression}"
        )
    if parsed.warnings:
        print("Warnings:")
        for warning in parsed.warnings:
            print(f"  - {warning}")
    else:
        print("Warnings: none")


def _nonnegative_integer(value: str) -> int:
    try:
        parsed = int(value)
    except ValueError as error:
        raise argparse.ArgumentTypeError("expected a non-negative integer") from error
    if parsed < 0:
        raise argparse.ArgumentTypeError("expected a non-negative integer")
    return parsed


def main(argv: Iterable[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    subparsers = parser.add_subparsers(dest="command", required=True)
    for command in ("info", "json"):
        subparser = subparsers.add_parser(
            command,
            help="Show directory metadata" if command == "info" else "Emit JSON metadata",
        )
        subparser.add_argument("input", type=Path)
        subparser.add_argument(
            "--max-input-size",
            type=_nonnegative_integer,
            default=DEFAULT_MAX_INPUT_SIZE,
            metavar="BYTES",
        )
        subparser.add_argument(
            "--max-entries",
            type=_nonnegative_integer,
            default=MAX_ENTRIES,
            metavar="COUNT",
        )
        if command == "info":
            subparser.add_argument(
                "--json",
                dest="json_output",
                action="store_true",
                help="Emit JSON instead of human-readable info",
            )
    export = subparsers.add_parser(
        "export", help="Write sprites as indexed PNG files, never overwriting"
    )
    export.add_argument("input", type=Path, help="BMX file, or RBX with --resource")
    export.add_argument("output", type=Path)
    export.add_argument("--resource", help="Resource name when the input is an RBX")
    export.add_argument(
        "--exe", type=Path, required=True, help="MINIGOLF.exe holding the palettes"
    )
    export.add_argument("--palette", default="MINIGOLF", help="PALETTE resource name")
    export.add_argument(
        "--rmp",
        type=Path,
        help="RMP file with the course colors (default: the RMP of the RBX, if any)",
    )
    export.add_argument(
        "--max-input-size",
        type=_nonnegative_integer,
        default=DEFAULT_MAX_INPUT_SIZE,
        metavar="BYTES",
    )
    verify = subparsers.add_parser(
        "verify", help="Decode every sprite and depth map of RBX archives"
    )
    verify.add_argument("archives", type=Path, nargs="+")
    verify.add_argument("--jobs", type=int, default=min(6, os.cpu_count() or 1))
    args = parser.parse_args(argv)
    try:
        if args.command == "export":
            data, rmp = _read_input(args.input, args.resource, args.max_input_size)
            stem = Path(args.resource or args.input.name).name
            palette = load_exe_palette(args.exe, args.palette)
            if args.rmp is not None:
                rmp = args.rmp.read_bytes()
            if rmp is not None:
                palette = course_palette(palette, rmp)
            count = export_png(data, palette, args.output, stem)
            print(f"Exported {count} sprite(s) to {args.output}")
            return 0
        if args.command == "verify":
            jobs = max(1, min(args.jobs, len(args.archives)))
            with ProcessPoolExecutor(jobs) as executor:
                for path, report in zip(
                    args.archives, executor.map(_verify_archive, args.archives)
                ):
                    print(report.summary(path.name), flush=True)
            return 0
        parsed = read_bmx(
            args.input,
            max_input_size=args.max_input_size,
            max_entries=args.max_entries,
        )
    except (OSError, ValueError) as error:
        parser.exit(1, f"error: {error}\n")

    if args.command == "json" or getattr(args, "json_output", False):
        print(
            json.dumps(
                {"path": str(args.input), **parsed.as_dict()},
                indent=2,
                ensure_ascii=False,
            )
        )
    else:
        _print_info(args.input, parsed)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
