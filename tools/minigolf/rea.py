"""Local prerequisite checks and pinned REA 7.1.0 command runner."""

from __future__ import annotations

import argparse
from datetime import datetime, timezone
import json
import os
from pathlib import Path
import platform
import re
import shutil
import subprocess
import sys
from typing import Iterable

ROOT = Path(__file__).resolve().parents[2]
REA_PACKAGE = "rea-agents@7.1.0"


def version_tuple(version: str) -> tuple[int, int, int]:
    match = re.search(r"(\d+)(?:\.(\d+))?(?:\.(\d+))?", version)
    if not match:
        raise ValueError(f"Cannot parse version: {version}")
    return tuple(int(match.group(index) or 0) for index in (1, 2, 3))  # type: ignore[return-value]


def host_architecture() -> str:
    """Return the OS architecture, including the WOW64 architecture when present."""
    return (
        os.environ.get("PROCESSOR_ARCHITEW6432")
        or os.environ.get("PROCESSOR_ARCHITECTURE")
        or platform.machine()
        or "unknown"
    )


def architecture_supported(architecture: str) -> bool:
    normalized = architecture.strip().lower().replace("_", "-")
    return normalized in {
        "64bit",
        "64-bit",
        "amd64",
        "x64",
        "x86-64",
        "arm64",
        "aarch64",
        "ia64",
        "ppc64",
        "ppc64le",
        "riscv64",
        "s390x",
        "sparc64",
    }


def find_java_tool(tool: str) -> str | None:
    """Find a Java tool in JAVA_HOME first, then on PATH."""
    executable = tool + (".exe" if os.name == "nt" else "")
    if os.environ.get("JAVA_HOME"):
        candidate = Path(os.environ["JAVA_HOME"]) / "bin" / executable
        if candidate.is_file():
            return str(candidate)
    return shutil.which(tool)


def node_supported(version: str) -> bool:
    parsed = version_tuple(version)
    major = parsed[0]
    return (
        (major == 22 and parsed >= (22, 23, 4))
        or (major == 24 and parsed >= (24, 22, 1))
        or (major == 26 and parsed >= (26, 12, 1))
    )


def ghidra_supported(version: str) -> bool:
    parsed = version_tuple(version)
    return parsed[0] == 12 and parsed >= (12, 2, 0)


def read_ghidra_properties(install: Path) -> dict[str, str]:
    properties: dict[str, str] = {}
    path = install / "Ghidra" / "application.properties"
    for line in path.read_text(encoding="utf-8").splitlines():
        if line and not line.startswith("#") and "=" in line:
            key, value = line.split("=", 1)
            properties[key] = value
    return properties


def find_ghidra(explicit: str | None) -> Path | None:
    candidates = []
    if explicit:
        candidates.append(Path(explicit))
    if os.environ.get("GHIDRA_INSTALL_DIR"):
        candidates.append(Path(os.environ["GHIDRA_INSTALL_DIR"]))
    if os.name == "nt":
        candidates.extend(Path("C:/Tools").glob("ghidra_*_PUBLIC"))
    else:
        candidates.extend(Path("/opt").glob("ghidra*"))
    for candidate in candidates:
        if (candidate / "Ghidra" / "application.properties").is_file():
            return candidate.resolve()
    return None


def command_version(command: list[str]) -> str:
    result = subprocess.run(command, capture_output=True, text=True, check=False)
    output = result.stdout + result.stderr
    match = re.search(r"v?(\d+\.\d+\.\d+)", output)
    if result.returncode != 0 or not match:
        raise RuntimeError(f"Cannot determine version with {command}: {output.strip()}")
    return match.group(1)


def java_acceptable(version: str, properties: dict[str, str]) -> bool:
    # Ghidra expresses these bounds as Java major versions, not patch releases.
    major = version_tuple(version)[0]
    minimum = properties.get("application.java.min", "").strip()
    maximum = properties.get("application.java.max", "").strip()
    if minimum and major < version_tuple(minimum)[0]:
        return False
    if maximum and major > version_tuple(maximum)[0]:
        return False
    return True


