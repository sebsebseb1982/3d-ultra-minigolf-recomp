from __future__ import annotations

from contextlib import redirect_stdout
import io
import json
from pathlib import Path
import struct
import sys
import tempfile
import unittest
import zlib

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))

from minigolf.bmx import (
    BmxError,
    decode_depth,
    decode_image,
    export_png,
    main as bmx_main,
    parse_bmx,
    read_bmx,
    verify_resources,
)
from minigolf.rbx import MAGIC as RBX_MAGIC
from minigolf.resources import classify_resource, scan_directory


def sprite(
    target: int,
    *,
    x: int = 0,
    y: int = 0,
    width: int = 1,
    height: int = 1,
    unknown: int = 0,
    compression: int = 0,
) -> tuple[int, int, int, int, int, int, int]:
    return target, x, y, width, height, unknown, compression


def make_bmx(
    records: list[tuple[int, int, int, int, int, int, int]],
    *,
    payload: bytes = b"",
    declared_count: int | None = None,
    file_size: int | None = None,
) -> bytes:
    """Build a directory from absolute targets, preserving invalid test cases."""
    count = len(records) if declared_count is None else declared_count
    directory_size = 4 + 16 * count
    size = directory_size + len(payload) if file_size is None else file_size
    if size < 4:
        raise ValueError("Synthetic BMX needs room for its count")
    if payload and directory_size + len(payload) > size:
        raise ValueError("Synthetic payload does not fit the requested file size")
    data = bytearray(size)
    struct.pack_into("<I", data, 0, count)
    for index, record in enumerate(records):
        target, x, y, width, height, unknown, compression = record
        field_offset = 4 + 16 * index
        relative_offset = target - field_offset
        if not 0 <= relative_offset <= 0xFFFFFFFF:
            raise ValueError("Synthetic relative offset does not fit uint32")
        struct.pack_into(
            "<IHHHHHH",
            data,
            field_offset,
            relative_offset,
            x,
            y,
            width,
            height,
            unknown,
            compression,
        )
    if payload:
        data[directory_size : directory_size + len(payload)] = payload
    return bytes(data)


def make_rbx(entries: list[tuple[str, bytes]]) -> bytes:
    """Build a strict, contiguous RBX using the current container layout."""
    directory_size = 8 + 16 * len(entries)
    next_offset = directory_size
    directory = bytearray()
    records = bytearray()
    for name, payload in entries:
        encoded_name = name.encode("cp1252")
        if len(encoded_name) > 12:
            raise ValueError("Synthetic RBX name is too long")
        record = struct.pack("<I", len(payload)) + payload
        directory.extend(encoded_name.ljust(12, b"\0"))
        directory.extend(struct.pack("<I", next_offset))
        records.extend(record)
        next_offset += len(record)
    return RBX_MAGIC + struct.pack("<I", len(entries)) + directory + records


