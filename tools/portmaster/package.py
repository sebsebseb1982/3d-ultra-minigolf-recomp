#!/usr/bin/env python3
"""Create a PortMaster ZIP, marked WIP until tested on a console, without original game data."""

from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import struct
import sys
import tempfile
import zipfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path.insert(0, str(HERE))

from inspect_elf import inspect_elf, validate
from make_art import write_png

PORT_DIRECTORY = "3d-ultra-minigolf"
LAUNCHER = "3D Ultra Minigolf.sh"


def sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        while chunk := stream.read(1024 * 1024):
            digest.update(chunk)
    return digest.hexdigest()


def copy(source: Path, destination: Path) -> None:
    destination.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(source, destination)


def validate_binary(binary: Path, require_sdl: bool, require_stripped: bool) -> None:
    report = inspect_elf(binary)
    errors = validate(report, require_sdl, require_stripped=require_stripped)
    if errors:
        raise RuntimeError(f"ELF validation failed for {binary}: {'; '.join(errors)}")


def validate_build_info(build: Path, binaries: dict[str, Path]) -> dict[str, object]:
    path = build / "build-info.json"
    if not path.is_file():
        raise RuntimeError(f"Missing {path}; rerun tools/portmaster/build.py")
    info = json.loads(path.read_text(encoding="utf-8"))
    if not isinstance(info, dict):
        raise RuntimeError("build-info.json must contain a JSON object")
    if "static libc++" not in str(info.get("runtime_linkage", "")):
        raise RuntimeError("build-info.json does not identify the static C++ runtime")
    required_licenses = {
        "ZIG-LICENSE.txt",
        "LIBCXX-LICENSE.txt",
        "LIBCXXABI-LICENSE.txt",
        "LIBUNWIND-LICENSE.txt",
        "RUNTIME-NOTICE.txt",
    }
    license_files = info.get("license_files")
    if not isinstance(license_files, list) or not all(isinstance(item, str) for item in license_files):
        raise RuntimeError("build-info.json has an invalid license inventory")
    if not required_licenses.issubset(set(license_files)):
        raise RuntimeError("build-info.json has an incomplete runtime license inventory")
    records = info.get("binaries")
    if not isinstance(records, dict):
        raise RuntimeError("build-info.json has no valid binary inventory")
    for name, binary in binaries.items():
        record = records.get(name)
        if not isinstance(record, dict):
            raise RuntimeError(f"build-info.json has no valid record for {name}")
        expected = record.get("sha256")
        if not isinstance(expected, str) or expected != sha256(binary):
            raise RuntimeError(f"build-info.json hash mismatch for {name}; rebuild before packaging")
    return info


