from __future__ import annotations

from contextlib import redirect_stdout
import hashlib
import io
import json
import os
import struct
import sys
from pathlib import Path
import tempfile
import unittest
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))

from minigolf import rbx as rbx_module
from minigolf.rbx import MAGIC, RbxArchive, RbxError, main


def build_archive(
    entries: list[tuple[bytes, int, int]],
    *,
    declared_count: int | None = None,
    file_size: int | None = None,
) -> bytes:
    """Build an archive from (raw name, absolute record offset, data size)."""
    directory_size = 8 + len(entries) * 16
    count = len(entries) if declared_count is None else declared_count
    if file_size is None:
        file_size = max(
            [directory_size] + [offset + 4 + size for _, offset, size in entries]
        )
    data = bytearray(file_size)
    data[:4] = MAGIC
    struct.pack_into("<I", data, 4, count)
    for index, (name, offset, size) in enumerate(entries):
        if len(name) > 12:
            raise ValueError("Synthetic RBX names must fit in 12 bytes")
        directory_offset = 8 + index * 16
        data[directory_offset : directory_offset + 12] = name.ljust(12, b"\0")
        struct.pack_into("<I", data, directory_offset + 12, offset)
        # Invalid offsets inside the directory or beyond EOF must remain invalid
        # instead of being accidentally repaired by this test helper.
        if offset >= directory_size and offset + 4 <= file_size:
            struct.pack_into("<I", data, offset, size)
    return bytes(data)


def contiguous_archive(
    entries: list[tuple[bytes, bytes]], *, trailing: bytes = b""
) -> bytes:
    offset = 8 + len(entries) * 16
    records: list[tuple[bytes, int, int]] = []
    for name, payload in entries:
        records.append((name, offset, len(payload)))
        offset += 4 + len(payload)
    data = bytearray(build_archive(records, file_size=offset))
    for (_, payload), (_, record_offset, _) in zip(entries, records):
        data[record_offset + 4 : record_offset + 4 + len(payload)] = payload
    return bytes(data) + trailing


