#!/usr/bin/env python3
"""Inventory RBX resources read-only, with an optional explicit JSON report."""

from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))

from minigolf.resources import main


if __name__ == "__main__":
    raise SystemExit(main())
