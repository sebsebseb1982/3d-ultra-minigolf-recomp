#!/usr/bin/env python3
"""Fail when Python test/analysis dependencies are missing or versioned incorrectly."""

from __future__ import annotations

import importlib
import importlib.metadata
import sys

REQUIRED = {
    "pefile": "pefile==2024.8.26",
    "capstone": "capstone==5.0.9",
    "pycdlib": "pycdlib==1.23.0",
    "elftools": "pyelftools==0.33",
}


def main() -> int:
    failures: list[str] = []
    for module_name, requirement in REQUIRED.items():
        distribution = requirement.split("==", 1)[0]
        expected = requirement.split("==", 1)[1]
        try:
            importlib.import_module(module_name)
            actual = importlib.metadata.version(distribution)
            if actual != expected:
                failures.append(f"{distribution}: expected {expected}, found {actual}")
            else:
                print(f"ok {distribution}=={actual}")
        except (ImportError, importlib.metadata.PackageNotFoundError) as error:
            failures.append(f"{requirement}: {error}")
    if failures:
        for failure in failures:
            print(f"error: {failure}", file=sys.stderr)
        print("Install tools/requirements-analysis.txt and tools/requirements-portmaster.txt", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
