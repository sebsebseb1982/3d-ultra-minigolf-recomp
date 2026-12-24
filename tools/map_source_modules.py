#!/usr/bin/env python3
"""Command-line entry point for the assertion-based source map."""

from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))

from minigolf.source_map import main


if __name__ == "__main__":
    raise SystemExit(main())