class BmxParserTests(unittest.TestCase):
    def test_offsets_are_relative_to_each_field_and_metadata_is_preserved(self) -> None:
        # Two entries put data at 36 and EOF at 44.  Targets are deliberately
        # non-monotonic to ensure no unstated ordering rule is introduced.
        raw = make_bmx(
            [
                sprite(
                    40,
                    x=0xFFF4,
                    y=34,
                    width=640,
                    height=480,
                    unknown=0xBEEF,
                    compression=109,
                ),
                sprite(
                    36,
                    x=0x8000,
                    y=0x7FFF,
                    width=0,
                    height=65535,
                    compression=0,
                ),
            ],
            payload=b"12345678",
        )
        parsed = parse_bmx(raw)
        self.assertEqual(parsed.count, 2)
        self.assertEqual(parsed.data_offset, 36)
        self.assertEqual(parsed.file_size, 44)
        self.assertEqual([entry.offset_field_offset for entry in parsed.entries], [4, 20])
        self.assertEqual([entry.relative_offset for entry in parsed.entries], [36, 16])
        self.assertEqual([entry.target_offset for entry in parsed.entries], [40, 36])
        first = parsed.entries[0]
        self.assertEqual(
            (first.x, first.y, first.width, first.height, first.unknown),
            (0xFFF4, 34, 640, 480, 0xBEEF),
        )
        self.assertEqual(first.compression, 109)
        self.assertEqual(parsed.entries[1].x, 0x8000)
        self.assertEqual(parsed.entries[1].y, 0x7FFF)
        self.assertEqual(parsed.entries[1].height, 65535)
        self.assertTrue(parsed.as_dict()["decoding_implemented"])

    def test_duplicate_targets_and_targets_at_eof_are_allowed(self) -> None:
        raw = make_bmx(
            [sprite(52), sprite(52, compression=6), sprite(56, compression=13)],
            payload=b"data",
        )
        parsed = parse_bmx(raw)
        self.assertEqual([entry.target_offset for entry in parsed.entries], [52, 52, 56])
        self.assertEqual(parsed.duplicate_target_count, 1)
        self.assertEqual(parsed.targets_at_eof, 1)

        all_empty = parse_bmx(make_bmx([sprite(36), sprite(36)]))
        self.assertEqual(all_empty.duplicate_target_count, 1)
        self.assertEqual(all_empty.targets_at_eof, 2)

    def test_truncated_count_and_directory_are_rejected(self) -> None:
        for size in range(4):
            with self.subTest(size=size), self.assertRaisesRegex(BmxError, "Truncated BMX count"):
                parse_bmx(b"\0" * size)
        truncated = make_bmx([], declared_count=2, file_size=4)
        with self.assertRaisesRegex(BmxError, "Truncated BMX directory"):
            parse_bmx(truncated)
        partial_entry = make_bmx([], declared_count=1, file_size=19)
        with self.assertRaisesRegex(BmxError, "Truncated BMX directory"):
            parse_bmx(partial_entry)

    def test_excessive_count_is_rejected_before_directory_validation(self) -> None:
        with self.assertRaisesRegex(BmxError, "Too many BMX entries.*limit"):
            parse_bmx(struct.pack("<I", 0xFFFFFFFF))
        with self.assertRaisesRegex(BmxError, "Too many BMX entries.*limit"):
            parse_bmx(struct.pack("<I", 3), max_entries=2)

    def test_targets_inside_directory_or_beyond_eof_are_rejected(self) -> None:
        inside_directory = make_bmx([sprite(4)], file_size=20)
        with self.assertRaisesRegex(BmxError, "precedes data offset"):
            parse_bmx(inside_directory)

        beyond_eof = make_bmx([sprite(21)], file_size=20)
        with self.assertRaisesRegex(BmxError, "exceeds EOF"):
            parse_bmx(beyond_eof)

        # The field is at 4; this addition would wrap if performed in uint32.
        wrapping = make_bmx([sprite(4 + 0xFFFFFFFF)], file_size=20)
        with self.assertRaisesRegex(BmxError, "exceeds EOF"):
            parse_bmx(wrapping)

    def test_known_and_unknown_compressions_are_preserved_without_decoding(self) -> None:
        for compression in (0, 6, 13, 109):
            with self.subTest(compression=compression):
                parsed = parse_bmx(make_bmx([sprite(20, compression=compression)]))
                self.assertEqual(parsed.entries[0].compression, compression)
                self.assertEqual(parsed.warnings, ())
                self.assertTrue(parsed.as_dict()["decoding_implemented"])

        unknown = parse_bmx(make_bmx([sprite(20, compression=65535)]))
        self.assertEqual(unknown.entries[0].compression, 65535)
        self.assertEqual(unknown.compression_values, (65535,))
        self.assertEqual(unknown.as_dict()["entries"][0]["compression"], 65535)
        self.assertTrue(any("Unknown compression" in item for item in unknown.warnings))
        self.assertFalse(unknown.as_dict()["decoding_implemented"])

    def test_input_and_entry_limits_are_enforced(self) -> None:
        raw = make_bmx([sprite(20)])
        with self.assertRaisesRegex(BmxError, "limit"):
            parse_bmx(raw, max_input_size=19)
        with self.assertRaisesRegex(BmxError, "Too many"):
            parse_bmx(raw, max_entries=0)

    def test_empty_directory_is_parseable_but_not_a_classification(self) -> None:
        parsed = parse_bmx(struct.pack("<I", 0))
        self.assertEqual(parsed.count, 0)
        self.assertTrue(any("not specific" in item for item in parsed.warnings))
        self.assertEqual(classify_resource("EMPTY.001", struct.pack("<I", 0)).kind, "other")


