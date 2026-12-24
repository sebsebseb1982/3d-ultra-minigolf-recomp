from __future__ import annotations

from pathlib import Path
import struct
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))

from minigolf.palette import (
    PaletteError,
    course_palette,
    load_exe_palette,
    parse_riff_palette,
)

EXE = Path(__file__).resolve().parents[1] / "patched-game-1.1" / "MINIGOLF-v1.1.EXE"


def entries(blue: int) -> bytes:
    return b"".join(bytes([index, 255 - index, blue, 4]) for index in range(256))


def riff(colors: bytes) -> bytes:
    return (
        struct.pack("<4sI4s4sIHH", b"RIFF", 1040, b"PAL ", b"data", 1028, 0x300, 256)
        + colors
    )


class PaletteTests(unittest.TestCase):
    def test_riff_palette_drops_flags(self) -> None:
        palette = parse_riff_palette(riff(entries(7)))
        self.assertEqual(len(palette), 768)
        self.assertEqual(palette[30:33], bytes([10, 245, 7]))

    def test_malformed_palettes_are_rejected(self) -> None:
        valid = riff(entries(0))
        for data in (b"", valid[:-1], b"RIFX" + valid[4:], valid[:4] + b"\0" + valid[5:]):
            with self.subTest(size=len(data)), self.assertRaises(PaletteError):
                parse_riff_palette(data)
        base = parse_riff_palette(valid)
        for base_colors, rmp in ((base, bytes(2303)), (base[:-1], bytes(2304))):
            with self.assertRaises(PaletteError):
                course_palette(base_colors, rmp)

    def test_course_colors_replace_only_entries_45_to_245(self) -> None:
        base = parse_riff_palette(riff(entries(1)))
        result = course_palette(base, bytes(5 * 256) + entries(2))
        blues = result[2::3]
        self.assertEqual(blues, b"\1" * 45 + b"\2" * 201 + b"\1" * 10)

    @unittest.skipUnless(EXE.is_file(), "real PE fixture is unavailable")
    def test_real_executable_palettes(self) -> None:
        palette = load_exe_palette(EXE, "minigolf")
        self.assertEqual(palette[30:33], b"\xff\xff\xff")
        with self.assertRaisesRegex(PaletteError, "MASTER"):
            load_exe_palette(EXE, "ABSENT")


if __name__ == "__main__":
    unittest.main()