def validate_no_build_paths(binary: Path, roots: tuple[Path, ...]) -> None:
    data = binary.read_bytes()
    needles: set[bytes] = {b"build-portmaster", b"_work/sdl2-headers"}
    for root in roots:
        resolved = root.resolve()
        for value in (str(resolved), resolved.as_posix()):
            for variant in (value, value.replace("/", "\\"), value.replace("\\", "/")):
                if len(variant) >= 4:
                    needles.add(variant.encode("utf-8"))
    for needle in needles:
        if needle in data:
            raise RuntimeError(f"Build/source path embedded in {binary}: {needle!r}")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build-dir", type=Path, default=ROOT / "build-portmaster")
    parser.add_argument("--allow-symbols", action="store_true", help="Allow unstripped binaries (not recommended)")
    parser.add_argument("--output", type=Path, default=ROOT / "dist")
    parser.add_argument("--allow-wip", action="store_true", help="Required: the port has not been tested on a console")
    parser.add_argument("--overwrite", action="store_true")
    args = parser.parse_args()
    if not args.allow_wip:
        parser.error("the port has not been tested on a console; use --allow-wip to package it anyway")
    archive = args.output / "3d-ultra-minigolf-wip.zip"
    if archive.exists() and not args.overwrite:
        parser.error(f"{archive} exists; pass --overwrite to replace it")
    args.output.mkdir(parents=True, exist_ok=True)
    build = args.build_dir.resolve()
    game_binary = build / "minigolf"
    data_binary = build / "minigolf-data"
    partial = archive.with_suffix(".zip.part")
    try:
        launcher_bytes = (HERE / "port" / LAUNCHER).read_bytes()
        if launcher_bytes.startswith(b"\xef\xbb\xbf") or b"\r\n" in launcher_bytes:
            raise RuntimeError("PortMaster launcher must be UTF-8 without BOM and use LF endings")
        metadata = json.loads((HERE / "port" / "port.json").read_text(encoding="utf-8"))
        if metadata.get("items") != [LAUNCHER, PORT_DIRECTORY]:
            raise RuntimeError("port.json items do not match the package layout")
        validate_build_info(
            build, {"minigolf": game_binary, "minigolf-data": data_binary}
        )
        for binary, require_sdl in ((game_binary, True), (data_binary, False)):
            validate_binary(binary, require_sdl, not args.allow_symbols)
            validate_no_build_paths(binary, (ROOT, build))
        with tempfile.TemporaryDirectory(prefix="minigolf-package-", dir=args.output) as temporary:
            staging = Path(temporary)
            port = staging / PORT_DIRECTORY
            copy(game_binary, port / "minigolf.aarch64")
            copy(data_binary, port / "minigolf-data.aarch64")
            copy(ROOT / "data" / "PUT_GAME_DATA_HERE.txt", port / "data" / "PUT_GAME_DATA_HERE.txt")
            for texts in sorted((ROOT / "languages").glob("*/port.txt")):
                copy(texts, port / texts.relative_to(ROOT))
            copy(ROOT / "LICENSE", port / "licenses" / "LICENSE")
            copy(ROOT / "THIRD_PARTY_NOTICES.md", port / "licenses" / "THIRD_PARTY_NOTICES.md")
            for license_file in sorted((ROOT / "licenses").iterdir()):
                if license_file.is_file():
                    copy(license_file, port / "licenses" / license_file.name)
            build_info = build / "build-info.json"
            if build_info.is_file():
                copy(build_info, port / "licenses" / "BUILD-INFO.json")
            copy(HERE / "port" / LAUNCHER, staging / LAUNCHER)
            for name in ("port.json", "gameinfo.xml", "README.md"):
                copy(HERE / "port" / name, staging / name)
            write_png(staging / "screenshot.png", 640, 480)
            write_png(staging / "cover.png", 400, 300)
            copy(staging / "screenshot.png", port / "screenshot.png")
            copy(staging / "cover.png", port / "cover.png")
            (port / "conf").mkdir(parents=True, exist_ok=True)
            sums = "".join(
                f"{sha256(path)}  {path.name}\n"
                for path in (port / "minigolf.aarch64", port / "minigolf-data.aarch64")
            )
            (port / "SHA256SUMS").write_text(sums, encoding="ascii", newline="\n")
            forbidden = {".iso", ".cue", ".bin", ".rbx", ".dlx", ".avi", ".mid", ".wax", ".bmx", ".mod", ".cs"}
            with zipfile.ZipFile(partial, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as bundle:
                for path in sorted(staging.rglob("*")):
                    if not path.is_file():
                        continue
                    relative = path.relative_to(staging)
                    if relative.suffix.casefold() in forbidden or path.suffix.casefold() == ".exe":
                        raise RuntimeError(f"Refusing to package original game material: {relative}")
                    archive_name = relative.as_posix()
                    info = zipfile.ZipInfo(archive_name, date_time=(1980, 1, 1, 0, 0, 0))
                    info.create_system = 3
                    executable = archive_name == LAUNCHER or archive_name.endswith(".aarch64")
                    info.external_attr = (0o100755 if executable else 0o100644) << 16
                    bundle.writestr(
                        info,
                        path.read_bytes(),
                        compress_type=zipfile.ZIP_DEFLATED,
                        compresslevel=9,
                    )
        with zipfile.ZipFile(partial) as bundle:
            damaged = bundle.testzip()
            if damaged:
                raise RuntimeError(f"ZIP integrity check failed: {damaged}")
        os.replace(partial, archive)
        digest = sha256(archive)
        archive.with_suffix(".zip.sha256").write_text(f"{digest}  {archive.name}\n", encoding="ascii")
    except (OSError, RuntimeError, ValueError, struct.error, zipfile.BadZipFile) as error:
        partial.unlink(missing_ok=True)
        print(f"error: {error}", file=sys.stderr)
        return 1
    print(f"WIP package: {archive}")
    print(f"SHA-256: {digest}")
    print("No original game data is included. Hardware testing is still required.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