def doctor(ghidra_arg: str | None) -> dict[str, object]:
    checks: list[dict[str, object]] = []
    architecture = host_architecture()
    checks.append({
        "name": "architecture",
        "architecture": architecture,
        "ok": architecture_supported(architecture),
        "required": "64-bit operating system",
    })
    try:
        node = command_version(["node", "--version"])
        checks.append({"name": "node", "version": node, "ok": node_supported(node), "required": "22.23.4+, 24.22.1+, or 26.12.1+"})
    except (OSError, RuntimeError) as error:
        node = None
        checks.append({"name": "node", "ok": False, "error": str(error)})
    install = find_ghidra(ghidra_arg)
    properties: dict[str, str] = {}
    if install is None:
        checks.append({"name": "ghidra", "ok": False, "error": "Installation not found"})
    else:
        properties = read_ghidra_properties(install)
        version = properties.get("application.version", "unknown")
        checks.append({
            "name": "ghidra",
            "path": str(install),
            "version": version,
            "ok": ghidra_supported(version),
            "required": "12.x >= 12.2 for REA 7.1.0 Windows P0",
        })
    java_executable = find_java_tool("java")
    javac_executable = find_java_tool("javac")
    if not java_executable:
        checks.append({"name": "java", "ok": False, "error": "Java not found"})
    else:
        try:
            java = command_version([java_executable, "-version"])
            acceptable = java_acceptable(java, properties) if properties else False
            checks.append({
                "name": "java",
                "path": java_executable,
                "version": java,
                "ok": acceptable,
                "required": properties or "Ghidra properties unavailable",
            })
        except (OSError, RuntimeError, ValueError) as error:
            checks.append({"name": "java", "ok": False, "error": str(error)})
    missing_jdk_tools = [
        tool
        for tool, executable in (("java", java_executable), ("javac", javac_executable))
        if not executable
    ]
    jdk_check: dict[str, object] = {
        "name": "jdk",
        "ok": not missing_jdk_tools,
        "required": "Full JDK with java and javac available",
    }
    if javac_executable:
        jdk_check["path"] = javac_executable
    if missing_jdk_tools:
        jdk_check["error"] = f"Missing {', '.join(missing_jdk_tools)}; full JDK required"
    checks.append(jdk_check)
    return {
        "generated_utc": datetime.now(timezone.utc).isoformat(),
        "rea_package": REA_PACKAGE,
        "platform": sys.platform,
        "architecture": architecture,
        "status": "ok" if all(check["ok"] for check in checks) else "blocked",
        "checks": checks,
        "notice": "Direct Ghidra export is independent of these REA provider requirements",
    }


def run_rea(arguments: list[str], ghidra_arg: str | None = None) -> int:
    report = doctor(ghidra_arg)
    if report.get("status") != "ok":
        blocked: list[str] = []
        checks = report.get("checks")
        if isinstance(checks, list):
            for check in checks:
                if isinstance(check, dict) and not check.get("ok", False):
                    name = str(check.get("name", "unknown"))
                    error = check.get("error")
                    blocked.append(f"{name}: {error}" if error else name)
        detail = "; ".join(blocked) or "unknown prerequisite"
        raise RuntimeError(f"REA prerequisites blocked ({detail}); run tools/rea.py doctor for details")
    executable = "npx.cmd" if os.name == "nt" else "npx"
    npx = shutil.which(executable)
    if not npx:
        raise RuntimeError("npx not found")
    cache = ROOT / ".tools" / "npm-cache"
    cache.mkdir(parents=True, exist_ok=True)
    env = dict(os.environ, npm_config_cache=str(cache), REA_ANALYSIS_PROVIDER="ghidra")
    env.setdefault("REA_GHIDRA_STARTUP_TIMEOUT_MS", "1800000")
    return subprocess.run([npx, "-y", REA_PACKAGE, *arguments], env=env, check=False).returncode


def main(argv: Iterable[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    subparsers = parser.add_subparsers(dest="command", required=True)
    doctor_parser = subparsers.add_parser("doctor")
    doctor_parser.add_argument("--ghidra")
    doctor_parser.add_argument("--output", type=Path)
    doctor_parser.add_argument("--execute", action="store_true", help="Also run REA's own doctor if local checks pass")
    run_parser = subparsers.add_parser("run")
    run_parser.add_argument("arguments", nargs=argparse.REMAINDER)
    args = parser.parse_args(argv)
    try:
        if args.command == "doctor":
            report = doctor(args.ghidra)
            encoded = json.dumps(report, indent=2, ensure_ascii=False) + "\n"
            if args.output:
                args.output.parent.mkdir(parents=True, exist_ok=True)
                args.output.write_text(encoded, encoding="utf-8", newline="\n")
            else:
                sys.stdout.write(encoded)
            for check in report["checks"]:  # type: ignore[index]
                print(f"{check['name']}: {'ok' if check['ok'] else 'BLOCKED'}")
            if args.execute and report["status"] == "ok":
                return run_rea(["doctor", "--provider", "ghidra", "--json"], args.ghidra)
            return 0 if report["status"] == "ok" else 1
        return run_rea(args.arguments)
    except (OSError, RuntimeError, ValueError) as error:
        print(f"error: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
