from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))

from minigolf.strings import extract_strings


class StringTests(unittest.TestCase):
    def test_ascii_offsets_and_minimum(self) -> None:
        records = list(extract_strings(b"\x00abc\x00defgh\x00", minimum=4))
        self.assertEqual(records, [{"offset": 5, "kind": "ascii", "text": "defgh"}])

    def test_utf16le(self) -> None:
        records = list(extract_strings("ABC".encode("utf-16le"), minimum=2, utf16=True))
        self.assertEqual(records[0]["text"], "ABC")
        self.assertEqual(records[0]["kind"], "utf16le")

    def test_rejects_invalid_minimum(self) -> None:
        with self.assertRaises(ValueError):
            list(extract_strings(b"abc", minimum=0))


if __name__ == "__main__":
    unittest.main()
