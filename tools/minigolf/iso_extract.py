"""Atomically extract the MINIGOLF directory from an ISO9660 image."""

from __future__ import annotations

import argparse
from datetime import datetime, timezone
import errno
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import re
import shutil
import sys
import tempfile
from typing import BinaryIO, Iterable

from .inventory import sha256_file

CHUNK_SIZE = 1024 * 1024
DEFAULT_MAX_BYTES = 2 * 1024 * 1024 * 1024
MANIFEST_FILENAME = "EXTRACTION-MANIFEST.json"
MAX_FILES = 100000


class IsoExtractError(ValueError):
    pass


def normalize_stored_path(path: str, namespace: str = "iso_path") -> str:
    raw = path.replace("\\", "/")
    if "//" in raw:
        raise IsoExtractError(f"Unsafe ISO path: {path!r}")
    # ISO9660 versions are metadata; in Joliet, a semicolon suffix is part of
    # the actual filename and must not be discarded.
    if namespace == "iso_path":
        raw = re.sub(r";\d+$", "", raw)
    normalized = raw.lstrip("/")
    parts = PurePosixPath(normalized).parts
    if not normalized or any(part in {"", ".", ".."} for part in parts):
        raise IsoExtractError(f"Unsafe ISO path: {path!r}")
    if any(":" in part or any(ord(character) < 32 for character in part) for part in parts):
        raise IsoExtractError(f"Unsafe ISO path: {path!r}")
    return "/".join(parts)


def safe_relative(
    path: str, root: str, preserve_root: bool, namespace: str = "iso_path"
) -> Path:
    normalized = normalize_stored_path(path, namespace)
    root = normalize_stored_path(root, namespace)
    if normalized == root:
        raise IsoExtractError(f"ISO entry is a directory, not a file: {path}")
    prefix = root + "/"
    if not normalized.startswith(prefix):
        raise IsoExtractError(f"ISO entry is outside {root}: {path}")
    relative = normalized if preserve_root else normalized[len(prefix) :]
    result = Path(*PurePosixPath(relative).parts)
    if result.is_absolute() or ".." in result.parts:
        raise IsoExtractError(f"Unsafe extraction path: {path}")
    return result


def _path_key(path: Path) -> str:
    """Use a case-insensitive key so collisions are safe on every OS."""
    return path.as_posix().casefold()


def _parent_keys(path: Path) -> list[str]:
    parts = path.as_posix().split("/")
    return ["/".join(parts[:index]).casefold() for index in range(1, len(parts))]


def _output_exists_error(path: Path) -> FileExistsError:
    return FileExistsError(
        f"Output already exists or is a link; choose a new directory: {path}"
    )


def _publish_no_replace(source: Path, destination: Path) -> None:
    """Atomically publish *source* without ever replacing *destination*."""
    if os.path.lexists(destination):
        raise _output_exists_error(destination)

    if os.name == "nt":
        # Windows rename fails when the destination exists, unlike POSIX
        # rename(2), and therefore provides the required no-replace operation.
        try:
            os.rename(source, destination)
        except OSError as error:
            if isinstance(error, FileExistsError) or error.errno in {
                errno.EEXIST,
                errno.ENOTEMPTY,
            }:
                raise _output_exists_error(destination) from error
            raise
        return

    # POSIX rename(2) replaces an existing destination. Use the native
    # no-replace variants where available rather than weakening that guarantee
    # with a check followed by a replacing rename.
    import ctypes

    libc = ctypes.CDLL(None, use_errno=True)
    if sys.platform.startswith("linux"):
        try:
            rename_noreplace = libc.renameat2
        except AttributeError as error:
            raise IsoExtractError(
                "Atomic no-replace publication requires Linux renameat2"
            ) from error
        rename_noreplace.argtypes = [
            ctypes.c_int,
            ctypes.c_char_p,
            ctypes.c_int,
            ctypes.c_char_p,
            ctypes.c_uint,
        ]
        rename_noreplace.restype = ctypes.c_int
        result = rename_noreplace(
            -100,  # AT_FDCWD
            os.fsencode(source),
            -100,
            os.fsencode(destination),
            1,  # RENAME_NOREPLACE
        )
    elif sys.platform == "darwin":
        try:
            rename_noreplace = libc.renamex_np
        except AttributeError as error:
            raise IsoExtractError(
                "Atomic no-replace publication requires macOS renamex_np"
            ) from error
        rename_noreplace.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_uint]
        rename_noreplace.restype = ctypes.c_int
        result = rename_noreplace(
            os.fsencode(source), os.fsencode(destination), 0x4  # RENAME_EXCL
        )
    else:
        raise IsoExtractError(
            f"Atomic no-replace publication is not supported on {sys.platform}"
        )

    if result != 0:
        error_number = ctypes.get_errno()
        if error_number in {errno.EEXIST, errno.ENOTEMPTY}:
            raise _output_exists_error(destination)
        raise OSError(error_number, os.strerror(error_number), str(destination))


