#!/usr/bin/env python3
"""List, verify, or safely extract a Sierra RBX archive."""

from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))

from minigolf.rbx import main


if __name__ == "__main__":
    raise SystemExit(main())
