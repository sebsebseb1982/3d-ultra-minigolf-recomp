#!/usr/bin/env python3
"""Extract strings from a binary without executing it."""

from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))

from minigolf.strings import main


if __name__ == "__main__":
    raise SystemExit(main())
