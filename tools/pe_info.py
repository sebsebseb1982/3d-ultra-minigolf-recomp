#!/usr/bin/env python3
"""Print a static PE/COFF inventory as JSON."""

from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))

from minigolf.pe_info import main


if __name__ == "__main__":
    raise SystemExit(main())
