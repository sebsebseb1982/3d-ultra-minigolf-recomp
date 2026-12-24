#!/usr/bin/env python3
"""Verify the original ISO and patched game against pinned SHA-256 hashes."""

from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))

from minigolf.release import main


if __name__ == "__main__":
    raise SystemExit(main())
