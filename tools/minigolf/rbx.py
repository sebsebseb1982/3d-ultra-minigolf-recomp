"""Safe reader/extractor for Sierra/Dynamix Really Basic arXives (RBX)."""

from __future__ import annotations

import argparse
from dataclasses import dataclass
import errno
import hashlib
import json
import os
from pathlib import Path
import secrets
import struct
from typing import BinaryIO, Iterable, Iterator

MAGIC = b"\x9e\x9a\xa9\x0b"
HEADER_SIZE = 8
DIRECTORY_ENTRY_SIZE = 16
FILENAME_SIZE = 12
CHUNK_SIZE = 1024 * 1024

# Real archives are far below these limits.  The limits prevent corrupt headers
# from turning into very large allocations; streaming verification is unaffected.
MAX_ENTRIES = 100_000
MAX_ALLOCATION_SIZE = 256 * 1024 * 1024
MAX_TEMP_ATTEMPTS = 100

_WINDOWS_FORBIDDEN_CHARACTERS = frozenset('<>:"/\\|?*')
_DOS_RESERVED_NAMES = frozenset(
    ["CON", "PRN", "AUX", "NUL", "CLOCK$", "CONIN$", "CONOUT$"]
    + [f"COM{number}" for number in range(1, 10)]
    + [f"LPT{number}" for number in range(1, 10)]
    + ["COM¹", "COM²", "COM³", "LPT¹", "LPT²", "LPT³"]
)


class RbxError(ValueError):
    """The RBX container is malformed or unsafe to extract."""


@dataclass(frozen=True)
class RbxEntry:
    name: str
    offset: int
    size: int
    data_offset: int
    # The exact 12-byte directory field, including its NUL padding.
    raw_name: bytes = b""

    @property
    def end_offset(self) -> int:
        """End of the complete payload record (size field plus data)."""
        return self.data_offset + self.size

    def as_dict(self) -> dict[str, object]:
        # Keep the established JSON schema; raw_name remains available to API users.
        return {
            "name": self.name,
            "offset": self.offset,
            "size": self.size,
            "data_offset": self.data_offset,
        }


def _decode_filename(raw: bytes) -> str:
    if len(raw) != FILENAME_SIZE:
        raise RbxError(f"Invalid RBX filename field length: {len(raw)}")

    name_bytes, nul, padding = raw.partition(b"\0")
    if nul and any(padding):
        raise RbxError(f"Non-zero padding in RBX filename: {raw!r}")
    if not name_bytes:
        raise RbxError("Empty filename in RBX directory")
    try:
        # CP1252 has a few undefined bytes; strict mode rejects them instead of
        # silently replacing them and potentially creating a different name.
        name = name_bytes.decode("cp1252", errors="strict")
    except UnicodeDecodeError as error:
        raise RbxError(f"Invalid CP1252 RBX filename: {name_bytes!r}") from error

    if (
        name in {".", ".."}
        or name.endswith((" ", "."))
        or any(character in _WINDOWS_FORBIDDEN_CHARACTERS for character in name)
        or any(ord(character) < 32 or ord(character) == 127 for character in name)
    ):
        raise RbxError(f"Unsafe RBX filename: {name!r}")

    # Windows treats these as devices even when an extension is present.  Spaces
    # before the extension and the superscript digits are significant here.
    dos_name = name.split(".", 1)[0].strip(" ").upper()
    if dos_name in _DOS_RESERVED_NAMES:
        raise RbxError(f"DOS-reserved RBX filename: {name!r}")
    return name


