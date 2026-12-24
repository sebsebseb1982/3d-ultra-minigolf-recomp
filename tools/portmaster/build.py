#!/usr/bin/env python3
"""Cross-build minigolf and minigolf-data for PortMaster AArch64 Linux."""

from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tarfile
import urllib.request

ROOT = Path(__file__).resolve().parents[2]
HERE = Path(__file__).resolve().parent
SDL_VERSION = "2.0.12"
SDL_SHA256 = "349268f695c02efbc9b9148a70b85e58cefbbf704abd3e91be654db7f1e2c863"
SDL_URL = f"https://github.com/libsdl-org/SDL/releases/download/release-{SDL_VERSION}/SDL2-{SDL_VERSION}.tar.gz"


def run(command: list[object], **kwargs: object) -> None:
    printable = [str(item) for item in command]
    print("+", subprocess.list2cmdline(printable), flush=True)
    subprocess.run(printable, check=True, **kwargs)


def find_zig(explicit: str | None) -> Path:
    if explicit:
        return Path(explicit).resolve()
    if os.environ.get("ZIG_EXE"):
        return Path(os.environ["ZIG_EXE"]).resolve()
    found = shutil.which("zig")
    if found:
        return Path(found)
    try:
        import ziglang
    except ImportError as error:
        raise RuntimeError("Zig not found; install tools/requirements-portmaster.txt or pass --zig") from error
    return Path(ziglang.__file__).parent / ("zig.exe" if os.name == "nt" else "zig")


def find_ninja() -> str | None:
    found = shutil.which("ninja")
    if found:
        return found
    try:
        import ninja
    except ImportError:
        return None
    return str(Path(ninja.BIN_DIR) / ("ninja.exe" if os.name == "nt" else "ninja"))


def sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        while chunk := stream.read(1024 * 1024):
            digest.update(chunk)
    return digest.hexdigest()


def sdl_headers(work: Path) -> Path:
    destination = work / "sdl2-headers"
    if (destination / "SDL.h").is_file():
        return destination
    archive = work / f"SDL2-{SDL_VERSION}.tar.gz"
    if not archive.is_file() or sha256(archive) != SDL_SHA256:
        partial = archive.with_suffix(".part")
        print(f"Downloading {SDL_URL}")
        with urllib.request.urlopen(SDL_URL, timeout=90) as response, partial.open("wb") as output:
            shutil.copyfileobj(response, output)
        if sha256(partial) != SDL_SHA256:
            partial.unlink(missing_ok=True)
            raise RuntimeError("SDL2 archive SHA-256 mismatch")
        os.replace(partial, archive)
    destination.mkdir(parents=True, exist_ok=True)
    prefix = f"SDL2-{SDL_VERSION}/include/"
    with tarfile.open(archive, "r:gz") as bundle:
        for member in bundle.getmembers():
            if not member.isfile() or not member.name.startswith(prefix):
                continue
            relative = Path(member.name[len(prefix) :])
            if relative.is_absolute() or ".." in relative.parts:
                raise RuntimeError(f"Unsafe path in SDL2 archive: {member.name}")
            target = destination / relative
            target.parent.mkdir(parents=True, exist_ok=True)
            source = bundle.extractfile(member)
            if source is None:
                raise RuntimeError(f"Cannot read SDL2 header: {member.name}")
            with source, target.open("wb") as output:
                shutil.copyfileobj(source, output)
    if not (destination / "SDL.h").is_file():
        raise RuntimeError("SDL.h was not found in the downloaded archive")
    return destination


