#!/usr/bin/env python3
"""Run Ghidra headlessly and export local pseudocode without executing the game."""

from __future__ import annotations

import argparse
from contextlib import ExitStack
from datetime import datetime, timezone
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
from typing import Iterable

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

from minigolf.inventory import sha256_file


def find_ghidra(explicit: str | None) -> tuple[Path, Path]:
    candidates: list[Path] = []
    if explicit:
        candidates.append(Path(explicit))
    if os.environ.get("GHIDRA_INSTALL_DIR"):
        candidates.append(Path(os.environ["GHIDRA_INSTALL_DIR"]))
    if os.name == "nt":
        for base in (Path("C:/Tools"), Path.home()):
            if base.is_dir():
                candidates.extend(base.glob("ghidra_*_PUBLIC"))
                candidates.extend(base.glob("ghidra*/support/.."))
    else:
        for base in (Path("/opt"), Path.home()):
            if base.is_dir():
                candidates.extend(base.glob("ghidra*"))
                candidates.extend(base.glob("ghidra*/support/.."))
    seen: set[Path] = set()
    for candidate in candidates:
        candidate = candidate.resolve()
        if candidate in seen:
            continue
        seen.add(candidate)
        launcher = candidate / "support" / (
            "analyzeHeadless.bat" if os.name == "nt" else "analyzeHeadless"
        )
        if launcher.is_file():
            return candidate, launcher
    raise RuntimeError(
        "Ghidra not found; pass --ghidra /path/to/ghidra or set GHIDRA_INSTALL_DIR"
    )


def main(argv: Iterable[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--target",
        type=Path,
        default=ROOT / "patched-game-1.1" / "MINIGOLF-v1.1.EXE",
    )
    parser.add_argument("--ghidra", help="Ghidra installation directory")
    parser.add_argument("--output", type=Path)
    parser.add_argument(
        "--keep-project",
        type=Path,
        help="New directory in which to retain the Ghidra project for GUI annotation",
    )
    parser.add_argument("--analysis-timeout", type=int, default=900)
    parser.add_argument("--decompile-timeout", type=int, default=120)
    parser.add_argument("--memory", default="4G", help="Ghidra JVM heap, for example 4G")
    parser.add_argument("--processor", default="x86:LE:32:default")
    parser.add_argument("--cspec", default="windows")
    parser.add_argument(
        "--parameter-id",
        action="store_true",
        help="Recover register arguments at call sites (slower, far more readable)",
    )
    parser.add_argument("--no-analysis", action="store_true", help="Script smoke test only")
    args = parser.parse_args(argv)

    target = args.target.resolve()
    output = (
        args.output.resolve()
        if args.output
        else ROOT / "analysis" / "decompilation" / f"{target.stem}-ghidra"
    )
    if output.exists():
        parser.error(f"output already exists; choose a new --output: {output}")
    keep_project = args.keep_project.resolve() if args.keep_project else None
    if keep_project and keep_project.exists():
        parser.error(f"--keep-project must name a new directory: {keep_project}")
    if not target.is_file():
        parser.error(f"target does not exist: {target}")
    try:
        ghidra, launcher = find_ghidra(args.ghidra)
    except RuntimeError as error:
        parser.error(str(error))

    output.parent.mkdir(parents=True, exist_ok=True)
    log_path = output.parent / f"{output.name}.log"
    before = sha256_file(target)
    command = [
        str(launcher),
        "PROJECT_LOCATION",
        "Minigolf",
        "-import",
        str(target),
        "-processor",
        args.processor,
        "-cspec",
        args.cspec,
        "-analysisTimeoutPerFile",
        str(args.analysis_timeout),
        "-scriptPath",
        str(ROOT / "tools" / "ghidra"),
        *(["-preScript", "EnableParameterId.java"] if args.parameter_id else []),
        "-postScript",
        "DecompileAll.java",
        str(output),
        str(args.decompile_timeout),
        "-deleteProject",
    ]
    if args.no_analysis:
        command.insert(5, "-noanalysis")
    if keep_project:
        command = [item for item in command if item != "-deleteProject"]
    if os.name == "nt":
        command = ["cmd.exe", "/d", "/c", *command]

    env = dict(os.environ)
    env["GHIDRA_HEADLESS_MAXMEM"] = args.memory
    env.setdefault("GHIDRA_MAXMEM", args.memory)
    started = datetime.now(timezone.utc)
    print("+", subprocess.list2cmdline(command))
    print(f"Ghidra log: {log_path}")
    with ExitStack() as stack:
        if keep_project:
            work = str(keep_project)
            project_location_path = keep_project / "project"
            project_location_path.mkdir(parents=True)
        else:
            work = stack.enter_context(
                tempfile.TemporaryDirectory(prefix="ghidra-work-", dir=output.parent)
            )
            project_location_path = Path(work) / "project"
            project_location_path.mkdir(parents=True)
        project_location = str(project_location_path)
        command = [project_location if item == "PROJECT_LOCATION" else item for item in command]
        with log_path.open("w", encoding="utf-8", newline="\n") as log:
            process = subprocess.Popen(
                command,
                cwd=ROOT,
                env=env,
                stdout=subprocess.PIPE,
                stderr=subprocess.STDOUT,
                text=True,
                encoding="utf-8",
                errors="replace",
            )
            assert process.stdout is not None
            for line in process.stdout:
                sys.stdout.write(line)
                log.write(line)
            return_code = process.wait()
    after = sha256_file(target)
    program_report = output / "program.json"
    run_report = {
        "started_utc": started.isoformat(),
        "finished_utc": datetime.now(timezone.utc).isoformat(),
        "target": str(target),
        "sha256_before": before,
        "sha256_after": after,
        "source_unchanged": before == after,
        "ghidra": str(ghidra),
        "return_code": return_code,
        "output": str(output),
        "log": str(log_path),
        "project_location": str(project_location_path),
        "project_retained": keep_project is not None,
    }
    run_path = output.parent / f"{output.name}-run.json"
    run_path.write_text(json.dumps(run_report, indent=2) + "\n", encoding="utf-8")
    if before != after:
        parser.exit(1, "error: source hash changed; refusing to trust the analysis\n")
    if return_code != 0 or not program_report.is_file():
        parser.exit(1, f"error: Ghidra export failed; see {log_path}\n")
    program = json.loads(program_report.read_text(encoding="utf-8"))
    if program.get("sha256", "").lower() != before:
        parser.exit(1, "error: Ghidra program hash does not match the source\n")
    print(
        f"Exported {program.get('decompiled')} functions; "
        f"{program.get('failed')} failed; report: {program_report}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