class RbxArchive:
    def __init__(self, path: Path, strict: bool = False):
        self.path = Path(path)
        self.strict = strict
        self._stream = self.path.open("rb")
        try:
            self._stream.seek(0, os.SEEK_END)
            self.file_size = self._stream.tell()
            self._stream.seek(0)
            header = self._read_exact(HEADER_SIZE, "header")
            if header[:4] != MAGIC:
                raise RbxError(f"Bad RBX magic in {self.path}: {header[:4].hex()}")
            count = struct.unpack_from("<I", header, 4)[0]
            if count > MAX_ENTRIES:
                raise RbxError(
                    f"Too many RBX entries: {count}; limit is {MAX_ENTRIES}"
                )

            # Python integers do not overflow, so all offset/end calculations below
            # remain valid even for malformed uint32 values near 2**32 - 1.
            directory_size = HEADER_SIZE + count * DIRECTORY_ENTRY_SIZE
            if directory_size > self.file_size:
                raise RbxError(
                    f"RBX directory is truncated: {count} entries require "
                    f"{directory_size} bytes, file has {self.file_size}"
                )
            directory = self._read_exact(count * DIRECTORY_ENTRY_SIZE, "directory")
            entries: list[RbxEntry] = []
            names: set[str] = set()
            offsets: dict[int, str] = {}
            for index in range(count):
                raw_name = directory[
                    index * DIRECTORY_ENTRY_SIZE : index * DIRECTORY_ENTRY_SIZE + FILENAME_SIZE
                ]
                name = _decode_filename(raw_name)
                folded = name.casefold()
                if folded in names:
                    raise RbxError(f"Duplicate RBX filename (case-insensitive): {name}")
                names.add(folded)
                offset = struct.unpack_from(
                    "<I", directory, index * DIRECTORY_ENTRY_SIZE + FILENAME_SIZE
                )[0]
                if offset < directory_size or offset + 4 > self.file_size:
                    raise RbxError(
                        f"Invalid offset 0x{offset:x} for {name}; "
                        f"directory ends at 0x{directory_size:x}, "
                        f"file size is 0x{self.file_size:x}"
                    )
                if offset in offsets:
                    raise RbxError(
                        f"Duplicate RBX offset 0x{offset:x} for "
                        f"{offsets[offset]} and {name}"
                    )
                offsets[offset] = name

                self._stream.seek(offset)
                size = struct.unpack("<I", self._read_exact(4, f"size of {name}"))[0]
                data_offset = offset + 4
                data_end = data_offset + size
                if data_end > self.file_size:
                    raise RbxError(
                        f"Entry {name} exceeds EOF: data ends at 0x{data_end:x}, "
                        f"file size is 0x{self.file_size:x}"
                    )
                entries.append(RbxEntry(name, offset, size, data_offset, raw_name))
            self.entries = tuple(entries)
            self._validate_layout(directory_size)
        except Exception:
            self._stream.close()
            raise

    def _validate_layout(self, directory_size: int) -> None:
        ordered = sorted(self.entries, key=lambda entry: entry.offset)
        previous: RbxEntry | None = None
        for entry in ordered:
            if previous is not None and entry.offset < previous.end_offset:
                raise RbxError(
                    f"RBX entries overlap: {previous.name} ends at "
                    f"0x{previous.end_offset:x}, {entry.name} starts at 0x{entry.offset:x}"
                )
            previous = entry

        if not self.strict:
            return

        expected_offset = directory_size
        for entry in ordered:
            if entry.offset > expected_offset:
                raise RbxError(
                    f"Non-contiguous RBX archive: gap of "
                    f"{entry.offset - expected_offset} bytes before {entry.name}"
                )
            if entry.offset < expected_offset:
                # The unconditional overlap check above normally catches this first.
                raise RbxError(f"Non-contiguous RBX archive at {entry.name}")
            expected_offset = entry.end_offset
        if expected_offset < self.file_size:
            raise RbxError(
                f"Non-contiguous RBX archive: {self.file_size - expected_offset} "
                "trailing bytes"
            )
        if expected_offset > self.file_size:
            raise RbxError("Non-contiguous RBX archive extends beyond EOF")

    def close(self) -> None:
        self._stream.close()

    def __enter__(self) -> "RbxArchive":
        return self

    def __exit__(self, *_: object) -> None:
        self.close()

    def _read_exact(self, size: int, description: str) -> bytes:
        if size < 0:
            raise RbxError(f"Invalid negative read size for RBX {description}: {size}")
        if size > MAX_ALLOCATION_SIZE:
            raise RbxError(
                f"Refusing to allocate {size} bytes for RBX {description}; "
                f"limit is {MAX_ALLOCATION_SIZE}"
            )
        data = self._stream.read(size)
        if len(data) != size:
            raise RbxError(f"Truncated RBX {description}: wanted {size}, got {len(data)}")
        return data

    def _validate_entry_bounds(self, entry: RbxEntry) -> None:
        if entry.data_offset < 0 or entry.size < 0:
            raise RbxError(f"Invalid negative bounds for RBX entry {entry.name}")
        if entry.data_offset + entry.size > self.file_size:
            raise RbxError(f"Entry {entry.name} exceeds EOF")

    def read_entry(self, entry: RbxEntry) -> bytes:
        """Read one entry into memory, subject to MAX_ALLOCATION_SIZE."""
        self._validate_entry_bounds(entry)
        self._stream.seek(entry.data_offset)
        return self._read_exact(entry.size, f"data of {entry.name}")

    def _iter_entry_chunks(self, entry: RbxEntry) -> Iterator[bytes]:
        self._validate_entry_bounds(entry)
        self._stream.seek(entry.data_offset)
        remaining = entry.size
        while remaining:
            chunk = self._stream.read(min(CHUNK_SIZE, remaining))
            if not chunk:
                raise RbxError(f"Unexpected EOF while reading {entry.name}")
            remaining -= len(chunk)
            yield chunk

    def _digest_entry(
        self, entry: RbxEntry, destination: BinaryIO | None = None
    ) -> str:
        digest = hashlib.sha256()
        for chunk in self._iter_entry_chunks(entry):
            if destination is not None:
                written = destination.write(chunk)
                if written is not None and written != len(chunk):
                    raise OSError(f"Short write while extracting {entry.name}")
            digest.update(chunk)
        return digest.hexdigest()

    def hash_entry(self, entry: RbxEntry) -> str:
        """Hash an entry using bounded memory, without creating a bytes buffer."""
        return self._digest_entry(entry)

    def copy_entry(self, entry: RbxEntry, destination: BinaryIO) -> str:
        return self._digest_entry(entry, destination)

    @staticmethod
    def _create_temporary(output: Path, name: str) -> tuple[Path, int]:
        flags = (
            os.O_WRONLY
            | os.O_CREAT
            | os.O_EXCL
            | getattr(os, "O_BINARY", 0)
            | getattr(os, "O_NOFOLLOW", 0)
        )
        last_collision: OSError | None = None
        for _ in range(MAX_TEMP_ATTEMPTS):
            temporary = output / (
                f".{name}.{os.getpid()}.{secrets.token_hex(8)}.tmp"
            )
            try:
                # O_EXCL refuses every existing directory entry, including a
                # symlink.  O_NOFOLLOW adds a second guard where supported.
                descriptor = os.open(temporary, flags, 0o600)
                return temporary, descriptor
            except OSError as error:
                if error.errno not in {errno.EEXIST, errno.ELOOP}:
                    raise
                last_collision = error
        raise RbxError(f"Could not create a unique temporary file for {name}") from last_collision

    def extract(self, output: Path, overwrite: bool = False) -> list[dict[str, object]]:
        output = Path(output)
        output.mkdir(parents=True, exist_ok=True)
        output_root = output.resolve(strict=True)

        # Preflight every destination so a late duplicate/existing file does not
        # leave a partially extracted archive.  lexists also detects broken links.
        destinations: list[Path] = []
        for entry in self.entries:
            destination = output_root / entry.name
            if destination.parent.resolve() != output_root:
                raise RbxError(f"Refusing to extract outside output directory: {entry.name}")
            if not overwrite and os.path.lexists(destination):
                raise FileExistsError(f"Refusing to overwrite {destination}")
            destinations.append(destination)

        manifest: list[dict[str, object]] = []
        for entry, destination in zip(self.entries, destinations):
            temporary, descriptor = self._create_temporary(output_root, entry.name)
            replaced = False
            try:
                stream = os.fdopen(descriptor, "wb")
                descriptor = -1  # The file object now owns the descriptor.
                with stream:
                    digest = self.copy_entry(entry, stream)
                    stream.flush()
                    os.fsync(stream.fileno())
                os.replace(temporary, destination)
                replaced = True
            finally:
                if descriptor >= 0:
                    os.close(descriptor)
                if not replaced:
                    try:
                        temporary.unlink()
                    except FileNotFoundError:
                        pass
            manifest.append({**entry.as_dict(), "sha256": digest})
        return manifest


