from __future__ import annotations

from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))

from minigolf.lzo import LzoError, decompress_lzo1x

END = b"\x11\0\0"
START = b"\x15abcd"  # Four initial literals.


class LzoTests(unittest.TestCase):
    def test_every_instruction_class(self) -> None:
        near = b"\x20" + bytes(7) + b"\xe2\x0c\0"  # 2044 bytes, distance 4
        far = b"\x20" + bytes(63) + b"\xff\x0c\0"  # 16353 bytes, distance 4
        for name, stream, expected in (
            ("initial literals", START, b"abcd"),
            ("literal run", b"\x01abcd", b"abcd"),
            ("extended run", b"\0\x01" + b"x" * 19, b"x" * 19),
            ("short match", START + b"\x4d\0z", b"abcdabcz"),
            ("overlapping match", START + b"\x25\0\0", b"abcd" + b"d" * 7),
            ("two bytes", START + b"\x4d\0z\0\0", b"abcdabczzz"),
            (
                "three far bytes",
                START + near + b"\x01wxyz\0\0",
                b"abcd" * 512 + b"wxyz" + b"dab",
            ),
            (
                "distant match",
                START + far + b"\0\x0a" + b"t" * 28 + b"\x11\x04\0",
                (b"abcd" * 4090)[:16357] + b"t" * 28 + b"abc",
            ),
        ):
            with self.subTest(name):
                self.assertEqual(
                    decompress_lzo1x(stream + END, len(expected)), expected
                )

    def test_malformed_streams_are_rejected(self) -> None:
        valid = START + END
        for size in range(len(valid)):
            with self.subTest(size=size), self.assertRaises(LzoError):
                decompress_lzo1x(valid[:size], 4)
        for name, stream, size in (
            ("output overflow", valid, 3),
            ("short output", valid, 5),
            ("trailing data", valid + b"\0", 4),
            ("match before output", START + b"\x50\0" + END, 7),
            ("match beyond output", START + b"\x4c\0" + END, 6),
            ("unbounded length", bytes(4096), 16),
        ):
            with self.subTest(name), self.assertRaises(LzoError):
                decompress_lzo1x(stream, size)


if __name__ == "__main__":
    unittest.main()
