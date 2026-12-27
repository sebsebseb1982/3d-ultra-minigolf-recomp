from __future__ import annotations

from pathlib import Path
import struct
import sys
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

import make_icon  # noqa: E402


class IconTests(unittest.TestCase):
    def test_every_size_is_stored(self) -> None:
        data = (ROOT / "src" / "platform" / "icon.ico").read_bytes()
        reserved, kind, count = struct.unpack_from("<HHH", data)
        self.assertEqual((reserved, kind, count), (0, 1, len(make_icon.SIZES)))
        end = 6 + 16 * count
        for index, (size, *_) in enumerate(make_icon.SIZES):
            width, height, _, _, _, bits, length, offset = struct.unpack_from("<BBBBHHII", data, 6 + 16 * index)
            self.assertEqual((width, height, bits, offset), (size % 256, size % 256, 32, end))
            if size == make_icon.PNG_SIZE:
                self.assertEqual(struct.unpack_from(">II", data, offset + 16), (size, size))
            else:
                self.assertEqual(struct.unpack_from("<Iii", data, offset), (40, size, size * 2))
            end += length
        self.assertEqual(len(data), end)

    def test_small_picture_is_a_green_ball(self) -> None:
        pixels = make_icon.draw(16, 2, 0.24, 0.5)
        self.assertEqual(pixels[0][3], 0)
        red, green, blue, alpha = pixels[8 * 16 + 8]
        self.assertEqual(alpha, 255)
        self.assertGreater(green, max(red, blue))
        self.assertEqual(len(make_icon.make_bitmap(16, pixels)), 40 + 16 * 16 * 4 + 16 * 4)


if __name__ == "__main__":
    unittest.main()