def main(argv: Iterable[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    subparsers = parser.add_subparsers(dest="command", required=True)
    for command in ("list", "verify", "extract"):
        subparser = subparsers.add_parser(command)
        subparser.add_argument("archive", type=Path)
        if command == "extract":
            subparser.add_argument("output", type=Path)
            subparser.add_argument("--overwrite", action="store_true")
        subparser.add_argument(
            "--strict",
            action="store_true",
            help="Require contiguous payloads with no gaps or trailing data",
        )
        subparser.add_argument("--json", action="store_true", help="Emit JSON")
    args = parser.parse_args(argv)
    try:
        with RbxArchive(args.archive, strict=args.strict) as archive:
            if args.command == "extract":
                result: object = archive.extract(args.output, args.overwrite)
            elif args.command == "verify":
                result = [
                    {**entry.as_dict(), "sha256": archive.hash_entry(entry)}
                    for entry in archive.entries
                ]
            else:
                result = [entry.as_dict() for entry in archive.entries]
    except (OSError, RbxError) as error:
        parser.exit(1, f"error: {error}\n")
    if args.json:
        print(json.dumps(result, indent=2, ensure_ascii=False))
    elif args.command == "extract":
        print(f"Extracted {len(result)} files to {args.output}")  # type: ignore[arg-type]
    else:
        for entry in result:  # type: ignore[union-attr]
            suffix = f" {entry['sha256']}" if "sha256" in entry else ""
            print(f"{entry['name']:12} {entry['size']:10} 0x{entry['offset']:08x}{suffix}")
        print(f"{len(result)} entries; archive size {archive.file_size} bytes")  # type: ignore[arg-type]
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