def make_stub(zig: Path, headers: Path, work: Path, target: str, env: dict[str, str]) -> Path:
    names: set[str] = set()
    patterns = (
        re.compile(r"extern\s+DECLSPEC\s+[^;]*?\bSDLCALL\s+(SDL_\w+)\s*\(", re.DOTALL),
        re.compile(r"\bDECLSPEC\s+[^;]*?\bSDLCALL\s+(SDL_\w+)\s*\(", re.DOTALL),
    )
    for header in headers.glob("SDL*.h"):
        text = header.read_text(encoding="utf-8", errors="ignore")
        for pattern in patterns:
            names.update(pattern.findall(text))
    if not names:
        raise RuntimeError("No SDL functions found in headers")
    source = work / "sdl2_stub.c"
    source.write_text(
        "/* Link-only SDL2 stub; never shipped or loaded on the device. */\n"
        + "".join(f"void {name}(void) {{}}\n" for name in sorted(names)),
        encoding="utf-8",
        newline="\n",
    )
    library = work / "libSDL2-2.0.so.0"
    run([
        zig,
        "cc",
        "-target",
        target,
        "-shared",
        "-Wl,-soname,libSDL2-2.0.so.0",
        "-o",
        library,
        source,
    ], env=env)
    print(f"Generated link-only stub with {len(names)} SDL symbols")
    return library


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--zig")
    parser.add_argument("--out", type=Path, default=ROOT / "build-portmaster")
    parser.add_argument("--target", default="aarch64-linux-gnu.2.28")
    parser.add_argument("--build-type", default="Release")
    parser.add_argument("--version", default="", help="Version reported by minigolf --version (default: project version)")
    parser.add_argument("--keep-symbols", action="store_true", help="Do not strip the linked executables")
    args = parser.parse_args()
    try:
        zig = find_zig(args.zig)
        ninja = find_ninja()
        out = args.out.resolve()
        work = out / "_work"
        work.mkdir(parents=True, exist_ok=True)
        local_cache = work / "zig-local-cache"
        global_cache = ROOT / ".tools" / "zig-global-cache"
        local_cache.mkdir(exist_ok=True)
        global_cache.mkdir(parents=True, exist_ok=True)
        env = dict(
            os.environ,
            ZIG_EXE=str(zig),
            ZIG_TARGET=args.target,
            ZIG_LOCAL_CACHE_DIR=str(local_cache),
            ZIG_GLOBAL_CACHE_DIR=str(global_cache),
        )
        headers = sdl_headers(work)
        stub = make_stub(zig, headers, work, args.target, env)
        configure = [
            "cmake",
            "-S",
            ROOT,
            "-B",
            out,
            "-G",
            "Ninja",
            f"-DCMAKE_BUILD_TYPE={args.build_type}",
            f"-DCMAKE_TOOLCHAIN_FILE={HERE / 'zig-aarch64.cmake'}",
            f"-DZIG_TARGET={args.target}",
            f"-DMINIGOLF_VERSION={args.version}",
            f"-DMINIGOLF_SDL2_STUB_LIB={stub}",
            f"-DMINIGOLF_SDL2_HEADERS={headers}",
            "-DMINIGOLF_BUILD_TESTS=OFF",
            "-DMINIGOLF_BUILD_SDL=ON",
        ]
        linker_flags = "" if args.keep_symbols else "-Wl,--strip-all"
        configure.append(f"-DCMAKE_EXE_LINKER_FLAGS={linker_flags}")
        if ninja:
            configure.append(f"-DCMAKE_MAKE_PROGRAM={ninja}")
        run(configure, env=env)
        run(["cmake", "--build", out, "--target", "minigolf", "minigolf-data"], env=env)
        zig_version = subprocess.check_output([str(zig), "version"], text=True).strip()
        build_info = {
            "schema_version": 1,
            "target": args.target,
            "build_type": args.build_type,
            "zig_version": zig_version,
            "sdl_headers_version": SDL_VERSION,
            "stripped": not args.keep_symbols,
            "runtime_linkage": "static libc++/libc++abi/libunwind/compiler_rt; system SDL2 and glibc",
            "cache_scope": "global cache limited to this project; local cache unique to this build",
            "binaries": {
                name: {"sha256": sha256(out / name)}
                for name in ("minigolf", "minigolf-data")
            },
            "license_files": [
                "ZIG-LICENSE.txt",
                "LIBCXX-LICENSE.txt",
                "LIBCXXABI-LICENSE.txt",
                "LIBUNWIND-LICENSE.txt",
                "RUNTIME-NOTICE.txt",
            ],
        }
        (out / "build-info.json").write_text(
            json.dumps(build_info, indent=2, sort_keys=True) + "\n",
            encoding="utf-8",
            newline="\n",
        )
    except (OSError, RuntimeError, subprocess.CalledProcessError) as error:
        print(f"error: {error}", file=sys.stderr)
        return 1
    print(f"Built {out / 'minigolf'}")
    print(f"Built {out / 'minigolf-data'}")
    print(f"Build info: {out / 'build-info.json'}")
    print("Next: inspect both ELF files with tools/portmaster/inspect_elf.py")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
