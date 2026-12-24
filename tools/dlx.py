#!/usr/bin/env python3
"""Inspect a DLX or explicitly extract its dialog, string and bitmap resources."""

from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))

from minigolf.dlx import main


if __name__ == "__main__":
    raise SystemExit(main())
