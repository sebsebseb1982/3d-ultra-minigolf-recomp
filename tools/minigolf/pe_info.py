"""Static PE/COFF inventory; never loads or executes the target."""

from __future__ import annotations

import argparse
from datetime import datetime, timezone
import hashlib
import json
import os
from pathlib import Path
import sys
from typing import Iterable

DEFAULT_MAX_PE_SIZE = 1024 * 1024 * 1024
SNAPSHOT_CHUNK_SIZE = 1024 * 1024


def _read_snapshot(path: Path, max_file_size: int) -> bytes:
    if max_file_size < 1:
        raise ValueError("max_file_size must be positive")
    chunks: list[bytes] = []
    total = 0
    with path.open("rb") as stream:
        before = os.fstat(stream.fileno())
        if before.st_size > max_file_size:
            raise ValueError(f"PE exceeds the {max_file_size}-byte safety limit: {path}")
        while total <= max_file_size:
            chunk = stream.read(min(SNAPSHOT_CHUNK_SIZE, max_file_size + 1 - total))
            if not chunk:
                break
            chunks.append(chunk)
            total += len(chunk)
        if total > max_file_size:
            raise ValueError(f"PE exceeds the {max_file_size}-byte safety limit: {path}")
        after = os.fstat(stream.fileno())
    if (before.st_size, before.st_mtime_ns) != (after.st_size, after.st_mtime_ns):
        raise RuntimeError(f"PE changed while being read: {path}")
    return b"".join(chunks)


def _text(value: bytes | str | None) -> str | None:
    if value is None:
        return None
    if isinstance(value, str):
        return value
    return value.rstrip(b"\0").decode("utf-8", errors="replace")


def inspect_pe(path: Path, max_file_size: int = DEFAULT_MAX_PE_SIZE) -> dict[str, object]:
    try:
        import pefile
    except ImportError as error:
        raise RuntimeError(
            "pefile is required; install tools/requirements-analysis.txt"
        ) from error
    path = path.resolve()
    data = _read_snapshot(path, max_file_size)
    digest = hashlib.sha256(data).hexdigest()
    pe = pefile.PE(data=data, fast_load=False)
    try:
        file_header = pe.FILE_HEADER
        optional = pe.OPTIONAL_HEADER
        sections = []
        for section in pe.sections:
            sections.append(
                {
                    "name": _text(section.Name),
                    "rva": section.VirtualAddress,
                    "virtual_size": section.Misc_VirtualSize,
                    "raw_offset": section.PointerToRawData,
                    "raw_size": section.SizeOfRawData,
                    "characteristics": section.Characteristics,
                }
            )
        imports = []
        for descriptor in getattr(pe, "DIRECTORY_ENTRY_IMPORT", []):
            symbols = []
            for symbol in descriptor.imports:
                symbols.append(
                    {
                        "name": _text(symbol.name),
                        "ordinal": symbol.ordinal,
                        "iat_rva": symbol.address - optional.ImageBase,
                        "hint": symbol.hint,
                    }
                )
            imports.append({"dll": _text(descriptor.dll), "symbols": symbols})
        delay_imports = []
        for descriptor in getattr(pe, "DIRECTORY_ENTRY_DELAY_IMPORT", []):
            delay_imports.append(
                {
                    "dll": _text(descriptor.dll),
                    "symbols": [
                        {"name": _text(symbol.name), "ordinal": symbol.ordinal}
                        for symbol in descriptor.imports
                    ],
                }
            )
        debug = []
        for entry in getattr(pe, "DIRECTORY_ENTRY_DEBUG", []):
            structure = entry.struct
            debug.append(
                {
                    "type": structure.Type,
                    "timestamp": structure.TimeDateStamp,
                    "size": structure.SizeOfData,
                    "raw_offset": structure.PointerToRawData,
                    "rva": structure.AddressOfRawData,
                }
            )
        return {
            "path": str(path),
            "size": len(data),
            "sha256": digest,
            "machine": file_header.Machine,
            "timestamp": file_header.TimeDateStamp,
            "timestamp_utc": datetime.fromtimestamp(
                file_header.TimeDateStamp, timezone.utc
            ).isoformat(),
            "characteristics": file_header.Characteristics,
            "optional_magic": optional.Magic,
            "image_base": optional.ImageBase,
            "entry_point_rva": optional.AddressOfEntryPoint,
            "entry_point_va": optional.ImageBase + optional.AddressOfEntryPoint,
            "subsystem": optional.Subsystem,
            "dll_characteristics": optional.DllCharacteristics,
            "imphash": pe.get_imphash(),
            "sections": sections,
            "imports": imports,
            "delay_imports": delay_imports,
            "debug": debug,
            "overlay_offset": pe.get_overlay_data_start_offset(),
        }
    finally:
        pe.close()


def main(argv: Iterable[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("target", type=Path)
    parser.add_argument("--output", type=Path)
    parser.add_argument("--max-file-size", type=int, default=DEFAULT_MAX_PE_SIZE)
    args = parser.parse_args(argv)
    try:
        result = inspect_pe(args.target, args.max_file_size)
    except (OSError, ValueError, RuntimeError) as error:
        parser.exit(1, f"error: {error}\n")
    except Exception as error:
        # pefile uses its own exception hierarchy for malformed PE files.
        parser.exit(1, f"error: invalid PE: {error}\n")
    encoded = json.dumps(result, indent=2, ensure_ascii=False) + "\n"
    if args.output:
        args.output.parent.mkdir(parents=True, exist_ok=True)
        args.output.write_text(encoded, encoding="utf-8", newline="\n")
    else:
        sys.stdout.write(encoded)
    print(
        f"PE machine=0x{result['machine']:x} entry=0x{result['entry_point_va']:x} "
        f"imports={sum(len(item['symbols']) for item in result['imports'])}"  # type: ignore[index]
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
