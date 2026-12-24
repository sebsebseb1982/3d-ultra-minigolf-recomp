#!/usr/bin/env python3
"""Inspect Sierra WAX files or convert them to non-destructive PCM16 WAV outputs."""

from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))

from minigolf.wax import main


if __name__ == "__main__":
    raise SystemExit(main())
