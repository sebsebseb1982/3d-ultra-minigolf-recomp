#!/usr/bin/env python3
"""Inspect a bounded BMX-like directory without decoding sprite payloads."""

from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))

from minigolf.bmx import main


if __name__ == "__main__":
    raise SystemExit(main())
