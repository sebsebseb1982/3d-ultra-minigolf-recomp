from __future__ import annotations

import hashlib
from pathlib import Path
import sys
import unittest
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))

from minigolf import release


def inventory(files: dict[str, str], **extra: object) -> dict[str, object]:
    return {
        "files": [
            {"path": path, "sha256": digest, "size": 1} for path, digest in files.items()
        ],
        **extra,
    }


class VerifyReleaseTests(unittest.TestCase):
    def verify(self, french_files: dict[str, str] | None) -> dict[str, object]:
        images = {
            Path("en.iso"): inventory(release.ISO_FILES, iso_sha256=release.ISO_SHA256),
            Path("fr.iso"): inventory(french_files or {}),
        }
        with (
            mock.patch.object(
                release, "inventory_iso", side_effect=lambda path, **_: images[path]
            ),
            mock.patch.object(
                release,
                "inventory_directory",
                return_value=inventory(release.PATCHED_FILES),
            ),
        ):
            return release.verify_release(
                Path("en.iso"),
                Path("patched"),
                None if french_files is None else Path("fr.iso"),
            )

    def test_french_cd_is_optional(self) -> None:
        report = self.verify(None)
        self.assertEqual(report["status"], "ok")
        self.assertNotIn("french", {check["source"] for check in report["checks"]})

    def test_french_files_are_checked(self) -> None:
        self.assertEqual(self.verify(release.FRENCH_ISO_FILES)["status"], "ok")
        other = dict(release.FRENCH_ISO_FILES)
        other["MINIGOLF/MINIGOLF.EXE"] = hashlib.sha256(b"other").hexdigest()
        self.assertEqual(self.verify(other)["status"], "failed")
        self.assertEqual(self.verify({})["status"], "failed")


if __name__ == "__main__":
    unittest.main()
