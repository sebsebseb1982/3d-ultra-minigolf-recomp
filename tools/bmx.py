#!/usr/bin/env python3
"""Inspect, verify and export BMX-like sprite resources."""

from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))

from minigolf.bmx import main


if __name__ == "__main__":
    raise SystemExit(main())
