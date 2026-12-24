#!/usr/bin/env python3
"""Compile-only Linux x86_64 check for the non-graphical native targets."""

from __future__ import annotations

import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
HERE = Path(__file__).resolve().parent


def run(command: list[object], **kwargs: object) -> None:
    printable = [str(item) for item in command]
    print("+", subprocess.list2cmdline(printable), flush=True)
    subprocess.run(printable, check=True, **kwargs)


def find_zig() -> Path:
    if os.environ.get("ZIG_EXE"):
        return Path(os.environ["ZIG_EXE"])
    found = shutil.which("zig")
    if found:
        return Path(found)
    try:
        import ziglang
    except ImportError as error:
        raise RuntimeError("Zig not found; install tools/requirements-portmaster.txt") from error
    return Path(ziglang.__file__).parent / ("zig.exe" if os.name == "nt" else "zig")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=Path, default=ROOT / "build-linux-x64-zig")
    parser.add_argument("--target", default="x86_64-linux-gnu.2.28")
    args = parser.parse_args()
    try:
        zig = find_zig()
        out = args.out.resolve()
        local_cache = out / "_work" / "zig-local-cache"
        global_cache = ROOT / ".tools" / "zig-global-cache"
        local_cache.mkdir(parents=True, exist_ok=True)
        global_cache.mkdir(parents=True, exist_ok=True)
        env = dict(
            os.environ,
            ZIG_EXE=str(zig),
            ZIG_TARGET=args.target,
            ZIG_LOCAL_CACHE_DIR=str(local_cache),
            ZIG_GLOBAL_CACHE_DIR=str(global_cache),
        )
        configure = [
            "cmake", "-S", ROOT, "-B", out, "-G", "Ninja",
            "-DCMAKE_BUILD_TYPE=Release",
            f"-DCMAKE_TOOLCHAIN_FILE={HERE / 'zig-x64.cmake'}",
            f"-DZIG_TARGET={args.target}",
            "-DMINIGOLF_BUILD_SDL=OFF",
            "-DMINIGOLF_BUILD_TESTS=ON",
        ]
        ninja = shutil.which("ninja")
        if ninja:
            configure.append(f"-DCMAKE_MAKE_PROGRAM={ninja}")
        run(configure, env=env)
        run([
            "cmake", "--build", out, "--target",
            "minigolf-data", "minigolf-core-tests", "minigolf-bmx-tests",
            "minigolf-resource-tests", "minigolf-scene-tests",
        ], env=env)
    except (OSError, RuntimeError, subprocess.CalledProcessError) as error:
        print(f"error: {error}", file=sys.stderr)
        return 1
    print(f"Compile-only Linux x86_64 targets built in {out}")
    print("No Linux executable was run; use the native Linux CI job for runtime tests.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
