"""Hash and inventory loose game files or an ISO without modifying them."""

from __future__ import annotations

import argparse
from datetime import datetime, timezone
import hashlib
import json
from pathlib import Path, PurePosixPath
import re
import sys
from typing import BinaryIO, Iterable, Iterator

CHUNK_SIZE = 1024 * 1024


def sha256_stream(stream: BinaryIO) -> str:
    digest = hashlib.sha256()
    while chunk := stream.read(CHUNK_SIZE):
        digest.update(chunk)
    return digest.hexdigest()


def sha256_file(path: Path) -> str:
    with path.open("rb") as stream:
        return sha256_stream(stream)


def _file_record(path: Path, root: Path, hash_contents: bool) -> dict[str, object]:
    record: dict[str, object] = {
        "path": path.relative_to(root).as_posix(),
        "size": path.stat().st_size,
    }
    if hash_contents:
        record["sha256"] = sha256_file(path)
    return record


def inventory_directory(root: Path, hash_contents: bool = False) -> dict[str, object]:
    root = root.resolve()
    if not root.is_dir():
        raise ValueError(f"Not a directory: {root}")
    files = [
        _file_record(path, root, hash_contents)
        for path in sorted(root.rglob("*"), key=lambda item: item.as_posix().casefold())
        if path.is_file()
    ]
    return {
        "kind": "directory",
        "path": str(root),
        "file_count": len(files),
        "total_size": sum(int(item["size"]) for item in files),
        "files": files,
    }


def _iso_namespace(iso: object) -> str:
    return "joliet_path" if iso.has_joliet() else "iso_path"  # type: ignore[attr-defined]


def _iso_files(iso: object, namespace: str) -> Iterator[tuple[str, object]]:
    kwargs = {namespace: "/"}
    for directory, _dirnames, filenames in iso.walk(**kwargs):  # type: ignore[attr-defined]
        for filename in filenames:
            full_path = str(PurePosixPath(directory) / filename)
            record = iso.get_record(**{namespace: full_path})  # type: ignore[attr-defined]
            yield full_path, record


def inventory_iso(path: Path, hash_contents: bool = False) -> dict[str, object]:
    try:
        import pycdlib
    except ImportError as error:
        raise RuntimeError(
            "pycdlib is required for ISO input; install tools/requirements-analysis.txt"
        ) from error

    path = path.resolve()
    iso = pycdlib.PyCdlib()
    iso.open(str(path))
    try:
        namespace = _iso_namespace(iso)
        files: list[dict[str, object]] = []
        for full_path, record in sorted(
            _iso_files(iso, namespace), key=lambda item: item[0].casefold()
        ):
            stored_path = full_path.lstrip("/")
            normalized_path = stored_path
            if namespace == "iso_path":
                normalized_path = re.sub(r";\d+$", "", stored_path)
            item: dict[str, object] = {
                "path": normalized_path,
                "size": int(record.data_length),
            }
            if normalized_path != stored_path:
                item["stored_path"] = stored_path
            if hash_contents:
                with iso.open_file_from_iso(**{namespace: full_path}) as stream:
                    item["sha256"] = sha256_stream(stream)
            files.append(item)
        result: dict[str, object] = {
            "kind": "iso",
            "path": str(path),
            "namespace": "joliet" if namespace == "joliet_path" else "iso9660",
            "iso_sha256": sha256_file(path),
            "file_count": len(files),
            "total_size": sum(int(item["size"]) for item in files),
            "files": files,
        }
        return result
    finally:
        iso.close()


def inventory(path: Path, hash_contents: bool = False) -> dict[str, object]:
    if path.is_dir():
        result = inventory_directory(path, hash_contents)
    elif path.is_file() and path.suffix.casefold() == ".iso":
        result = inventory_iso(path, hash_contents)
    else:
        raise ValueError(f"Expected a directory or .iso file: {path}")
    result["generated_utc"] = datetime.now(timezone.utc).isoformat()
    result["contents_hashed"] = hash_contents
    return result


def main(argv: Iterable[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("target", type=Path, help="Game directory or ISO image")
    parser.add_argument("--output", type=Path, help="Write the JSON inventory here")
    parser.add_argument(
        "--hash", action="store_true", help="Hash every contained file (slower)"
    )
    args = parser.parse_args(argv)
    try:
        result = inventory(args.target, args.hash)
        encoded = json.dumps(result, indent=2, ensure_ascii=False) + "\n"
        if args.output:
            args.output.parent.mkdir(parents=True, exist_ok=True)
            args.output.write_text(encoded, encoding="utf-8", newline="\n")
        else:
            sys.stdout.write(encoded)
    except (OSError, ValueError, RuntimeError) as error:
        parser.exit(1, f"error: {error}\n")
    print(
        f"Inventoried {result['file_count']} files "
        f"({result['total_size']} bytes) from {result['kind']} {args.target}"
    )
    if args.output:
        print(f"Wrote {args.output}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
