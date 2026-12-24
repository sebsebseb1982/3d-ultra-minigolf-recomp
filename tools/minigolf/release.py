"""Verify the exact ISOs and patched-v1.1 inputs used by the reconstruction."""

from __future__ import annotations

import argparse
from datetime import datetime, timezone
import json
from pathlib import Path
import sys
from typing import Iterable

from .inventory import inventory_directory, inventory_iso

ISO_SHA256 = "6ed424c875f35761c50e58b2f187626d328b19d6054e8e302c9345d20a21d1df"
V10_EXE = "d287abcbaea97a4d425319c18c5e312fbbbb40cc5d38bd0c35813c22bb161bc2"
V11_EXE = "d2a40f730ebe1b7b76d5dbbedd9cf10b5df52d22149451162ecd568421fc876c"
V10_MAIN_RBX = "a0a0ee6c83a03d077a1706721ecf44961da9f1c4e01da23984a11bce1646083b"
V11_MAIN_RBX = "66dc24937c410840887786452b9683f8e347688998dd5999716cd43b5f106755"
FRENCH_V10_EXE = "611ecf32815818b7f46f2c0807f9abb840dfae3279ebdbfae3206ddb4b686666"
FRENCH_V10_MAIN_RBX = (
    "5a203992d2e99a76fd9bbdf3d74d8a1c00976f6ad0d5d271ddedbfe1b60104a4"
)
PATCH_EXE = "9ac281f75c949e108a9fd8258ee9bd60d9b2b10a604cc8962934cbc87bb745c0"

ISO_FILES = {
    "MGPAT11.EXE": PATCH_EXE,
    "MINIGOLF/MINIGOLF.EXE": V10_EXE,
    "MINIGOLF/DATA/MAIN.RBX": V10_MAIN_RBX,
}
# The image itself is not pinned: programs do not all end the data track of this
# CD, which has audio tracks too, at the same sector.
FRENCH_ISO_FILES = {
    "MINIGOLF/MINIGOLF.EXE": FRENCH_V10_EXE,
    "MINIGOLF/DATA/MAIN.RBX": FRENCH_V10_MAIN_RBX,
}
PATCHED_FILES = {
    "MGPAT11.EXE": PATCH_EXE,
    "MINIGOLF.EXE": V10_EXE,
    "MINIGOLF-V1.0.EXE": V10_EXE,
    "MINIGOLF-V1.1.EXE": V11_EXE,
    "MINIGOLF/MINIGOLF.EXE": V11_EXE,
    "MINIGOLF/DATA/MAIN.RBX": V11_MAIN_RBX,
}


def _index(inventory: dict[str, object]) -> dict[str, dict[str, object]]:
    return {
        str(item["path"]).upper(): item
        for item in inventory["files"]  # type: ignore[index]
    }


def _checks(
    source: str, inventory: dict[str, object], expected: dict[str, str]
) -> list[dict[str, object]]:
    actual = _index(inventory)
    checks: list[dict[str, object]] = []
    for path, expected_hash in expected.items():
        item = actual.get(path.upper())
        if item is None:
            checks.append({"source": source, "path": path, "status": "missing"})
            continue
        actual_hash = str(item.get("sha256", "")).lower()
        checks.append(
            {
                "source": source,
                "path": path,
                "status": "ok" if actual_hash == expected_hash else "mismatch",
                "expected_sha256": expected_hash,
                "actual_sha256": actual_hash or None,
                "size": item["size"],
            }
        )
    return checks


def verify_release(
    iso_path: Path, patched_path: Path, french_iso_path: Path | None = None
) -> dict[str, object]:
    iso = inventory_iso(iso_path, hash_contents=True)
    patched = inventory_directory(patched_path, hash_contents=True)
    checks = _checks("iso", iso, ISO_FILES) + _checks(
        "patched", patched, PATCHED_FILES
    )
    iso_hash_ok = str(iso.get("iso_sha256", "")).lower() == ISO_SHA256
    checks.insert(
        0,
        {
            "source": "iso",
            "path": ".",
            "status": "ok" if iso_hash_ok else "mismatch",
            "expected_sha256": ISO_SHA256,
            "actual_sha256": iso.get("iso_sha256"),
        },
    )
    if french_iso_path is not None:
        french = inventory_iso(french_iso_path, hash_contents=True)
        checks += _checks("french", french, FRENCH_ISO_FILES)
    return {
        "generated_utc": datetime.now(timezone.utc).isoformat(),
        "status": "ok" if all(c["status"] == "ok" for c in checks) else "failed",
        "checks": checks,
    }


def main(argv: Iterable[str] | None = None) -> int:
    project_root = Path(__file__).resolve().parents[2]
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--iso",
        type=Path,
        default=project_root / "iso" / "3D Ultra MiniGolf.iso",
    )
    parser.add_argument(
        "--patched", type=Path, default=project_root / "patched-game-1.1"
    )
    parser.add_argument(
        "--french-iso",
        type=Path,
        help="French 1.0 CD; by default 'iso/3D Ultra MiniGolf (FR).iso' if it exists",
    )
    parser.add_argument(
        "--output", type=Path, default=project_root / "analysis" / "release-verification.json"
    )
    args = parser.parse_args(argv)
    french_iso = args.french_iso
    if french_iso is None:
        default = project_root / "iso" / "3D Ultra MiniGolf (FR).iso"
        french_iso = default if default.is_file() else None
    try:
        report = verify_release(args.iso, args.patched, french_iso)
    except (OSError, ValueError, RuntimeError) as error:
        parser.exit(1, f"error: {error}\n")
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(
        json.dumps(report, indent=2, ensure_ascii=False) + "\n",
        encoding="utf-8",
        newline="\n",
    )
    for check in report["checks"]:  # type: ignore[index]
        print(f"{check['status']:8} {check['source']:7} {check['path']}")
    print(f"Release verification: {report['status']}")
    print(f"Wrote {args.output}")
    return 0 if report["status"] == "ok" else 1


if __name__ == "__main__":
    raise SystemExit(main())