class RbxTests(unittest.TestCase):
    def write(self, directory: str | Path, data: bytes) -> Path:
        path = Path(directory) / "test.rbx"
        path.write_bytes(data)
        return path

    def test_reads_cp1252_entries_and_preserves_raw_names(self) -> None:
        data = contiguous_archive(
            [(b"ONE.RAW", b"abc"), (b"CAF\xc9.WAX", b"defg")]
        )
        with tempfile.TemporaryDirectory() as temporary:
            with RbxArchive(self.write(temporary, data), strict=True) as archive:
                self.assertEqual(
                    [entry.name for entry in archive.entries],
                    ["ONE.RAW", "CAFÉ.WAX"],
                )
                self.assertEqual(archive.entries[0].raw_name, b"ONE.RAW\0\0\0\0\0")
                self.assertEqual(archive.entries[1].raw_name, b"CAF\xc9.WAX\0\0\0\0")
                self.assertEqual(archive.read_entry(archive.entries[0]), b"abc")
                self.assertEqual(archive.read_entry(archive.entries[1]), b"defg")

    def test_rejects_bad_magic(self) -> None:
        data = bytearray(contiguous_archive([]))
        data[:4] = b"NOPE"
        with tempfile.TemporaryDirectory() as temporary:
            path = self.write(temporary, bytes(data))
            with self.assertRaisesRegex(RbxError, "magic"):
                RbxArchive(path).close()

    def test_rejects_truncated_header(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            path = self.write(temporary, MAGIC + b"\0")
            with self.assertRaisesRegex(RbxError, "Truncated RBX header"):
                RbxArchive(path).close()

    def test_rejects_truncated_directory(self) -> None:
        data = build_archive([], declared_count=2, file_size=8)
        with tempfile.TemporaryDirectory() as temporary:
            with self.assertRaisesRegex(RbxError, "truncated"):
                RbxArchive(self.write(temporary, data)).close()

    def test_rejects_excessive_count_before_directory_allocation(self) -> None:
        data = build_archive(
            [], declared_count=rbx_module.MAX_ENTRIES + 1, file_size=8
        )
        with tempfile.TemporaryDirectory() as temporary:
            with self.assertRaisesRegex(RbxError, "Too many RBX entries"):
                RbxArchive(self.write(temporary, data)).close()

    def test_rejects_offset_inside_directory(self) -> None:
        data = build_archive([(b"BAD.RAW", 8, 3)], file_size=32)
        with tempfile.TemporaryDirectory() as temporary:
            with self.assertRaisesRegex(RbxError, "Invalid offset"):
                RbxArchive(self.write(temporary, data)).close()

    def test_rejects_uint32_offset_without_wrapping(self) -> None:
        data = build_archive(
            [(b"BAD.RAW", 0xFFFFFFFF, 0)], file_size=32
        )
        with tempfile.TemporaryDirectory() as temporary:
            with self.assertRaisesRegex(RbxError, "Invalid offset"):
                RbxArchive(self.write(temporary, data)).close()

    def test_rejects_uint32_size_without_wrapping(self) -> None:
        data = build_archive(
            [(b"BAD.RAW", 24, 0xFFFFFFFF)], file_size=28
        )
        with tempfile.TemporaryDirectory() as temporary:
            with self.assertRaisesRegex(RbxError, "exceeds EOF"):
                RbxArchive(self.write(temporary, data)).close()

    def test_read_allocation_limit_does_not_limit_streaming_hash(self) -> None:
        data = contiguous_archive([(b"ONE.RAW", b"abc")])
        with tempfile.TemporaryDirectory() as temporary:
            with RbxArchive(self.write(temporary, data)) as archive:
                entry = archive.entries[0]
                with mock.patch.object(rbx_module, "MAX_ALLOCATION_SIZE", 2):
                    with self.assertRaisesRegex(RbxError, "allocat"):
                        archive.read_entry(entry)
                    with mock.patch.object(rbx_module, "CHUNK_SIZE", 2):
                        self.assertEqual(
                            archive.hash_entry(entry),
                            hashlib.sha256(b"abc").hexdigest(),
                        )

    def test_rejects_undefined_cp1252_bytes(self) -> None:
        data = contiguous_archive([(b"BAD\x81.RAW", b"abc")])
        with tempfile.TemporaryDirectory() as temporary:
            with self.assertRaisesRegex(RbxError, "CP1252"):
                RbxArchive(self.write(temporary, data)).close()

    def test_rejects_nonzero_filename_padding(self) -> None:
        data = contiguous_archive([(b"ONE.RAW\0X", b"abc")])
        with tempfile.TemporaryDirectory() as temporary:
            with self.assertRaisesRegex(RbxError, "padding"):
                RbxArchive(self.write(temporary, data)).close()

    def test_rejects_empty_filename(self) -> None:
        data = contiguous_archive([(b"", b"abc")])
        with tempfile.TemporaryDirectory() as temporary:
            with self.assertRaisesRegex(RbxError, "Empty filename"):
                RbxArchive(self.write(temporary, data)).close()

    def test_rejects_traversal_ads_and_windows_path_names(self) -> None:
        names = (
            b"../BAD",
            b"/BAD",
            b"A\\B",
            b"C:BAD",
            b"FILE:ADS",
            b"..",
            b"NAME.",
            b"NAME ",
            b"BAD?.RAW",
            b"BAD\x7f.RAW",
        )
        for name in names:
            with self.subTest(name=name), tempfile.TemporaryDirectory() as temporary:
                data = contiguous_archive([(name, b"abc")])
                with self.assertRaisesRegex(RbxError, "Unsafe"):
                    RbxArchive(self.write(temporary, data)).close()

    def test_rejects_dos_reserved_names(self) -> None:
        names = (b"CON", b"nul.txt", b"COM1.RAW", b"LPT9", b"CON .RAW", b"COM\xb9.RAW")
        for name in names:
            with self.subTest(name=name), tempfile.TemporaryDirectory() as temporary:
                data = contiguous_archive([(name, b"abc")])
                with self.assertRaisesRegex(RbxError, "DOS-reserved"):
                    RbxArchive(self.write(temporary, data)).close()

    def test_rejects_case_insensitive_duplicates(self) -> None:
        data = contiguous_archive(
            [(b"CAF\xc9.RAW", b"a"), (b"caf\xe9.raw", b"b")]
        )
        with tempfile.TemporaryDirectory() as temporary:
            with self.assertRaisesRegex(RbxError, "Duplicate"):
                RbxArchive(self.write(temporary, data)).close()

    def test_rejects_duplicate_offsets(self) -> None:
        data = build_archive(
            [(b"ONE.RAW", 40, 1), (b"TWO.RAW", 40, 1)], file_size=45
        )
        with tempfile.TemporaryDirectory() as temporary:
            with self.assertRaisesRegex(RbxError, "Duplicate RBX offset"):
                RbxArchive(self.write(temporary, data)).close()

    def test_rejects_overlapping_payload_intervals(self) -> None:
        # The second size field lies inside the first entry's data interval.
        data = build_archive(
            [(b"ONE.RAW", 40, 10), (b"TWO.RAW", 48, 1)], file_size=60
        )
        with tempfile.TemporaryDirectory() as temporary:
            with self.assertRaisesRegex(RbxError, "overlap"):
                RbxArchive(self.write(temporary, data)).close()

    def test_nonstrict_allows_gaps_and_tail_but_strict_rejects_gap(self) -> None:
        data = build_archive(
            [(b"ONE.RAW", 40, 3), (b"TWO.RAW", 50, 1)], file_size=60
        )
        with tempfile.TemporaryDirectory() as temporary:
            path = self.write(temporary, data)
            with RbxArchive(path) as archive:
                self.assertEqual(len(archive.entries), 2)
            with self.assertRaisesRegex(RbxError, "gap"):
                RbxArchive(path, strict=True).close()

    def test_strict_rejects_trailing_data(self) -> None:
        data = contiguous_archive([(b"ONE.RAW", b"abc")], trailing=b"JUNK")
        with tempfile.TemporaryDirectory() as temporary:
            path = self.write(temporary, data)
            with RbxArchive(path) as archive:
                self.assertEqual(len(archive.entries), 1)
            with self.assertRaisesRegex(RbxError, "trailing"):
                RbxArchive(path, strict=True).close()

    def test_strict_uses_physical_order_not_directory_order(self) -> None:
        data = build_archive(
            [(b"TWO.RAW", 47, 1), (b"ONE.RAW", 40, 3)], file_size=52
        )
        with tempfile.TemporaryDirectory() as temporary:
            with RbxArchive(self.write(temporary, data), strict=True) as archive:
                self.assertEqual(
                    [entry.name for entry in archive.entries], ["TWO.RAW", "ONE.RAW"]
                )

    def test_extracts_without_overwrite_and_cleans_temporaries(self) -> None:
        data = contiguous_archive([(b"ONE.RAW", b"abc")])
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            with RbxArchive(self.write(root, data)) as archive:
                output = root / "out"
                archive.extract(output)
                self.assertEqual((output / "ONE.RAW").read_bytes(), b"abc")
                with self.assertRaises(FileExistsError):
                    archive.extract(output)
                archive.extract(output, overwrite=True)
                self.assertEqual((output / "ONE.RAW").read_bytes(), b"abc")
                self.assertEqual([path.name for path in output.iterdir()], ["ONE.RAW"])

    def test_extract_retries_an_exclusive_temporary_collision(self) -> None:
        data = contiguous_archive([(b"ONE.RAW", b"abc")])
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            output = root / "out"
            output.mkdir()
            collision = output / f".ONE.RAW.{os.getpid()}.collision.tmp"
            collision.write_bytes(b"do not overwrite")

            with mock.patch(
                "minigolf.rbx.secrets.token_hex",
                side_effect=["collision", "safe"],
            ):
                with RbxArchive(self.write(root, data)) as archive:
                    archive.extract(output)

            self.assertEqual(collision.read_bytes(), b"do not overwrite")
            self.assertEqual((output / "ONE.RAW").read_bytes(), b"abc")
            self.assertEqual(
                {path.name for path in output.iterdir()},
                {collision.name, "ONE.RAW"},
            )

    def test_extract_does_not_follow_a_temporary_symlink(self) -> None:
        data = contiguous_archive([(b"ONE.RAW", b"abc")])
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            output = root / "out"
            output.mkdir()
            victim = root / "victim.bin"
            victim.write_bytes(b"unchanged")
            collision = output / f".ONE.RAW.{os.getpid()}.collision.tmp"
            try:
                collision.symlink_to(victim)
            except OSError as error:
                self.skipTest(f"Symlinks are unavailable: {error}")

            with mock.patch(
                "minigolf.rbx.secrets.token_hex",
                side_effect=["collision", "safe"],
            ):
                with RbxArchive(self.write(root, data)) as archive:
                    archive.extract(output)

            self.assertEqual(victim.read_bytes(), b"unchanged")
            self.assertEqual((output / "ONE.RAW").read_bytes(), b"abc")
            self.assertTrue(collision.is_symlink())

    def test_cli_list_verify_extract_and_streaming_strict_verify(self) -> None:
        data = contiguous_archive([(b"ONE.RAW", b"abc")])
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            path = self.write(root, data)

            stdout = io.StringIO()
            with redirect_stdout(stdout):
                self.assertEqual(main(["list", str(path), "--strict", "--json"]), 0)
            listed = json.loads(stdout.getvalue())
            self.assertEqual(listed[0]["name"], "ONE.RAW")
            self.assertEqual(
                set(listed[0]), {"name", "offset", "size", "data_offset"}
            )

            stdout = io.StringIO()
            with mock.patch(
                "io.BytesIO", side_effect=AssertionError("verify allocated BytesIO")
            ):
                with redirect_stdout(stdout):
                    self.assertEqual(
                        main(["verify", str(path), "--strict", "--json"]), 0
                    )
            verified = json.loads(stdout.getvalue())
            self.assertEqual(
                verified[0]["sha256"], hashlib.sha256(b"abc").hexdigest()
            )

            output = root / "out"
            with redirect_stdout(io.StringIO()):
                self.assertEqual(
                    main(["extract", str(path), str(output), "--strict"]), 0
                )
            self.assertEqual((output / "ONE.RAW").read_bytes(), b"abc")


if __name__ == "__main__":
    unittest.main()
