from __future__ import annotations

import hashlib
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))

from minigolf.pe_info import _read_snapshot, inspect_pe


class SnapshotTests(unittest.TestCase):
    def test_size_limit_is_checked_before_pe_parsing(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            path = Path(temporary) / "small.exe"
            path.write_bytes(b"MZ" + bytes(30))
            with self.assertRaisesRegex(ValueError, "safety limit"):
                inspect_pe(path, max_file_size=8)

    def test_snapshot_rejects_nonpositive_limit(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            path = Path(temporary) / "file.bin"
            path.write_bytes(b"abc")
            with self.assertRaises(ValueError):
                _read_snapshot(path, 0)

    def test_snapshot_reads_exact_bytes(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            path = Path(temporary) / "file.bin"
            payload = bytes(range(256)) * 8192
            path.write_bytes(payload)
            self.assertEqual(_read_snapshot(path, len(payload)), payload)
            with self.assertRaisesRegex(ValueError, "safety limit"):
                _read_snapshot(path, len(payload) - 1)


REAL_PE = Path(__file__).resolve().parents[1] / "patched-game-1.1" / "MINIGOLF-v1.1.EXE"


@unittest.skipUnless(REAL_PE.is_file(), "real PE fixture is unavailable")
class RealPeTests(unittest.TestCase):
    def test_hash_and_size_come_from_same_snapshot(self) -> None:
        report = inspect_pe(REAL_PE)
        data = REAL_PE.read_bytes()
        self.assertEqual(report["size"], len(data))
        self.assertEqual(report["sha256"], hashlib.sha256(data).hexdigest())
        self.assertEqual(report["machine"], 0x14C)


if __name__ == "__main__":
    unittest.main()
