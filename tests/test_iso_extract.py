from __future__ import annotations

from io import BytesIO
import hashlib
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))

from minigolf import iso_extract as iso_extract_module
from minigolf.iso_extract import (
    MANIFEST_FILENAME,
    IsoExtractError,
    extract_minigolf,
    normalize_stored_path,
    safe_relative,
)

try:
    import pycdlib
except ImportError:
    pycdlib = None


@unittest.skipIf(pycdlib is None, "pycdlib not installed")
class IsoExtractTests(unittest.TestCase):
    def make_iso(
        self,
        path: Path,
        *,
        joliet: bool = False,
        files: list[tuple[str, str, bytes]] | None = None,
    ) -> None:
        """Make a tiny ISO; file tuples are (ISO name, Joliet name, data)."""
        if files is None:
            files = [
                ("MINIGOLF.EXE;1", "MINIGOLF.EXE;1", b"exe"),
                ("DATA/MAIN.RBX;1", "DATA/MAIN.RBX;1", b"rbx-data"),
            ]
        iso = pycdlib.PyCdlib()
        iso.new(interchange_level=3, joliet=3 if joliet else None)
        try:
            for directory in ("/MINIGOLF", "/MINIGOLF/DATA", "/DIRECTX"):
                kwargs = {"iso_path": directory}
                if joliet:
                    kwargs["joliet_path"] = directory
                iso.add_directory(**kwargs)
            for iso_name, joliet_name, contents in files:
                kwargs = {"iso_path": "/MINIGOLF/" + iso_name}
                if joliet:
                    kwargs["joliet_path"] = "/MINIGOLF/" + joliet_name
                iso.add_fp(BytesIO(contents), len(contents), **kwargs)
            kwargs = {"iso_path": "/DIRECTX/DDRAW.DLL;1"}
            if joliet:
                kwargs["joliet_path"] = "/DIRECTX/DDRAW.DLL;1"
            iso.add_fp(BytesIO(b"redist"), 6, **kwargs)
            iso.write(str(path))
        finally:
            iso.close()

    def test_extracts_only_game_directory_atomically(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            image = root / "game.iso"
            self.make_iso(image)
            before = image.read_bytes()
            report = extract_minigolf(image, root / "out")
            self.assertEqual(report["file_count"], 2)
            self.assertEqual((root / "out" / "MINIGOLF.EXE").read_bytes(), b"exe")
            self.assertEqual((root / "out" / "DATA" / "MAIN.RBX").read_bytes(), b"rbx-data")
            self.assertFalse((root / "out" / "DIRECTX").exists())
            self.assertTrue((root / "out" / MANIFEST_FILENAME).is_file())
            files = {item["path"]: item for item in report["files"]}
            self.assertEqual(
                files["MINIGOLF.EXE"]["sha256"], hashlib.sha256(b"exe").hexdigest()
            )
            self.assertEqual(image.read_bytes(), before)

    def test_existing_output_is_not_overwritten(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            image = root / "game.iso"
            self.make_iso(image)
            output = root / "out"
            output.mkdir()
            sentinel = output / "sentinel"
            sentinel.write_text("keep", encoding="utf-8")
            with self.assertRaises(FileExistsError):
                extract_minigolf(image, output)
            self.assertEqual(sentinel.read_text(encoding="utf-8"), "keep")

    def test_byte_limit(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            image = root / "game.iso"
            self.make_iso(image)
            with self.assertRaisesRegex(IsoExtractError, "limits"):
                extract_minigolf(image, root / "out", max_bytes=2)
            self.assertFalse(os.path.lexists(root / "out"))

    def test_manifest_collision_is_rejected_before_extraction(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            image = root / "game.iso"
            self.make_iso(
                image,
                joliet=True,
                files=[("MANIFEST.JSON;1", MANIFEST_FILENAME, b"original")],
            )
            before = image.read_bytes()
            with mock.patch("minigolf.iso_extract._copy_stream") as copy_stream:
                with self.assertRaisesRegex(
                    IsoExtractError, "reserved.*" + MANIFEST_FILENAME
                ):
                    extract_minigolf(image, root / "out")
            copy_stream.assert_not_called()
            self.assertFalse(os.path.lexists(root / "out"))
            self.assertEqual(image.read_bytes(), before)

    def test_normalized_collision_is_rejected_before_extraction(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            image = root / "game.iso"
            self.make_iso(
                image,
                files=[
                    ("DUP.TXT;1", "DUP.TXT;1", b"one"),
                    ("DUP.TXT;2", "DUP.TXT;2", b"two"),
                ],
            )
            before = image.read_bytes()
            with mock.patch("minigolf.iso_extract._copy_stream") as copy_stream:
                with self.assertRaisesRegex(IsoExtractError, "collision after normalization"):
                    extract_minigolf(image, root / "out")
            copy_stream.assert_not_called()
            self.assertFalse(os.path.lexists(root / "out"))
            self.assertEqual(image.read_bytes(), before)

    def test_joliet_semicolon_suffix_is_a_real_filename(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            image = root / "game.iso"
            self.make_iso(
                image,
                joliet=True,
                files=[
                    ("SEMI1.TXT;1", "SEMI;1", b"one"),
                    ("SEMI2.TXT;1", "SEMI", b"two"),
                ],
            )
            before = image.read_bytes()
            report = extract_minigolf(image, root / "out")
            self.assertEqual(report["namespace"], "joliet")
            self.assertEqual(report["file_count"], 2)
            self.assertEqual((root / "out" / "SEMI;1").read_bytes(), b"one")
            self.assertEqual((root / "out" / "SEMI").read_bytes(), b"two")
            self.assertEqual(image.read_bytes(), before)

    def test_broken_output_symlink_is_rejected(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            image = root / "game.iso"
            self.make_iso(image)
            output = root / "out"
            target = root / "target"
            try:
                output.symlink_to(target, target_is_directory=True)
            except (NotImplementedError, OSError) as error:
                self.skipTest(f"symlink creation unavailable (privileges required): {error}")
            before = image.read_bytes()
            with self.assertRaises(FileExistsError):
                extract_minigolf(image, output)
            self.assertTrue(output.is_symlink())
            self.assertFalse(os.path.lexists(target))
            self.assertEqual(image.read_bytes(), before)


class OutputPathTests(unittest.TestCase):
    def test_lexists_is_checked_on_original_before_resolution(self) -> None:
        original = Path("relative-output")
        with mock.patch("minigolf.iso_extract.os.path.lexists", return_value=True) as lexists:
            with mock.patch.object(
                Path, "resolve", side_effect=AssertionError("Path.resolve must not be called")
            ):
                with self.assertRaises(FileExistsError):
                    extract_minigolf(Path("unused.iso"), original)
        lexists.assert_called_once_with(original)

    @unittest.skipUnless(
        os.name == "nt" or sys.platform.startswith("linux") or sys.platform == "darwin",
        "native no-replace publication is unavailable on this platform",
    )
    def test_no_replace_publication_handles_a_stale_existence_check(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            source = root / "source"
            destination = root / "destination"
            source.mkdir()
            (source / "new").write_text("new", encoding="utf-8")
            destination.mkdir()
            sentinel = destination / "sentinel"
            sentinel.write_text("keep", encoding="utf-8")
            # Simulate a competitor creating the destination after the check.
            with mock.patch("minigolf.iso_extract.os.path.lexists", return_value=False):
                with self.assertRaises(FileExistsError):
                    iso_extract_module._publish_no_replace(source, destination)
            self.assertEqual(sentinel.read_text(encoding="utf-8"), "keep")
            self.assertEqual((source / "new").read_text(encoding="utf-8"), "new")
            self.assertFalse((destination / "new").exists())


class PathTests(unittest.TestCase):
    def test_normalizes_iso_version_only_in_iso_namespace(self) -> None:
        path = "/MINIGOLF/DATA/MAIN.RBX;1"
        self.assertEqual(normalize_stored_path(path), "MINIGOLF/DATA/MAIN.RBX")
        self.assertEqual(
            normalize_stored_path(path, "joliet_path"), "MINIGOLF/DATA/MAIN.RBX;1"
        )
        self.assertEqual(
            safe_relative(path, "MINIGOLF", False, "joliet_path"),
            Path("DATA/MAIN.RBX;1"),
        )

    def test_rejects_traversal_and_absolute_output(self) -> None:
        for path in ("/MINIGOLF/../SECRET", "/MINIGOLF//BAD", "/MINIGOLF/C:/BAD"):
            with self.subTest(path=path), self.assertRaises(IsoExtractError):
                normalize_stored_path(path)
        with self.assertRaises(IsoExtractError):
            safe_relative("/OTHER/FILE", "MINIGOLF", False)


if __name__ == "__main__":
    unittest.main()
