#!/usr/bin/env python3
"""Safely extract /MINIGOLF from an ISO without mounting it."""

from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))

from minigolf.iso_extract import main


if __name__ == "__main__":
    raise SystemExit(main())
