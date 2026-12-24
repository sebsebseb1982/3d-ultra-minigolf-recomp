from __future__ import annotations

from contextlib import redirect_stderr, redirect_stdout
from dataclasses import replace
import io
import json
import os
from pathlib import Path
import stat
import struct
import sys
import tempfile
import unittest
from unittest import mock

try:
    import pefile
except ImportError as error:
    raise unittest.SkipTest("pefile is not installed") from error

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

from minigolf.dlx import (  # noqa: E402
    DLXFile,
    DLXFormatError,
    RT_BITMAP,
    RT_DIALOG,
    RT_STRING,
    atomic_write,
    dib_to_bmp,
    extract_resources,
    inspect_dib,
    main,
)


RESOURCE_RVA = 0x1000
RAW_OFFSET = 0x200
FILE_ALIGNMENT = 0x200
SECTION_ALIGNMENT = 0x1000


def align(value: int, alignment: int) -> int:
    return (value + alignment - 1) // alignment * alignment


def make_dib(
    *,
    width: int = 3,
    height: int = 2,
    bits_per_pixel: int = 8,
    planes: int = 1,
    compression: int = 0,
    colors_used: int = 0,
    palette_colors: int | None = None,
    image_size: int | None = None,
    header_size: int = 40,
    pixels: bytes | None = None,
    trailing: bytes = b"",
) -> bytes:
    stride = ((width * bits_per_pixel + 31) // 32) * 4
    pixel_size = stride * abs(height)
    if pixels is None:
        pixels = bytes(index % 251 for index in range(pixel_size))
    if len(pixels) != pixel_size:
        raise ValueError("synthetic pixel buffer has the wrong size")
    if palette_colors is None:
        palette_colors = colors_used or (
            1 << bits_per_pixel if bits_per_pixel <= 8 else 0
        )
    header = struct.pack(
        "<IiiHHIIiiII",
        header_size,
        width,
        height,
        planes,
        bits_per_pixel,
        compression,
        pixel_size if image_size is None else image_size,
        2835,
        2835,
        colors_used,
        0,
    )
    if header_size > len(header):
        header += bytes(header_size - len(header))
    palette = bytes(index % 256 for index in range(palette_colors * 4))
    return header + palette + pixels + trailing


def build_dlx(specs: list[dict[str, object]]) -> bytes:
    """Build a minimal PE32 DLL with an arbitrarily ordered resource tree."""

    raw = bytearray()

    def allocate(size: int, alignment: int = 4) -> int:
        raw.extend(bytes(align(len(raw), alignment) - len(raw)))
        offset = len(raw)
        raw.extend(bytes(size))
        return offset

    def name_field(key: object) -> int:
        if not isinstance(key, str):
            return int(key)  # type: ignore[arg-type]
        encoded = key.encode("utf-16le")
        offset = allocate(2 + len(encoded), 2)
        struct.pack_into("<H", raw, offset, len(encoded) // 2)
        raw[offset + 2 : offset + 2 + len(encoded)] = encoded
        return 0x80000000 | offset

    def directory(keys: list[object]) -> int:
        offset = allocate(16 + 8 * len(keys))
        named = sum(isinstance(key, str) for key in keys)
        struct.pack_into(
            "<IIHHHH",
            raw,
            offset,
            0,
            0,
            0,
            0,
            named,
            len(keys) - named,
        )
        for index, key in enumerate(keys):
            struct.pack_into(
                "<I", raw, offset + 16 + index * 8, name_field(key)
            )
        return offset

    def unique(values: list[object]) -> list[object]:
        return list(dict.fromkeys(values))

    type_keys = unique([spec["type"] for spec in specs])
    root_offset = directory(type_keys)
    if root_offset != 0:
        raise AssertionError("the resource root must be at offset zero")

    for type_index, type_key in enumerate(type_keys):
        type_specs = [spec for spec in specs if spec["type"] == type_key]
        name_keys = unique([spec["name"] for spec in type_specs])
        type_directory = directory(name_keys)
        struct.pack_into(
            "<I",
            raw,
            root_offset + 16 + type_index * 8 + 4,
            0x80000000 | type_directory,
        )
        for name_index, name_key in enumerate(name_keys):
            name_specs = [spec for spec in type_specs if spec["name"] == name_key]
            language_keys = [spec["lang"] for spec in name_specs]
            name_directory = directory(language_keys)
            struct.pack_into(
                "<I",
                raw,
                type_directory + 16 + name_index * 8 + 4,
                0x80000000 | name_directory,
            )
            for language_index, spec in enumerate(name_specs):
                payload = spec["data"]
                if not isinstance(payload, bytes):
                    raise TypeError("synthetic resource payload must be bytes")
                data_entry = allocate(16)
                data_offset = allocate(len(payload), 8)
                struct.pack_into(
                    "<I",
                    raw,
                    name_directory + 16 + language_index * 8 + 4,
                    data_entry,
                )
                rva = int(spec.get("rva", RESOURCE_RVA + data_offset))
                size = int(spec.get("size", len(payload)))
                struct.pack_into(
                    "<IIII", raw, data_entry, rva, size, 0, 0
                )
                raw[data_offset : data_offset + len(payload)] = payload

    raw_size = align(len(raw), FILE_ALIGNMENT)
    size_of_image = align(
        RESOURCE_RVA + max(len(raw), raw_size), SECTION_ALIGNMENT
    )
    dos = bytearray(0x80)
    dos[:2] = b"MZ"
    struct.pack_into("<I", dos, 0x3C, 0x80)
    coff = struct.pack(
        "<HHIIIHH", 0x14C, 1, 0, 0, 0, 0xE0, 0x2000
    )
    optional = bytearray(0xE0)
    struct.pack_into("<H", optional, 0, 0x10B)
    struct.pack_into("<I", optional, 28, 0x400000)
    struct.pack_into("<I", optional, 32, SECTION_ALIGNMENT)
    struct.pack_into("<I", optional, 36, FILE_ALIGNMENT)
    struct.pack_into("<I", optional, 56, size_of_image)
    struct.pack_into("<I", optional, 60, RAW_OFFSET)
    struct.pack_into("<H", optional, 68, 2)
    struct.pack_into("<I", optional, 92, 16)
    struct.pack_into(
        "<II", optional, 96 + 2 * 8, RESOURCE_RVA, len(raw)
    )
    section = struct.pack(
        "<8sIIIIIIHHI",
        b".rsrc\0\0\0",
        len(raw),
        RESOURCE_RVA,
        raw_size,
        RAW_OFFSET,
        0,
        0,
        0,
        0,
        0x40000040,
    )
    headers = bytes(dos) + b"PE\0\0" + coff + bytes(optional) + section
    if len(headers) > RAW_OFFSET:
        raise AssertionError("synthetic PE headers exceed SizeOfHeaders")
    return headers.ljust(RAW_OFFSET, b"\0") + bytes(raw).ljust(raw_size, b"\0")


def synthetic_specs() -> list[dict[str, object]]:
    bitmap = make_dib(width=1, height=1, pixels=b"\x01\x02\x03\x00")
    return [
        {
            "type": "CUSTOM",
            "name": "PAYLOAD",
            "lang": 0,
            "data": b"custom\x00payload",
        },
        {"type": RT_STRING, "name": 7, "lang": 1033, "data": b"\x00\xffraw"},
        {"type": RT_BITMAP, "name": "PIXEL", "lang": 1033, "data": bitmap},
        {
            "type": RT_DIALOG,
            "name": 100,
            "lang": 1033,
            "data": b"\xff\x00D\x00",
        },
        {
            "type": RT_DIALOG,
            "name": 100,
            "lang": 1036,
            "data": b"dialog-fr\x00",
        },
    ]


def identity_for_spec(spec: dict[str, object]) -> tuple[object, object, object]:
    return spec["type"], spec["name"], spec["lang"]


def identity_for_resource(resource: object) -> tuple[object, object, object]:
    type_key = resource.type_id if resource.type_id is not None else resource.type_name
    name_key = resource.name_id if resource.name_id is not None else resource.name
    return type_key, name_key, resource.language_id


class GuardedStream:
    """Small read proxy that rejects large requests and can simulate growth."""

    def __init__(
        self, stream: io.BufferedReader, *, max_read: int, growth: bytes = b""
    ) -> None:
        self._stream = stream
        self._data = stream.read()
        self._offset = 0
        self._max_read = max_read
        self._growth = growth
        self._grew = False
        self.read_sizes: list[int] = []

    def __enter__(self) -> "GuardedStream":
        return self

    def __exit__(self, *_: object) -> None:
        self._stream.close()

    def fileno(self) -> int:
        return self._stream.fileno()

    def read(self, size: int) -> bytes:
        self.read_sizes.append(size)
        if size < 0 or size > self._max_read:
            raise AssertionError(f"unbounded DLX read requested: {size}")
        if not self._grew:
            self._data += self._growth
            self._grew = True
        end = min(len(self._data), self._offset + size)
        chunk = self._data[self._offset : end]
        self._offset = end
        return chunk


class DIBTests(unittest.TestCase):
    def test_bmp_header_accounts_for_default_256_color_palette(self) -> None:
        pixels = bytes(range(8))
        dib = make_dib(width=3, height=2, pixels=pixels)
        info = inspect_dib(dib)
        self.assertEqual(info.header_size, 40)
        self.assertEqual(info.bits_per_pixel, 8)
        self.assertEqual(info.compression, 0)
        self.assertEqual(info.palette_colors, 256)
        self.assertEqual(info.palette_size, 1024)
        self.assertEqual(info.stride, 4)
        self.assertEqual(info.pixel_offset, 1064)
        self.assertEqual(info.pixel_size, 8)

        bmp = dib_to_bmp(dib)
        self.assertEqual(len(bmp), 14 + len(dib))
        self.assertEqual(
            struct.unpack("<2sIHHI", bmp[:14]),
            (b"BM", len(bmp), 0, 0, 1078),
        )
        self.assertEqual(bmp[14:], dib)
        self.assertEqual(bmp[1078:], pixels)

    def test_explicit_small_palette_and_top_down_height(self) -> None:
        dib = make_dib(
            width=1,
            height=-2,
            colors_used=2,
            pixels=b"\x01\x00\x00\x00\x02\x00\x00\x00",
        )
        info = inspect_dib(dib)
        self.assertEqual(info.height, -2)
        self.assertEqual(info.pixel_height, 2)
        self.assertEqual(info.palette_size, 8)
        self.assertEqual(info.pixel_offset, 48)
        self.assertEqual(info.bmp_pixel_offset, 62)
        self.assertEqual(struct.unpack_from("<I", dib_to_bmp(dib), 10)[0], 62)

    def test_24_bpp_has_no_implicit_palette_and_aligned_stride(self) -> None:
        dib = make_dib(
            width=1,
            height=1,
            bits_per_pixel=24,
            pixels=b"\x01\x02\x03\x00",
        )
        info = inspect_dib(dib)
        self.assertEqual(info.stride, 4)
        self.assertEqual(info.palette_size, 0)
        self.assertEqual(info.bmp_pixel_offset, 54)
        self.assertEqual(dib_to_bmp(dib)[54:], b"\x01\x02\x03\x00")

    def test_trailing_data_is_preserved_and_counted_in_file_size(self) -> None:
        dib = make_dib(width=1, height=1, pixels=b"\x00" * 4, trailing=b"tail")
        bmp = dib_to_bmp(dib)
        self.assertEqual(bmp[-4:], b"tail")
        self.assertEqual(struct.unpack_from("<I", bmp, 2)[0], len(bmp))

    def test_rejects_malformed_or_unsupported_dibs(self) -> None:
        cases = {
            "short": b"\x28\x00",
            "unknown header": struct.pack("<I", 12) + bytes(40),
            "truncated header": struct.pack("<I", 40) + bytes(10),
            "truncated pixels": make_dib()[:-1],
            "bad planes": make_dib(planes=2),
            "compressed": make_dib(compression=1),
            "bad bpp": make_dib(bits_per_pixel=7),
            "bad image size": make_dib(image_size=999),
            "bad width": make_dib(width=0, pixels=b""),
            "bad height": make_dib(height=0, pixels=b""),
            "too many colors": make_dib(colors_used=257, palette_colors=257),
        }
        for label, payload in cases.items():
            with self.subTest(label=label), self.assertRaises(DLXFormatError):
                inspect_dib(payload)


class SyntheticResourceTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.specs = synthetic_specs()
        cls.data = build_dlx(cls.specs)
        cls.dlx = DLXFile(cls.data)

    def test_lists_all_identities_and_validated_ranges_without_order_assumption(self) -> None:
        expected = {identity_for_spec(spec): spec["data"] for spec in self.specs}
        actual = {identity_for_resource(resource): resource for resource in self.dlx}
        self.assertEqual(set(actual), set(expected))
        self.assertEqual(len(self.dlx.resources), 5)
        for identity, resource in actual.items():
            with self.subTest(identity=identity):
                payload = expected[identity]
                self.assertEqual(resource.size, len(payload))
                self.assertEqual(self.dlx.read(resource), payload)
                self.assertEqual(
                    self.data[resource.offset : resource.offset + resource.size],
                    payload,
                )
                self.assertEqual(
                    resource.offset, RAW_OFFSET + resource.rva - RESOURCE_RVA
                )
                self.assertEqual(resource.as_dict()["size"], len(payload))
        custom = next(resource for resource in self.dlx if resource.type_name == "CUSTOM")
        self.assertIsNone(custom.type_id)
        self.assertEqual(custom.name, "PAYLOAD")
        self.assertIsNone(custom.name_id)

    def test_rejects_out_of_bounds_rva_and_size(self) -> None:
        base = {"type": RT_DIALOG, "name": 1, "lang": 1033, "data": b"abc"}
        for label, changes in (
            ("rva", {"rva": 0x9000}),
            ("size", {"size": 0xFFFFFFFF}),
            ("zero size", {"size": 0}),
        ):
            spec = dict(base)
            spec.update(changes)
            with self.subTest(label=label), self.assertRaises(DLXFormatError):
                DLXFile(build_dlx([spec]))

    def test_rejects_duplicate_identities_truncation_and_input_limit(self) -> None:
        duplicate = [
            {"type": RT_STRING, "name": 1, "lang": 1033, "data": b"a"},
            {"type": RT_STRING, "name": 1, "lang": 1033, "data": b"b"},
        ]
        with self.assertRaises(DLXFormatError):
            DLXFile(build_dlx(duplicate))
        with self.assertRaises(DLXFormatError):
            DLXFile(self.data[:100])
        with self.assertRaises(DLXFormatError):
            DLXFile(self.data, max_file_size=len(self.data) - 1)
        resource = self.dlx.resources[0]
        with self.assertRaises(ValueError):
            self.dlx.read(replace(resource, offset=len(self.data) + 1))

    def test_input_limit_is_checked_before_converting_to_bytes(self) -> None:
        class OversizedInput:
            def __len__(self) -> int:
                return 17

            def __bytes__(self) -> bytes:
                raise AssertionError("bytes() must not be called for oversized input")

        with self.assertRaisesRegex(DLXFormatError, "input safety limit"):
            DLXFile(OversizedInput(), max_file_size=16)  # type: ignore[arg-type]

    def test_from_path_bounds_reads_when_limit_is_much_larger_than_file(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            source = Path(temporary) / "small.DLX"
            source.write_bytes(self.data)
            stream = GuardedStream(source.open("rb"), max_read=1024 * 1024)
            with mock.patch("minigolf.dlx.Path.open", return_value=stream):
                dlx = DLXFile.from_path(source, max_file_size=1024**3)
            self.assertEqual(len(dlx.resources), len(self.specs))
            self.assertTrue(stream.read_sizes)
            self.assertLessEqual(max(stream.read_sizes), 1024 * 1024)

    def test_from_path_rejects_excessive_fstat_size_before_reading(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            source = Path(temporary) / "small.DLX"
            source.write_bytes(self.data)
            stream = GuardedStream(
                source.open("rb"), max_read=len(self.data) + 1
            )
            false_stat = mock.Mock(
                st_mode=stat.S_IFREG | 0o600, st_size=len(self.data) + 1
            )
            with mock.patch("minigolf.dlx.Path.open", return_value=stream):
                with mock.patch("minigolf.dlx.os.fstat", return_value=false_stat):
                    with self.assertRaisesRegex(DLXFormatError, "input safety limit"):
                        DLXFile.from_path(source, max_file_size=len(self.data))
            self.assertEqual(stream.read_sizes, [])

    def test_from_path_rejects_growth_even_within_the_size_limit(self) -> None:
        growth = b"junk"
        with tempfile.TemporaryDirectory() as temporary:
            source = Path(temporary) / "growing.DLX"
            source.write_bytes(self.data)
            stream = GuardedStream(
                source.open("rb"),
                max_read=len(self.data) + len(growth) + 1,
                growth=growth,
            )
            with mock.patch("minigolf.dlx.Path.open", return_value=stream):
                with self.assertRaisesRegex(DLXFormatError, "grew|changed"):
                    DLXFile.from_path(
                        source, max_file_size=len(self.data) + len(growth)
                    )

    def test_extracts_only_explicit_types_and_preserves_raw_text_payloads(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            paths = extract_resources(self.dlx, [RT_STRING], root)
            self.assertEqual(len(paths), 1)
            self.assertEqual(paths[0].name, "RT_STRING.id-7.1033.bin")
            self.assertEqual(paths[0].read_bytes(), b"\x00\xffraw")
            self.assertEqual(list(root.resolve().iterdir()), paths)

    def test_extracts_dialog_string_and_bitmap_with_real_bmp_conversion(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            paths = extract_resources(
                self.dlx, [RT_DIALOG, RT_STRING, RT_BITMAP], root
            )
            self.assertEqual(len(paths), 4)
            by_name = {path.name: path for path in paths}
            self.assertEqual(
                set(by_name),
                {
                    "RT_DIALOG.id-100.1033.bin",
                    "RT_DIALOG.id-100.1036.bin",
                    "RT_STRING.id-7.1033.bin",
                    "RT_BITMAP.name-PIXEL.1033.bmp",
                },
            )
            self.assertEqual(
                by_name["RT_DIALOG.id-100.1033.bin"].read_bytes(),
                b"\xff\x00D\x00",
            )
            bmp = by_name["RT_BITMAP.name-PIXEL.1033.bmp"].read_bytes()
            self.assertEqual(bmp[:2], b"BM")
            self.assertEqual(struct.unpack_from("<I", bmp, 10)[0], 1078)
            original = next(
                spec["data"]
                for spec in self.specs
                if spec["type"] == RT_BITMAP
            )
            self.assertEqual(bmp[14:], original)

    def test_raw_bitmap_extraction_is_separately_explicit(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            paths = extract_resources(
                self.dlx, RT_BITMAP, temporary, raw_bitmaps=True
            )
            self.assertEqual(len(paths), 1)
            self.assertEqual(paths[0].suffix, ".dib")
            original = next(
                spec["data"] for spec in self.specs if spec["type"] == RT_BITMAP
            )
            self.assertEqual(paths[0].read_bytes(), original)

    def test_cumulative_output_budget_includes_bmp_headers_and_prevents_reads(self) -> None:
        selected_types = {RT_DIALOG, RT_STRING, RT_BITMAP}
        selected = [
            resource
            for resource in self.dlx.resources
            if resource.type_id in selected_types
        ]
        total_size = sum(
            resource.size + (14 if resource.type_id == RT_BITMAP else 0)
            for resource in selected
        )
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            with mock.patch.object(self.dlx, "read", wraps=self.dlx.read) as read:
                with self.assertRaisesRegex(DLXFormatError, "cumulative"):
                    extract_resources(
                        self.dlx,
                        selected_types,
                        root,
                        max_output_size=total_size - 1,
                    )
                read.assert_not_called()
            self.assertEqual(list(root.iterdir()), [])

            paths = extract_resources(
                self.dlx, selected_types, root, max_output_size=total_size
            )
            self.assertEqual(len(paths), 4)
            self.assertEqual(sum(path.stat().st_size for path in paths), total_size)

    def test_overlapping_ranges_cannot_bypass_the_cumulative_budget(self) -> None:
        data = build_dlx(
            [
                {
                    "type": RT_DIALOG,
                    "name": 1,
                    "lang": 1033,
                    "data": b"first",
                    "rva": RESOURCE_RVA,
                    "size": 8,
                },
                {
                    "type": RT_DIALOG,
                    "name": 2,
                    "lang": 1033,
                    "data": b"second",
                    "rva": RESOURCE_RVA + 4,
                    "size": 8,
                },
            ]
        )
        dlx = DLXFile(data)
        by_name = {resource.name_id: resource for resource in dlx.resources}
        first = by_name[1]
        second = by_name[2]
        self.assertEqual((first.offset, first.size), (RAW_OFFSET, 8))
        self.assertEqual((second.offset, second.size), (RAW_OFFSET + 4, 8))

        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            with mock.patch.object(dlx, "read", wraps=dlx.read) as read:
                with self.assertRaisesRegex(DLXFormatError, "cumulative"):
                    extract_resources(dlx, RT_DIALOG, root, max_output_size=15)
                read.assert_not_called()
            self.assertEqual(list(root.iterdir()), [])

            paths = extract_resources(dlx, RT_DIALOG, root, max_output_size=16)
            self.assertEqual(
                {path.name: path.read_bytes() for path in paths},
                {
                    "RT_DIALOG.id-1.1033.bin": data[RAW_OFFSET : RAW_OFFSET + 8],
                    "RT_DIALOG.id-2.1033.bin": data[
                        RAW_OFFSET + 4 : RAW_OFFSET + 12
                    ],
                },
            )

    def test_existing_output_is_not_overwritten(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            paths = extract_resources(self.dlx, RT_STRING, temporary)
            before = paths[0].read_bytes()
            with self.assertRaises(FileExistsError):
                extract_resources(self.dlx, RT_STRING, temporary)
            self.assertEqual(paths[0].read_bytes(), before)
            self.assertEqual(list(Path(temporary).resolve().iterdir()), paths)

    def test_resource_name_cannot_escape_output_directory(self) -> None:
        data = build_dlx(
            [
                {
                    "type": RT_DIALOG,
                    "name": "../EVIL",
                    "lang": 1033,
                    "data": b"safe",
                }
            ]
        )
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary) / "output"
            root.mkdir()
            paths = extract_resources(DLXFile(data), RT_DIALOG, root)
            self.assertEqual(paths[0].parent, root.resolve())
            self.assertIn("%2E%2E%2FEVIL", paths[0].name)
            self.assertEqual(paths[0].read_bytes(), b"safe")
            self.assertFalse((root.parent / "EVIL").exists())

    def test_case_insensitive_collision_is_rejected_before_writing(self) -> None:
        data = build_dlx(
            [
                {"type": RT_STRING, "name": "Case", "lang": 1, "data": b"a"},
                {"type": RT_STRING, "name": "case", "lang": 1, "data": b"b"},
            ]
        )
        with tempfile.TemporaryDirectory() as temporary:
            with self.assertRaises(ValueError):
                extract_resources(DLXFile(data), RT_STRING, temporary)
            self.assertEqual(list(Path(temporary).iterdir()), [])

    def test_missing_output_directory_and_empty_selection_are_rejected(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            missing = Path(temporary) / "missing"
            with self.assertRaises(FileNotFoundError):
                extract_resources(self.dlx, RT_STRING, missing)
            with self.assertRaises(ValueError):
                extract_resources(self.dlx, [], temporary)


class AtomicWriteTests(unittest.TestCase):
    def test_writes_new_file_and_cleans_temporary_file(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            destination = root / "new.bin"
            self.assertEqual(atomic_write(destination, b"payload"), destination)
            self.assertEqual(destination.read_bytes(), b"payload")
            self.assertEqual(list(root.iterdir()), [destination])

    def test_existing_file_and_missing_parent_are_rejected(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            destination = root / "existing.bin"
            destination.write_bytes(b"keep")
            with self.assertRaises(FileExistsError):
                atomic_write(destination, b"replace")
            self.assertEqual(destination.read_bytes(), b"keep")
            with self.assertRaises(FileNotFoundError):
                atomic_write(root / "missing" / "new.bin", b"data")

    def test_link_failure_cleans_temporary_file(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            with mock.patch("minigolf.dlx.os.link", side_effect=OSError("simulated")):
                with self.assertRaises(OSError):
                    atomic_write(root / "new.bin", b"payload")
            self.assertEqual(list(root.iterdir()), [])

    def test_destination_appearing_during_write_is_not_replaced(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            destination = root / "race.bin"
            real_link = os.link

            def competing_writer(source: object, target: object) -> None:
                Path(target).write_bytes(b"competitor")
                real_link(source, target)

            with mock.patch("minigolf.dlx.os.link", side_effect=competing_writer):
                with self.assertRaises(FileExistsError):
                    atomic_write(destination, b"ours")
            self.assertEqual(destination.read_bytes(), b"competitor")
            self.assertEqual(list(root.iterdir()), [destination])


class CommandTests(unittest.TestCase):
    def test_listing_is_default_and_output_dir_requires_explicit_extraction(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            source = root / "synthetic.DLX"
            source.write_bytes(build_dlx(synthetic_specs()))
            stdout = io.StringIO()
            with redirect_stdout(stdout):
                self.assertEqual(main([os.fspath(source)]), 0)
            result = json.loads(stdout.getvalue())
            self.assertEqual(len(result["resources"]), 5)
            self.assertNotIn("extracted", result)

            output = root / "output"
            output.mkdir()
            with redirect_stderr(io.StringIO()), self.assertRaises(SystemExit) as raised:
                main([os.fspath(source), "--output-dir", os.fspath(output)])
            self.assertEqual(raised.exception.code, 2)
            self.assertEqual(list(output.iterdir()), [])

    def test_cli_extracts_only_the_requested_type(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            source = root / "synthetic.DLX"
            source.write_bytes(build_dlx(synthetic_specs()))
            output = root / "output"
            output.mkdir()
            stdout = io.StringIO()
            with redirect_stdout(stdout):
                result_code = main(
                    [
                        os.fspath(source),
                        "--extract",
                        "RT_STRING",
                        "--output-dir",
                        os.fspath(output),
                    ]
                )
            self.assertEqual(result_code, 0)
            self.assertEqual(len(json.loads(stdout.getvalue())["extracted"]), 1)
            self.assertEqual(
                [path.name for path in output.iterdir()],
                ["RT_STRING.id-7.1033.bin"],
            )


ENGLISH_PATH = ROOT / "patched-game-1.1" / "MINIGOLF" / "MENGLISH.DLX"
DIBS_PATH = ROOT / "patched-game-1.1" / "MINIGOLF" / "MENGDIBS.DLX"


@unittest.skipUnless(
    ENGLISH_PATH.is_file() and DIBS_PATH.is_file(),
    "the read-only patched-game DLX fixtures are not available",
)
class RealDLXTests(unittest.TestCase):
    """Real-file checks are read-only and all BMP conversion stays in memory."""

    @classmethod
    def setUpClass(cls) -> None:
        cls.english = DLXFile.from_path(ENGLISH_PATH)
        cls.dibs = DLXFile.from_path(DIBS_PATH)

    def test_english_has_31_dialogs_and_30_string_blocks(self) -> None:
        dialogs = [resource for resource in self.english if resource.type_id == RT_DIALOG]
        strings = [resource for resource in self.english if resource.type_id == RT_STRING]
        self.assertEqual(len(dialogs), 31)
        self.assertEqual(len(strings), 30)
        self.assertEqual(len({resource.identity for resource in dialogs}), 31)
        self.assertEqual(len({resource.identity for resource in strings}), 30)
        for resource in dialogs + strings:
            self.assertEqual(len(self.english.read(resource)), resource.size)

    def test_all_147_real_bitmaps_have_the_expected_dib_and_bmp_layout(self) -> None:
        bitmaps = [resource for resource in self.dibs if resource.type_id == RT_BITMAP]
        self.assertEqual(len(bitmaps), 147)
        large_names: set[str] = set()
        for resource in bitmaps:
            with self.subTest(resource=resource.name_label):
                payload = self.dibs.read(resource)
                info = inspect_dib(payload)
                self.assertEqual(info.header_size, 40)
                self.assertEqual(info.bits_per_pixel, 8)
                self.assertEqual(info.compression, 0)
                self.assertEqual(info.palette_size, 1024)
                self.assertEqual(info.palette_colors, 256)
                self.assertEqual(info.stride % 4, 0)
                self.assertEqual(
                    info.stride, ((info.width * info.bits_per_pixel + 31) // 32) * 4
                )
                self.assertEqual(info.pixel_size, info.stride * info.pixel_height)
                self.assertEqual(info.pixel_offset, 40 + 1024)
                self.assertEqual(len(payload), info.pixel_offset + info.pixel_size)

                bmp = dib_to_bmp(payload)
                self.assertEqual(len(bmp), 14 + resource.size)
                self.assertEqual(
                    struct.unpack("<2sIHHI", bmp[:14]),
                    (b"BM", len(bmp), 0, 0, 14 + 40 + 1024),
                )
                self.assertEqual(bmp[14:], payload)
                if (info.width, info.pixel_height) == (640, 480):
                    large_names.add(resource.name_label)
        self.assertEqual(len(large_names), 6)
        self.assertEqual(
            large_names,
            {"BESTBACK", "EGBACKGROUND", "HSBACK", "MMBACK", "NGBACKG", "PRBACK"},
        )

    def test_real_raw_offsets_and_payloads_match_pefile_independently(self) -> None:
        for path, dlx in ((ENGLISH_PATH, self.english), (DIBS_PATH, self.dibs)):
            data = path.read_bytes()
            pe = pefile.PE(data=data, fast_load=True)
            try:
                pe.parse_data_directories(
                    directories=[
                        pefile.DIRECTORY_ENTRY["IMAGE_DIRECTORY_ENTRY_RESOURCE"]
                    ]
                )
                for resource in dlx:
                    with self.subTest(path=path.name, resource=resource.name_label):
                        expected_offset = pe.get_offset_from_rva(resource.rva)
                        self.assertIsNotNone(expected_offset)
                        self.assertEqual(resource.offset, expected_offset)
                        self.assertEqual(
                            dlx.read(resource),
                            pe.get_data(resource.rva, resource.size),
                        )
            finally:
                pe.close()


if __name__ == "__main__":
    unittest.main()