class ResourceClassificationTests(unittest.TestCase):
    def test_magic_classes_use_only_the_four_byte_magic(self) -> None:
        cases = (
            (b"WAX:not-a-validated-header", "WAX"),
            (b"\xaa\xba\xaa\xba-rest", "MOD"),
            (b"\xac\xac\xac\xac-rest", "CS"),
            (b"FNX:rest", "FNX"),
        )
        for data, expected in cases:
            with self.subTest(expected=expected):
                result = classify_resource("MISLEADING.INF", data)
                self.assertEqual(result.kind, expected)
                self.assertEqual(result.magic, data[:4])
                self.assertIsNone(result.bmx)
                self.assertIn("magic only", result.basis)

    def test_inf_and_rmp_use_extensions_without_interpreting_contents(self) -> None:
        valid_bmx = make_bmx([sprite(20)])
        for name, expected in (("LEVEL.INF", "INF"), ("PALETTE.RMP", "RMP")):
            with self.subTest(expected=expected):
                for data in (b"arbitrary", valid_bmx):
                    result = classify_resource(name, data)
                    self.assertEqual(result.kind, expected)
                    self.assertIn("extension only", result.basis)
                    self.assertIsNone(result.bmx)

    def test_bmx_classification_requires_a_valid_nonempty_directory(self) -> None:
        valid = classify_resource("SPRITE.001", make_bmx([sprite(20, compression=109)]))
        self.assertEqual(valid.kind, "BMX-like")
        self.assertIsNotNone(valid.bmx)
        summary = valid.as_dict()["bmx"]
        self.assertEqual(summary["count"], 1)
        self.assertNotIn("entries", summary)
        for data in (b"", b"random", struct.pack("<I", 1), struct.pack("<I", 0)):
            with self.subTest(data=data):
                self.assertEqual(classify_resource("OTHER.BIN", data).kind, "other")

    def test_unknown_compression_survives_classification_summary(self) -> None:
        result = classify_resource("SPRITE.001", make_bmx([sprite(20, compression=777)]))
        self.assertEqual(result.kind, "BMX-like")
        summary = result.as_dict()["bmx"]
        self.assertEqual(summary["compression_values"], [777])
        self.assertEqual(summary["compression_counts"], {"777": 1})
        self.assertTrue(any("Unknown compression" in item for item in summary["warnings"]))

    def test_scanner_uses_rbx_api_and_does_not_modify_the_archive(self) -> None:
        valid_bmx = make_bmx([sprite(20, compression=13)])
        encoded = make_rbx(
            [
                ("SOUND.WAX", b"WAX:magic-only"),
                ("SPRITE.001", valid_bmx),
                ("SCRIPT.CS", b"\xac\xac\xac\xac-script"),
                ("LEVEL.INF", b"not-interpreted"),
                ("PAL.RMP", b"not-interpreted"),
                ("README.TXT", b"other"),
            ]
        )
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            archive = root / "SYNTHETIC.RBX"
            archive.write_bytes(encoded)
            report = scan_directory(root)
            self.assertEqual(archive.read_bytes(), encoded)
            self.assertEqual(list(root.iterdir()), [archive])

        totals = report["totals"]
        self.assertEqual(totals["archives"], 1)
        self.assertEqual(totals["entries"], 6)
        self.assertEqual(totals["errors"], 0)
        self.assertEqual(totals["by_class"]["WAX"], 1)
        self.assertEqual(totals["by_class"]["BMX-like"], 1)
        self.assertEqual(totals["by_class"]["CS"], 1)
        self.assertEqual(totals["by_class"]["INF"], 1)
        self.assertEqual(totals["by_class"]["RMP"], 1)
        self.assertEqual(totals["by_class"]["other"], 1)
        self.assertEqual(totals["bmx_sprites"], 1)
        self.assertFalse(report["scope"]["assets_extracted"])


class BmxCommandLineTests(unittest.TestCase):
    def run_cli(self, arguments: list[str]) -> tuple[int, str]:
        output = io.StringIO()
        with redirect_stdout(output):
            status = bmx_main(arguments)
        return status, output.getvalue()

    def test_read_info_json_and_info_json_alias(self) -> None:
        raw = make_bmx([sprite(20, x=0xFFFE, compression=109)])
        with tempfile.TemporaryDirectory() as temporary:
            path = Path(temporary) / "synthetic.bmx"
            path.write_bytes(raw)
            self.assertEqual(read_bmx(path).entries[0].x, 0xFFFE)

            status, output = self.run_cli(["info", str(path)])
            self.assertEqual(status, 0)
            self.assertIn("Entries: 1", output)
            self.assertIn("Payloads: not decoded by this command", output)
            self.assertIn("x=65534", output)

            for arguments in (["json", str(path)], ["info", str(path), "--json"]):
                with self.subTest(arguments=arguments):
                    status, output = self.run_cli(arguments)
                    self.assertEqual(status, 0)
                    record = json.loads(output)
                    self.assertEqual(record["count"], 1)
                    self.assertEqual(record["entries"][0]["target_offset"], 20)
                    self.assertEqual(record["entries"][0]["compression"], 109)


def packed(content: bytes) -> bytes:
    """Wrap up to 238 bytes in an LZO1X stream made of literals only."""
    stream = bytes([17 + len(content)]) + content + b"\x11\0\0"
    return struct.pack("<II", len(stream), len(content)) + stream


def single(width: int, height: int, compression: int, payload: bytes) -> bytes:
    entry = sprite(20, width=width, height=height, compression=compression)
    return make_bmx([entry], payload=payload)