def _namespace(iso: object) -> str:
    return "joliet_path" if iso.has_joliet() else "iso_path"  # type: ignore[attr-defined]


def _copy_stream(source: BinaryIO, destination: BinaryIO, expected_size: int) -> str:
    digest = hashlib.sha256()
    remaining = expected_size
    while remaining:
        chunk = source.read(min(CHUNK_SIZE, remaining))
        if not chunk:
            raise IsoExtractError("Unexpected EOF inside ISO file")
        destination.write(chunk)
        digest.update(chunk)
        remaining -= len(chunk)
    if source.read(1):
        raise IsoExtractError("ISO file is longer than its directory record")
    return digest.hexdigest()


def extract_minigolf(
    iso_path: Path,
    output: Path,
    root: str = "MINIGOLF",
    preserve_root: bool = False,
    max_bytes: int = DEFAULT_MAX_BYTES,
) -> dict[str, object]:
    # Check the spelling supplied by the caller before resolving anything.
    # In particular, Path.exists() follows a broken final symlink and returns
    # False, while lexists() still reports the link itself.
    output_original = output
    if os.path.lexists(output_original):
        raise _output_exists_error(output_original)
    # Keep the final component unresolved: resolving it here could turn a
    # newly-created symlink into permission to publish at its target.
    # Path.absolute() also avoids lexically collapsing '..' across an
    # intermediate symlink.
    output = output_original.absolute()
    if os.path.lexists(output):
        raise _output_exists_error(output_original)

    try:
        import pycdlib
    except ImportError as error:
        raise RuntimeError("pycdlib is required; install tools/requirements-analysis.txt") from error
    iso_path = iso_path.resolve()
    output.parent.mkdir(parents=True, exist_ok=True)
    source_hash_before = sha256_file(iso_path)
    iso = pycdlib.PyCdlib()
    temporary: Path | None = None
    try:
        iso.open(str(iso_path))
        namespace = _namespace(iso)
        root_normalized = normalize_stored_path(root, namespace)
        selected: list[tuple[str, str, object, Path]] = []
        total_size = 0
        manifest_key = _path_key(Path(MANIFEST_FILENAME))
        # The manifest is an occupied destination too. Keep track of file and
        # directory prefixes so all collisions are found before writing files.
        destinations: dict[str, str] = {manifest_key: MANIFEST_FILENAME}
        directories: set[str] = set()
        for directory, _dirnames, filenames in iso.walk(**{namespace: "/"}):
            for filename in filenames:
                stored = str(PurePosixPath(directory) / filename).lstrip("/")
                normalized = normalize_stored_path(stored, namespace)
                if normalized != root_normalized and not normalized.startswith(root_normalized + "/"):
                    continue
                relative = safe_relative(stored, root, preserve_root, namespace)
                record = iso.get_record(**{namespace: "/" + stored})
                size = int(record.data_length)
                total_size += size
                if len(selected) >= MAX_FILES or total_size > max_bytes:
                    raise IsoExtractError("ISO extraction exceeds configured file/byte limits")

                key = _path_key(relative)
                parents = _parent_keys(relative)
                if key == manifest_key or manifest_key in parents:
                    raise IsoExtractError(
                        f"ISO entry {stored!r} collides with reserved manifest "
                        f"{MANIFEST_FILENAME}"
                    )
                previous = destinations.get(key)
                if previous is not None:
                    raise IsoExtractError(
                        f"ISO path collision after normalization: {previous!r} and {stored!r} "
                        f"both map to {relative.as_posix()!r}"
                    )
                if key in directories:
                    raise IsoExtractError(
                        "ISO path collision after normalization (file/directory) at "
                        f"{relative.as_posix()!r}: {stored!r}"
                    )
                for parent in parents:
                    previous = destinations.get(parent)
                    if previous is not None:
                        raise IsoExtractError(
                            f"ISO path collision after normalization: {previous!r} and {stored!r} "
                            f"overlap at {relative.as_posix()!r}"
                        )
                destinations[key] = stored
                directories.update(parents)
                selected.append((stored, normalized, record, relative))
        if not selected:
            raise IsoExtractError(f"No files found under /{root_normalized} in {iso_path}")
        free = shutil.disk_usage(output.parent).free
        if total_size + 1024 * 1024 >= free:
            raise IsoExtractError(f"Not enough free space: need {total_size}, have {free}")
        temporary = Path(tempfile.mkdtemp(prefix="minigolf-iso-", dir=output.parent))
        manifest_files: list[dict[str, object]] = []
        for stored, normalized, _record, relative in selected:
            destination = temporary / relative
            destination.parent.mkdir(parents=True, exist_ok=True)
            with iso.open_file_from_iso(**{namespace: "/" + stored}) as source, destination.open("xb") as target:
                digest = _copy_stream(source, target, int(_record.data_length))
                target.flush()
                os.fsync(target.fileno())
            manifest_files.append(
                {
                    "path": relative.as_posix(),
                    "stored_path": stored,
                    "normalized_path": normalized,
                    "size": int(_record.data_length),
                    "sha256": digest,
                }
            )
        source_hash_after = sha256_file(iso_path)
        if source_hash_after != source_hash_before:
            raise IsoExtractError("Source ISO changed during extraction")
        manifest = {
            "generated_utc": datetime.now(timezone.utc).isoformat(),
            "source_iso": str(iso_path),
            "source_sha256": source_hash_before,
            "source_unchanged": True,
            "namespace": "joliet" if namespace == "joliet_path" else "iso9660",
            "root": root_normalized,
            "preserve_root": preserve_root,
            "file_count": len(manifest_files),
            "total_size": total_size,
            "files": sorted(manifest_files, key=lambda item: str(item["path"]).casefold()),
            "notice": "ISO game files are version 1.0; this tool does not apply MGPAT11.EXE",
        }
        manifest_data = (json.dumps(manifest, indent=2, ensure_ascii=False) + "\n").encode(
            "utf-8"
        )
        # Exclusive creation is a second line of defence after prevalidation;
        # never overwrite an extracted file with the generated manifest.
        with (temporary / MANIFEST_FILENAME).open("xb") as target:
            target.write(manifest_data)
            target.flush()
            os.fsync(target.fileno())
        _publish_no_replace(temporary, output)
        return manifest
    except Exception:
        if temporary is not None:
            shutil.rmtree(temporary, ignore_errors=True)
        raise
    finally:
        iso.close()


def main(argv: Iterable[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("iso", type=Path)
    parser.add_argument("output", type=Path, help="New output directory (must not exist)")
    parser.add_argument("--root", default="MINIGOLF")
    parser.add_argument("--preserve-root", action="store_true")
    parser.add_argument("--max-bytes", type=int, default=DEFAULT_MAX_BYTES)
    args = parser.parse_args(argv)
    try:
        report = extract_minigolf(args.iso, args.output, args.root, args.preserve_root, args.max_bytes)
    except (OSError, ValueError, RuntimeError) as error:
        parser.exit(1, f"error: {error}\n")
    print(f"Extracted {report['file_count']} files ({report['total_size']} bytes) to {args.output}")
    print("Source ISO unchanged. Data is v1.0; the official patch is not applied by this tool.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
