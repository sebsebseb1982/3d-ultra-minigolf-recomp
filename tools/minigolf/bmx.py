"""Bounded reader for the empirically identified BMX-like sprite directory.

There is no magic in this format.  A uint32 count is followed by 16-byte
entries containing an offset relative to the offset field itself, coordinates,
dimensions, an unknown uint16, and a compression uint16.  Only directory
metadata is parsed: sprite payloads and compression algorithms are not decoded.

All directory bounds are checked before allocating the entry list.  Duplicate
targets and targets exactly at EOF are valid; no ordering or payload-size
assumption is imposed.  Compression values, including unknown ones, are kept
as metadata rather than rejected or interpreted.
"""

from __future__ import annotations

import argparse
from dataclasses import dataclass
import json
import os
from pathlib import Path
import struct
from typing import BinaryIO, Iterable

COUNT_SIZE = 4
DIRECTORY_ENTRY_SIZE = 16
# The original code zero-extends x/y (xor + mov cx/ax), so keep them unsigned.
DIRECTORY_ENTRY = struct.Struct("<IHHHHHH")
MAX_ENTRIES = 100_000
DEFAULT_MAX_INPUT_SIZE = 256 * 1024 * 1024
OBSERVED_COMPRESSIONS = frozenset({0, 6, 13, 109})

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
            "decoding_implemented": False,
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
            + " preserved as metadata; no decoding attempted"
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


def _print_info(path: Path, parsed: BmxFile) -> None:
    print(f"Path: {path}")
    print("Format: BMX-like directory (empirical; no magic)")
    print(f"Entries: {parsed.count}")
    print(f"Data offset: 0x{parsed.data_offset:x}")
    print(f"File size: 0x{parsed.file_size:x}")
    print(f"Compression values: {list(parsed.compression_values)}")
    print(f"Duplicate target references: {parsed.duplicate_target_count}")
    print(f"Targets at EOF: {parsed.targets_at_eof}")
    print("Payload decoding: not implemented; compression is metadata only")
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
    args = parser.parse_args(argv)
    try:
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
