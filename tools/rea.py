#!/usr/bin/env python3
"""Check or invoke the pinned REA analysis toolchain."""

from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))

from minigolf.rea import main


if __name__ == "__main__":
    raise SystemExit(main())
