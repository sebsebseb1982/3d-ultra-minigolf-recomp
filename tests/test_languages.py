import tempfile
import unittest
from pathlib import Path

from tools import update_languages as languages


class LanguagesTest(unittest.TestCase):
    def test_all_languages_are_complete(self):
        english = languages.read_language(languages.ROOT / "languages/en/port.txt")
        expected = languages.program_texts(languages.ROOT / "src")
        self.assertIn("Enhancements", expected)
        expected += [key for key in english if key.startswith("@") and key != "@name"]
        files = sorted((languages.ROOT / "languages").glob("*/port.txt"))
        self.assertGreaterEqual(len(files), 2)
        for path in files:
            with self.subTest(path.parent.name):
                entries = languages.read_language(path)
                self.assertTrue(entries.get("@name"))
                self.assertEqual(languages.problems(entries, expected), [])

    def test_texts_cut_over_several_lines(self):
        with tempfile.TemporaryDirectory() as directory:
            Path(directory, "a.cpp").write_text(
                'x = tr("one "\n       "two\\n") + str("no") + tr(name);', encoding="utf-8"
            )
            self.assertEqual(languages.program_texts(Path(directory)), ["one two\\n"])

    def test_problems(self):
        entries = {"A %s": "B", "C": "\u65e5", "D": "D", "@named.1": "%s %s"}
        found = "\n".join(languages.problems(entries, ["A %s", "C", "E", "@named.1"]))
        for part in ("codes", "has no", "unknown: D", "not translated: E", "must be there once"):
            self.assertIn(part, found)


if __name__ == "__main__":
    unittest.main()
