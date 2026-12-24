"""Read-only classification and JSON inventory for resources inside game RBX files.

The scanner uses the public ``RbxArchive`` API in strict mode and never extracts
an asset.  WAX/MOD/CS/FNX identification uses only four-byte magics; INF/RMP
identification uses only filename extensions.  BMX-like identification requires
a non-empty, structurally valid bounded directory.  Other payloads remain
uninterpreted.  An explicit JSON report is the only file this tool can write.
"""

from __future__ import annotations

import argparse
from collections import Counter
from dataclasses import dataclass
from datetime import datetime, timezone
import json
from pathlib import Path
import sys
from typing import Iterable

from minigolf import bmx as bmx_module
from minigolf import rbx as rbx_module
from minigolf.bmx import BmxError, BmxFile, parse_bmx
from minigolf.rbx import RbxArchive, RbxError

ROOT = Path(__file__).resolve().parents[2]
DEFAULT_DATA_DIRECTORY = ROOT / "patched-game-1.1" / "MINIGOLF" / "DATA"
WAX_MAGIC = b"WAX:"
MOD_MAGIC = b"\xaa\xba\xaa\xba"
CS_MAGIC = b"\xac\xac\xac\xac"
FNX_MAGIC = b"FNX:"
CLASS_NAMES = (
    "WAX",
    "BMX-like",
    "MOD",
    "CS",
    "FNX",
    "INF",
    "RMP",
    "other",
    "error",
)


@dataclass(frozen=True)
class ResourceClassification:
    kind: str
    basis: str
    magic: bytes | None = None
    bmx: BmxFile | None = None

    def as_dict(self) -> dict[str, object]:
        result: dict[str, object] = {
            "class": self.kind,
            "classification_basis": self.basis,
        }
        if self.magic is not None:
            result["magic_hex"] = self.magic.hex()
        if self.bmx is not None:
            # Full sprite directories stay available through tools/bmx.py; the
            # inventory keeps one bounded summary per resource instead.
            result["bmx"] = self.bmx.as_dict(include_entries=False)
        return result


def classify_resource(
    name: str, data: bytes | bytearray | memoryview
) -> ResourceClassification:
    """Classify one in-memory resource without interpreting its payload."""
    magic = bytes(data[:4])
    magic_classes = (
        (WAX_MAGIC, "WAX"),
        (MOD_MAGIC, "MOD"),
        (CS_MAGIC, "CS"),
        (FNX_MAGIC, "FNX"),
    )
    for expected, kind in magic_classes:
        if magic == expected:
            return ResourceClassification(
                kind=kind,
                basis="four-byte magic only; remaining structure not interpreted",
                magic=magic,
            )

    extension = Path(name).suffix.casefold()
    if extension in (".inf", ".rmp"):
        kind = extension[1:].upper()
        return ResourceClassification(
            kind=kind,
            basis="filename extension only; contents not interpreted",
        )

    try:
        parsed = parse_bmx(data)
    except BmxError:
        return ResourceClassification(
            kind="other",
            basis="no recognized magic or valid non-empty BMX-like directory",
        )
    if not parsed.entries:
        return ResourceClassification(
            kind="other",
            basis="empty directory is not specific enough for BMX-like classification",
        )
    return ResourceClassification(
        kind="BMX-like",
        basis="non-empty bounded directory with every target in [data_offset, EOF]",
        bmx=parsed,
    )


def _class_counts(counts: Counter[str], *, include_zero: bool = False) -> dict[str, int]:
    return {
        name: counts.get(name, 0)
        for name in CLASS_NAMES
        if include_zero or counts.get(name, 0)
    }