class BmxPayloadTests(unittest.TestCase):
    # Row 1: skip 2, literals 7 8.  Row 2: stops early.  Row 3: four 9s.
    RUNS = bytes([0x82, 0, 0x02, 7, 8, 0, 0x01, 5, 0, 0x84, 9, 0x80])
    PIXELS = bytes([0, 0, 7, 8, 5, 0, 0, 0, 9, 9, 9, 9])

    def decode(self, data: bytes) -> bytes:
        return decode_image(data, parse_bmx(data).entries[0])

    def test_every_compression_decodes_to_the_same_image(self) -> None:
        for compression, payload in (
            (0, self.PIXELS),
            (6, packed(self.PIXELS)),
            (13, self.RUNS + b"next sprite"),
            (109, packed(self.RUNS)),
        ):
            with self.subTest(compression=compression):
                self.assertEqual(
                    self.decode(single(4, 3, compression, payload)), self.PIXELS
                )
        self.assertEqual(self.decode(single(0, 0, 0, b"")), b"")

    def test_malformed_payloads_are_rejected(self) -> None:
        for name, message, data in (
            ("raw", "Truncated", single(4, 4, 0, self.PIXELS)),
            ("lzo size", "instead of", single(4, 4, 6, packed(self.PIXELS))),
            ("lzo header", "Truncated", single(4, 3, 6, b"\1\0\0\0")),
            ("lzo payload", "Truncated", single(4, 3, 6, packed(self.PIXELS)[:-1])),
            ("row width", "exceeds", single(3, 3, 13, self.RUNS)),
            ("row count", "Truncated", single(4, 4, 13, self.RUNS)),
            ("literals", "Truncated", single(4, 1, 13, b"\x03\x01\x02")),
            ("extra", "after its rows", single(4, 3, 109, packed(self.RUNS + b"\0"))),
            ("unknown", "Unsupported", single(4, 3, 7, self.PIXELS)),
            ("huge", "too large", single(0xFFFF, 0xFFFF, 13, self.RUNS)),
            (
                "declared size",
                "limit",
                single(4, 3, 6, struct.pack("<II", 0, 0xFFFFFFFF)),
            ),
        ):
            with self.subTest(name), self.assertRaisesRegex(BmxError, message):
                self.decode(data)

    def test_depth_maps_follow_the_opaque_pixels_of_their_companion(self) -> None:
        values = struct.pack("<2H", 0x1234, 0xFFFF)
        for compression, payload in ((0, values), (6, packed(values))):
            with self.subTest(compression=compression):
                data = single(6, 2, compression, payload)
                entry = parse_bmx(data).entries[0]
                self.assertEqual(decode_depth(data, entry, 2), (0x1234, 0xFFFF))
                with self.assertRaises(BmxError):
                    decode_depth(data, entry, 3)

                image = single(3, 1, 13, b"\x03\x05\x00\x06\x00")
                report = verify_resources({"A.002": data, "A.001": image})
                self.assertEqual((report.images, report.depth_maps), (1, 1))
                with self.assertRaisesRegex(BmxError, "No image resource"):
                    verify_resources({"A.002": data})

    def test_png_export_never_replaces_a_file(self) -> None:
        data = single(4, 3, 13, self.RUNS)
        palette = bytes(range(256)) * 3
        with tempfile.TemporaryDirectory() as temporary:
            output = Path(temporary) / "png"
            self.assertEqual(export_png(data, palette, output, "A.001"), 1)
            png = (output / "A.001-000.png").read_bytes()
            self.assertEqual(png[:8], b"\x89PNG\r\n\x1a\n")
            self.assertEqual(struct.unpack_from(">II", png, 16), (4, 3))
            self.assertIn(b"PLTE" + palette, png)
            start = png.index(b"IDAT")
            size = struct.unpack_from(">I", png, start - 4)[0]
            rows = zlib.decompress(png[start + 4 : start + 4 + size])
            self.assertEqual(
                rows, b"".join(b"\0" + self.PIXELS[i : i + 4] for i in (0, 4, 8))
            )
            with self.assertRaises(FileExistsError):
                export_png(data, palette, output, "A.001")


DATA = Path(__file__).resolve().parents[1] / "patched-game-1.1" / "MINIGOLF" / "DATA"


@unittest.skipUnless((DATA / "main.rbx").is_file(), "real RBX fixtures are absent")
class RealBmxTests(unittest.TestCase):
    def test_archives_decode_completely(self) -> None:
        # minigolf-data bmx-verify computes the same checksums independently.
        status = io.StringIO()
        with redirect_stdout(status):
            bmx_main(["verify", str(DATA / "main.rbx"), str(DATA / "LITEHOUS.RBX")])
        self.assertEqual(
            status.getvalue().splitlines(),
            [
                "main.rbx: 1 resources, 57 images, 3 empty, 0 depth maps, "
                "crc32 d085ed59",
                "LITEHOUS.RBX: 73 resources, 356 images, 12 empty, 7 depth maps, "
                "crc32 9b3a88e8",
            ],
        )


if __name__ == "__main__":
    unittest.main()