def scan_directory(data_directory: Path) -> dict[str, object]:
    """Scan direct-child RBX archives and return an inventory; write no assets."""
    root = Path(data_directory).resolve(strict=True)
    if not root.is_dir():
        raise ValueError(f"Not a directory: {root}")
    archive_paths = sorted(
        (
            path
            for path in root.iterdir()
            if path.is_file() and path.suffix.casefold() == ".rbx"
        ),
        key=lambda path: path.name.casefold(),
    )

    resources: list[dict[str, object]] = []
    archives: list[dict[str, object]] = []
    errors: list[dict[str, object]] = []
    class_totals: Counter[str] = Counter()
    compression_totals: Counter[int] = Counter()
    bmx_sprites = 0
    duplicate_targets = 0
    targets_at_eof = 0
    unknown_compressions: set[int] = set()

    for path in archive_paths:
        archive_record: dict[str, object] = {
            "archive": path.name,
            "path": str(path),
            "strict": True,
            "entries": 0,
        }
        archive_classes: Counter[str] = Counter()
        archives.append(archive_record)
        try:
            with RbxArchive(path, strict=True) as archive:
                archive_record["size"] = archive.file_size
                archive_record["entries"] = len(archive.entries)
                for entry in archive.entries:
                    record: dict[str, object] = {
                        "archive": path.name,
                        "name": entry.name,
                        "size": entry.size,
                        "rbx_offset": entry.offset,
                        "rbx_data_offset": entry.data_offset,
                    }
                    resources.append(record)
                    try:
                        data = archive.read_entry(entry)
                    except (OSError, RbxError) as error:
                        record.update(
                            {
                                "class": "error",
                                "classification_basis": "RBX entry read failed",
                                "error": str(error),
                            }
                        )
                        archive_classes["error"] += 1
                        class_totals["error"] += 1
                        errors.append(
                            {
                                "archive": path.name,
                                "name": entry.name,
                                "error": str(error),
                            }
                        )
                        continue

                    classification = classify_resource(entry.name, data)
                    record.update(classification.as_dict())
                    archive_classes[classification.kind] += 1
                    class_totals[classification.kind] += 1
                    parsed = classification.bmx
                    if parsed is not None:
                        bmx_sprites += parsed.count
                        duplicate_targets += parsed.duplicate_target_count
                        targets_at_eof += parsed.targets_at_eof
                        compression_totals.update(parsed.compression_counts())
                        unknown_compressions.update(
                            set(parsed.compression_values)
                            - bmx_module.OBSERVED_COMPRESSIONS
                        )
        except (OSError, RbxError) as error:
            archive_record["error"] = str(error)
            archive_classes["error"] += 1
            errors.append({"archive": path.name, "error": str(error)})
        archive_record["classes"] = _class_counts(archive_classes)

    if not archive_paths:
        errors.append({"error": f"No RBX archives found in {root}"})

    warnings = [
        "Classification is heuristic: BMX-like structure is not proof of format, "
        "and no sprite payload or compression algorithm is decoded.",
        "Compression values 0, 6, 13 and 109 are observations, not decoder "
        "support; all uint16 values are preserved as metadata.",
        "WAX, MOD, CS and FNX classes use four-byte magics only; their remaining "
        "structures are not validated or interpreted.",
        "INF and RMP classes use filename extensions only; their contents are "
        "not interpreted.",
        "Only direct-child RBX archives and their entries are scanned; loose DATA "
        "files are excluded and no resource payload is written to disk.",
    ]
    if duplicate_targets or targets_at_eof:
        warnings.append(
            f"Accepted {duplicate_targets} duplicate BMX target reference(s) and "
            f"{targets_at_eof} target(s) exactly at EOF; no further payload "
            "sharing or emptiness layout is inferred."
        )
    if unknown_compressions:
        warnings.append(
            "Unknown BMX compression value(s) preserved without decoding: "
            + ", ".join(str(value) for value in sorted(unknown_compressions))
        )

    totals: dict[str, object] = {
        "archives": len(archive_paths),
        "entries": len(resources),
        "by_class": _class_counts(class_totals, include_zero=True),
        "errors": len(errors),
        "bmx_sprites": bmx_sprites,
        "bmx_duplicate_target_references": duplicate_targets,
        "bmx_targets_at_eof": targets_at_eof,
        "bmx_compressions": {
            str(key): compression_totals[key] for key in sorted(compression_totals)
        },
    }
    return {
        "schema_version": 1,
        "generated_utc": datetime.now(timezone.utc).isoformat(),
        "scope": {
            "data_directory": str(root),
            "archive_selection": "direct children with .rbx suffix, case-insensitive",
            "rbx_strict": True,
            "loose_files_included": False,
            "assets_extracted": False,
            "full_bmx_directories_in_report": False,
        },
        "limits": {
            "rbx_read_allocation_bytes": rbx_module.MAX_ALLOCATION_SIZE,
            "bmx_max_input_bytes": bmx_module.DEFAULT_MAX_INPUT_SIZE,
            "bmx_max_directory_entries": bmx_module.MAX_ENTRIES,
        },
        "totals": totals,
        "warnings": warnings,
        "errors": errors,
        "archives": archives,
        "resources": resources,
    }


def main(argv: Iterable[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "data_directory",
        nargs="?",
        type=Path,
        default=DEFAULT_DATA_DIRECTORY,
        help=f"directory containing RBX files (default: {DEFAULT_DATA_DIRECTORY})",
    )
    parser.add_argument(
        "--output",
        type=Path,
        help="write the inventory to this new .json file instead of stdout",
    )
    parser.add_argument(
        "--overwrite",
        action="store_true",
        help="allow an explicit existing JSON output to be replaced",
    )
    args = parser.parse_args(argv)
    try:
        root = args.data_directory.resolve(strict=True)
        output = args.output
        if output is not None:
            if output.suffix.casefold() != ".json":
                raise ValueError("Resource inventory output must have a .json suffix")
            resolved_output = output.resolve()
            if resolved_output == root or root in resolved_output.parents:
                raise ValueError("Refusing to write a report inside the scanned DATA directory")
            if output.exists() and not args.overwrite:
                raise FileExistsError(f"Refusing to overwrite existing report: {output}")
        result = scan_directory(root)
        encoded = json.dumps(result, indent=2, ensure_ascii=False) + "\n"
        if output is not None:
            output.parent.mkdir(parents=True, exist_ok=True)
            with output.open(
                "w" if args.overwrite else "x",
                encoding="utf-8",
                newline="\n",
            ) as stream:
                stream.write(encoded)
        else:
            sys.stdout.write(encoded)
    except (OSError, ValueError) as error:
        parser.exit(1, f"error: {error}\n")

    totals = result["totals"]
    assert isinstance(totals, dict)
    if output is not None:
        print(
            f"Scanned {totals['entries']} entries from {totals['archives']} RBX archives"
        )
        print(f"Classes: {totals['by_class']}")
        print(f"Warnings: {len(result['warnings'])}; errors: {totals['errors']}")
        print(f"Wrote {output}")
    return 1 if result["errors"] else 0


if __name__ == "__main__":
    raise SystemExit(main())
