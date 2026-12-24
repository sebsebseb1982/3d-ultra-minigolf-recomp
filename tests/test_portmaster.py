from __future__ import annotations

import importlib.util
import os
from pathlib import Path
import struct
import tempfile
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
MODULE_PATH = ROOT / "tools" / "portmaster" / "inspect_elf.py"
SPEC = importlib.util.spec_from_file_location("minigolf_inspect_elf", MODULE_PATH)
assert SPEC and SPEC.loader
inspect_elf = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(inspect_elf)

ELF_HEADER = struct.Struct("<16sHHIQQQIHHHHHH")
PROGRAM_HEADER = struct.Struct("<IIQQQQQQ")
DYNAMIC_ENTRY = struct.Struct("<qQ")
VERNEED_ENTRY = struct.Struct("<HHIII")
VERNAUX_ENTRY = struct.Struct("<IHHII")
VERDEF_ENTRY = struct.Struct("<HHHHIII")
VERDAUX_ENTRY = struct.Struct("<II")
BASE_ADDRESS = 0x400000
INTERPRETER = b"/lib/ld-linux-aarch64.so.1\0"


def align(value: int, alignment: int) -> int:
    return (value + alignment - 1) & -(alignment - 1)


def make_elf(
    *,
    versions: tuple[str, ...] | None = ("GLIBC_2.17",),
    definitions: tuple[str, ...] | None = None,
    soname: str | None = None,
    rpath: str | None = None,
    runpath: str | None = None,
    include_load: bool = True,
    include_dynamic: bool = True,
    include_interp: bool = True,
    include_needed: bool = True,
) -> bytes:
    """Build a bounded ELF64 with facts available only through program headers."""
    phnum = sum((include_load, include_dynamic, include_interp))
    after_headers = ELF_HEADER.size + phnum * PROGRAM_HEADER.size
    interp_offset = after_headers if include_interp else None
    dynamic_offset = align(after_headers + (len(INTERPRETER) if include_interp else 0), 8)

    strings = b"\0"
    string_offsets: dict[str, int] = {}
    string_values = (
        "libc.so.6",
        *(versions or ()),
        *(definitions or ()),
        *((soname,) if soname is not None else ()),
        *((rpath,) if rpath is not None else ()),
        *((runpath,) if runpath is not None else ()),
    )
    for value in string_values:
        if value not in string_offsets:
            string_offsets[value] = len(strings)
            strings += value.encode("ascii") + b"\0"

    tags: list[tuple[int, int]] = []
    if include_dynamic:
        if include_needed:
            tags.append((inspect_elf.DT_NEEDED, string_offsets["libc.so.6"]))
        for tag, value in ((inspect_elf.DT_SONAME, soname), (inspect_elf.DT_RPATH, rpath), (inspect_elf.DT_RUNPATH, runpath)):
            if value is not None:
                tags.append((tag, string_offsets[value]))
        tags.extend(((inspect_elf.DT_STRTAB, 0), (inspect_elf.DT_STRSZ, len(strings))))
        if versions:
            tags.extend(((inspect_elf.DT_VERNEED, 0), (inspect_elf.DT_VERNEEDNUM, 1)))
        if definitions:
            tags.extend(((inspect_elf.DT_VERDEF, 0), (inspect_elf.DT_VERDEFNUM, 1)))
        tags.append((inspect_elf.DT_NULL, 0))

    dynamic_size = len(tags) * DYNAMIC_ENTRY.size
    strings_offset = dynamic_offset + dynamic_size
    cursor = strings_offset + len(strings)
    verneed_offset: int | None = None
    verneed = b""
    verdef_offset: int | None = None
    verdef = b""
    if include_dynamic and versions:
        verneed_offset = align(cursor, 8)
        auxiliary = b"".join(
            VERNAUX_ENTRY.pack(
                0,
                0,
                index + 2,
                string_offsets[version],
                VERNAUX_ENTRY.size if index + 1 < len(versions) else 0,
            )
            for index, version in enumerate(versions)
        )
        verneed = VERNEED_ENTRY.pack(1, len(versions), string_offsets["libc.so.6"], VERNEED_ENTRY.size, 0) + auxiliary
        cursor = verneed_offset + len(verneed)
    if include_dynamic and definitions:
        verdef_offset = align(cursor, 8)
        auxiliary = b"".join(
            VERDAUX_ENTRY.pack(
                string_offsets[version],
                VERDAUX_ENTRY.size if index + 1 < len(definitions) else 0,
            )
            for index, version in enumerate(definitions)
        )
        verdef = VERDEF_ENTRY.pack(1, 0, 2, len(definitions), 0, VERDEF_ENTRY.size, 0) + auxiliary
        cursor = verdef_offset + len(verdef)
    file_size = cursor if include_dynamic else after_headers + (len(INTERPRETER) if include_interp else 0)

    def set_tag(tag: int, value: int) -> None:
        index = next(index for index, entry in enumerate(tags) if entry[0] == tag)
        tags[index] = (tag, value)

    if include_dynamic:
        set_tag(inspect_elf.DT_STRTAB, BASE_ADDRESS + strings_offset)
        if verneed_offset is not None:
            set_tag(inspect_elf.DT_VERNEED, BASE_ADDRESS + verneed_offset)
        if verdef_offset is not None:
            set_tag(inspect_elf.DT_VERDEF, BASE_ADDRESS + verdef_offset)

    data = bytearray(file_size)
    ident = b"\x7fELF" + bytes((2, 1, 1, 0, 0)) + bytes(7)
    data[: ELF_HEADER.size] = ELF_HEADER.pack(
        ident,
        inspect_elf.ET_EXEC,
        inspect_elf.EM_AARCH64,
        1,
        BASE_ADDRESS,
        ELF_HEADER.size,
        0,  # e_shoff: dynamic facts must not depend on sections
        0,
        ELF_HEADER.size,
        PROGRAM_HEADER.size,
        phnum,
        64,
        0,  # e_shnum
        0,  # e_shstrndx
    )
    if include_interp:
        assert interp_offset is not None
        data[interp_offset : interp_offset + len(INTERPRETER)] = INTERPRETER
    if include_dynamic:
        for index, tag in enumerate(tags):
            DYNAMIC_ENTRY.pack_into(data, dynamic_offset + index * DYNAMIC_ENTRY.size, *tag)
        data[strings_offset : strings_offset + len(strings)] = strings
        if verneed_offset is not None:
            data[verneed_offset : verneed_offset + len(verneed)] = verneed
        if verdef_offset is not None:
            data[verdef_offset : verdef_offset + len(verdef)] = verdef

    program_headers: list[tuple[int, int, int, int, int, int, int]] = []
    if include_load:
        program_headers.append((inspect_elf.PT_LOAD, 5, 0, BASE_ADDRESS, file_size, file_size, 0x1000))
    if include_interp:
        assert interp_offset is not None
        program_headers.append((inspect_elf.PT_INTERP, 4, interp_offset, BASE_ADDRESS + interp_offset, len(INTERPRETER), len(INTERPRETER), 1))
    if include_dynamic:
        program_headers.append((inspect_elf.PT_DYNAMIC, 6, dynamic_offset, BASE_ADDRESS + dynamic_offset, dynamic_size, dynamic_size, 8))
    for index, (kind, flags, offset, address, file_size_value, memory_size, alignment) in enumerate(program_headers):
        PROGRAM_HEADER.pack_into(
            data,
            ELF_HEADER.size + index * PROGRAM_HEADER.size,
            kind,
            flags,
            offset,
            address,
            address,
            file_size_value,
            memory_size,
            alignment,
        )
    return bytes(data)


class ElfValidationTests(unittest.TestCase):
    def report(self, **changes: object) -> dict[str, object]:
        report: dict[str, object] = {
            "class": "ELF64",
            "endianness": "little",
            "machine": inspect_elf.EM_AARCH64,
            "machine_name": "AArch64",
            "elf_type": "ET_EXEC",
            "linkage": "dynamic",
            "executable": True,
            "needed": ["libSDL2-2.0.so.0", "libc.so.6"],
            "rpath": [],
            "runpath": [],
            "interpreter": "/lib/ld-linux-aarch64.so.1",
            "load_segments": 4,
            "dynamic_segments": 1,
            "versions_inspected": True,
            "version_requirements": [{"library": "libc.so.6", "version": "GLIBC_2.17"}],
            "version_definitions": [],
            "version_names": ["GLIBC_2.17"],
            "glibc_versions": ["2.17"],
            "maximum_glibc_version": "2.17",
            "glibc_private": False,
            "inspection_errors": [],
            "section_headers_present": True,
            "sections_inspected": True,
            "debug_sections": [],
            "has_symbol_table": False,
        }
        report.update(changes)
        return report

    def test_valid_aarch64_report(self) -> None:
        self.assertEqual(inspect_elf.validate(self.report(), True), [])

    def test_x86_64_when_explicitly_requested(self) -> None:
        report = self.report(machine=inspect_elf.EM_X86_64, machine_name="x86-64", needed=["libc.so.6"])
        self.assertEqual(inspect_elf.validate(report, False, expected_machine=inspect_elf.EM_X86_64), [])

    def test_rejects_wrong_machine_and_missing_sdl(self) -> None:
        errors = inspect_elf.validate(self.report(machine=62, machine_name="x86-64", needed=["libc.so.6"]), True)
        self.assertTrue(any("AArch64" in error for error in errors))
        self.assertTrue(any("SDL2" in error for error in errors))

    def test_rejects_build_paths_and_libstdcxx(self) -> None:
        report = self.report(needed=["libstdc++.so.6", "/tmp/build-portmaster/_work/libSDL2-2.0.so.0"], runpath=["/tmp/build"])
        errors = inspect_elf.validate(report, False)
        self.assertTrue(any("libstdc++" in error for error in errors))
        self.assertTrue(any("RPATH/RUNPATH" in error for error in errors))
        self.assertTrue(any("Absolute/build-path" in error for error in errors))

    def test_enforces_glibc_ceiling_from_all_requirements(self) -> None:
        report = self.report(
            version_requirements=[{"library": "libc.so.6", "version": "GLIBC_2.35"}],
            version_names=["GLIBC_2.35"],
            glibc_versions=["2.35"],
            maximum_glibc_version="2.35",
        )
        errors = inspect_elf.validate(report, False, "2.28")
        self.assertTrue(any("glibc 2.35" in error for error in errors))

    def test_require_stripped(self) -> None:
        report = self.report(debug_sections=[".debug_info"], has_symbol_table=True)
        errors = inspect_elf.validate(report, False, require_stripped=True)
        self.assertTrue(any("strip" in error for error in errors))
        self.assertEqual(inspect_elf.validate(self.report(), False, require_stripped=True), [])

    def test_require_stripped_fails_closed_without_sections(self) -> None:
        report = self.report(section_headers_present=False, sections_inspected=False)
        self.assertEqual(inspect_elf.validate(report, False), [])
        errors = inspect_elf.validate(report, False, require_stripped=True)
        self.assertTrue(any("Cannot prove" in error for error in errors))

    def test_explicit_static_binary_is_allowed_when_sdl_is_not_required(self) -> None:
        report = self.report(
            linkage="static",
            needed=[],
            interpreter=None,
            dynamic_segments=0,
            version_requirements=[],
            version_names=[],
            glibc_versions=[],
            maximum_glibc_version=None,
        )
        self.assertEqual(inspect_elf.validate(report, False), [])
        self.assertTrue(any("SDL2" in error for error in inspect_elf.validate(report, True)))

    def test_incomplete_fake_report_fails_closed_without_raising(self) -> None:
        errors = inspect_elf.validate({"machine": inspect_elf.EM_AARCH64, "needed": ["libc.so.6"]}, False)
        self.assertTrue(errors)
        self.assertTrue(any("PT_LOAD" in error for error in errors))
        self.assertTrue(any("versions" in error for error in errors))

    def test_missing_or_false_version_inspection_is_rejected(self) -> None:
        report = self.report(versions_inspected=False)
        self.assertTrue(any("not completely inspected" in error for error in inspect_elf.validate(report, False)))
        report = self.report()
        del report["version_requirements"]
        self.assertTrue(inspect_elf.validate(report, False))

    def test_version_parser(self) -> None:
        self.assertEqual(inspect_elf.version_tuple("2.28"), (2, 28, 0))
        self.assertEqual(inspect_elf.version_tuple("2.17.1"), (2, 17, 1))
        with self.assertRaises(ValueError):
            inspect_elf.version_tuple("GLIBC_PRIVATE")

    def test_dynamic_string_bounds(self) -> None:
        self.assertEqual(inspect_elf.c_string(b"abc\0def\0", 4), "def")
        for data, offset in ((b"abc", 0), (b"abc\0", -1), (b"abc\0", 4)):
            with self.subTest(data=data, offset=offset), self.assertRaises(ValueError):
                inspect_elf.c_string(data, offset)


class ElfSnapshotTests(unittest.TestCase):
    def test_explicit_limit_on_small_file(self) -> None:
        data = make_elf()
        with tempfile.TemporaryDirectory(prefix="minigolf-elf-limit-test-") as temporary:
            path = Path(temporary) / "small.elf"
            path.write_bytes(data)
            with mock.patch.object(inspect_elf, "SNAPSHOT_CHUNK_SIZE", 7):
                report = inspect_elf.inspect_elf(path, max_file_size=len(data))
            self.assertEqual(report["size"], len(data))
            self.assertEqual(report["linkage"], "dynamic")
            with self.assertRaisesRegex(ValueError, "safety limit"):
                inspect_elf.inspect_elf(path, max_file_size=len(data) - 1)
            with self.assertRaisesRegex(ValueError, "max_file_size"):
                inspect_elf.inspect_elf(path, max_file_size=0)

    def test_growth_during_read_is_rejected_without_large_allocation(self) -> None:
        data = make_elf()
        with tempfile.TemporaryDirectory(prefix="minigolf-elf-growth-test-") as temporary:
            path = Path(temporary) / "growing.elf"
            path.write_bytes(data)
            raw = path.open("rb")
            descriptor = os.open(path, os.O_WRONLY | os.O_APPEND | getattr(os, "O_BINARY", 0))

            class GrowOnRead:
                def __init__(self) -> None:
                    self.grown = False

                def __enter__(self) -> "GrowOnRead":
                    return self

                def __exit__(self, *args: object) -> bool:
                    return False

                def fileno(self) -> int:
                    return raw.fileno()

                def read(self, size: int) -> bytes:
                    chunk = raw.read(size)
                    if not self.grown:
                        os.write(descriptor, b"X")
                        self.grown = True
                    return chunk

            stream = GrowOnRead()
            try:
                with mock.patch.object(Path, "open", return_value=stream):
                    with self.assertRaisesRegex(RuntimeError, "changed while being read: file grew"):
                        inspect_elf.inspect_elf(path, max_file_size=len(data) + 1)
            finally:
                raw.close()
                os.close(descriptor)
            self.assertEqual(path.stat().st_size, len(data) + 1)


class ElfSegmentInspectionTests(unittest.TestCase):
    def inspect_bytes(self, data: bytes) -> dict[str, object]:
        with tempfile.TemporaryDirectory(prefix="minigolf-elf-test-") as temporary:
            path = Path(temporary) / "sample.elf"
            path.write_bytes(data)
            return inspect_elf.inspect_elf(path)

    def test_truncated_elf_is_rejected(self) -> None:
        data = make_elf()
        for cut in (20, len(data) - 1):
            with self.subTest(cut=cut), self.assertRaises(ValueError):
                self.inspect_bytes(data[:cut])

    def test_dynamic_facts_and_versions_do_not_require_sections(self) -> None:
        report = self.inspect_bytes(make_elf())
        self.assertEqual(report["linkage"], "dynamic")
        self.assertFalse(report["section_headers_present"])
        self.assertTrue(report["versions_inspected"])
        self.assertEqual(report["needed"], ["libc.so.6"])
        self.assertEqual(report["version_requirements"], [{"library": "libc.so.6", "version": "GLIBC_2.17"}])
        self.assertEqual(report["interpreter"], INTERPRETER[:-1].decode("ascii"))
        self.assertEqual(inspect_elf.validate(report, False), [])
        self.assertTrue(inspect_elf.validate(report, False, require_stripped=True))

    def test_missing_pt_load_is_non_inspectable_and_rejected(self) -> None:
        report = self.inspect_bytes(make_elf(include_load=False))
        self.assertEqual(report["linkage"], "non-inspectable")
        self.assertEqual(report["load_segments"], 0)
        self.assertFalse(report["versions_inspected"])
        self.assertTrue(any("PT_LOAD" in error for error in inspect_elf.validate(report, False)))

    def test_missing_pt_dynamic_with_interp_is_non_inspectable(self) -> None:
        report = self.inspect_bytes(make_elf(include_dynamic=False, include_interp=True))
        self.assertEqual(report["linkage"], "non-inspectable")
        self.assertFalse(report["versions_inspected"])
        self.assertTrue(inspect_elf.validate(report, False))

    def test_explicit_static_elf_is_distinguished(self) -> None:
        report = self.inspect_bytes(make_elf(include_dynamic=False, include_interp=False))
        self.assertEqual(report["linkage"], "static")
        self.assertTrue(report["versions_inspected"])
        self.assertEqual(report["version_scope"], "not-applicable-static")
        self.assertEqual(inspect_elf.validate(report, False), [])

    def test_dynamic_executable_requires_pt_interp(self) -> None:
        report = self.inspect_bytes(make_elf(include_interp=False))
        self.assertEqual(report["linkage"], "non-inspectable")
        self.assertFalse(report["versions_inspected"])
        self.assertTrue(any("PT_INTERP" in error for error in inspect_elf.validate(report, False)))

    def test_missing_needed_and_versions_fail_closed(self) -> None:
        no_needed = self.inspect_bytes(make_elf(include_needed=False))
        self.assertTrue(any("DT_NEEDED" in error for error in inspect_elf.validate(no_needed, False)))
        no_versions = self.inspect_bytes(make_elf(versions=None))
        self.assertTrue(no_versions["versions_inspected"])
        errors = inspect_elf.validate(no_versions, False)
        self.assertTrue(any("no symbol version requirements" in error for error in errors))
        self.assertTrue(any("No numeric GLIBC" in error for error in errors))

    def test_glibc_private_and_all_other_namespaces_are_collected(self) -> None:
        versions = ("GLIBC_2.17", "GLIBC_PRIVATE", "CXXABI_1.3", "GLIBCXX_3.4.29")
        report = self.inspect_bytes(make_elf(versions=versions))
        self.assertTrue(report["versions_inspected"])
        self.assertEqual(set(report["version_names"]), set(versions))
        self.assertEqual(len(report["version_requirements"]), len(versions))
        self.assertTrue(report["glibc_private"])
        errors = inspect_elf.validate(report, False)
        self.assertTrue(any("GLIBC_PRIVATE" in error for error in errors))

    def test_other_namespaces_are_not_mistaken_for_numeric_glibc(self) -> None:
        report = self.inspect_bytes(make_elf(versions=("GLIBC_2.17", "CXXABI_1.3")))
        self.assertEqual(report["glibc_versions"], ["2.17"])
        self.assertEqual(report["maximum_glibc_version"], "2.17")
        self.assertEqual(inspect_elf.validate(report, False), [])

    def test_soname_rpath_and_runpath_come_from_pt_dynamic(self) -> None:
        report = self.inspect_bytes(make_elf(soname="libminigolf.so", rpath="/one:/two", runpath="/three"))
        self.assertEqual(report["soname"], "libminigolf.so")
        self.assertEqual(report["rpath"], ["/one", "/two"])
        self.assertEqual(report["runpath"], ["/three"])
        self.assertTrue(any("RPATH/RUNPATH" in error for error in inspect_elf.validate(report, False)))

    def test_version_definitions_are_collected_without_changing_requirement_ceiling(self) -> None:
        report = self.inspect_bytes(make_elf(definitions=("MINIGOLF_1.0", "MINIGOLF_1.1")))
        self.assertEqual(
            report["version_definitions"],
            [
                {"version": "MINIGOLF_1.0", "index": 2, "role": "definition"},
                {"version": "MINIGOLF_1.1", "index": 2, "role": "dependency"},
            ],
        )
        self.assertEqual(report["maximum_glibc_version"], "2.17")
        self.assertEqual(set(report["version_names"]), {"GLIBC_2.17", "MINIGOLF_1.0", "MINIGOLF_1.1"})
        self.assertEqual(inspect_elf.validate(report, False), [])


@unittest.skipUnless((ROOT / "build-portmaster" / "minigolf").is_file(), "real AArch64 minigolf is absent")
class RealPortMasterElfTests(unittest.TestCase):
    def inspect_mutation(self, data: bytes) -> dict[str, object]:
        with tempfile.TemporaryDirectory(prefix="minigolf-real-elf-test-") as temporary:
            path = Path(temporary) / "mutated.elf"
            path.write_bytes(data)
            return inspect_elf.inspect_elf(path)

    def test_real_aarch64_binaries(self) -> None:
        for name, require_sdl in (("minigolf", True), ("minigolf-data", False)):
            path = ROOT / "build-portmaster" / name
            if not path.is_file():
                self.skipTest(f"{path} is absent")
            with self.subTest(binary=name):
                report = inspect_elf.inspect_elf(path)
                self.assertEqual(report["linkage"], "dynamic")
                self.assertTrue(report["versions_inspected"])
                self.assertEqual(inspect_elf.validate(report, require_sdl, require_stripped=True), [])

    def test_real_sectionless_and_truncated_copies(self) -> None:
        original = (ROOT / "build-portmaster" / "minigolf").read_bytes()
        expected = inspect_elf.inspect_elf(ROOT / "build-portmaster" / "minigolf")
        sectionless = bytearray(original)
        struct.pack_into("<Q", sectionless, 40, 0)  # e_shoff
        struct.pack_into("<H", sectionless, 60, 0)  # e_shnum
        struct.pack_into("<H", sectionless, 62, 0)  # e_shstrndx
        report = self.inspect_mutation(sectionless)
        self.assertEqual(report["needed"], expected["needed"])
        self.assertEqual(report["version_requirements"], expected["version_requirements"])
        self.assertTrue(report["versions_inspected"])
        self.assertEqual(inspect_elf.validate(report, False), [])
        self.assertTrue(inspect_elf.validate(report, False, require_stripped=True))
        with self.assertRaises(ValueError):
            self.inspect_mutation(original[:-1])

    def test_real_missing_load_or_dynamic_segment_is_rejected(self) -> None:
        original = (ROOT / "build-portmaster" / "minigolf").read_bytes()
        for target, description in ((inspect_elf.PT_LOAD, "PT_LOAD"), (inspect_elf.PT_DYNAMIC, "PT_DYNAMIC")):
            with self.subTest(segment=description):
                mutated = bytearray(original)
                phoff = struct.unpack_from("<Q", mutated, 32)[0]
                phentsize = struct.unpack_from("<H", mutated, 54)[0]
                phnum = struct.unpack_from("<H", mutated, 56)[0]
                found = False
                for index in range(phnum):
                    position = phoff + index * phentsize
                    if struct.unpack_from("<I", mutated, position)[0] == target:
                        struct.pack_into("<I", mutated, position, 4)  # PT_NOTE
                        found = True
                self.assertTrue(found)
                report = self.inspect_mutation(mutated)
                self.assertEqual(report["linkage"], "non-inspectable")
                self.assertFalse(report["versions_inspected"])
                self.assertTrue(any(description in error for error in inspect_elf.validate(report, False)))

    @unittest.skipUnless((ROOT / "build-linux-x64-zig" / "minigolf-data").is_file(), "real x86-64 minigolf-data is absent")
    def test_real_x86_64_data_binary_when_present(self) -> None:
        report = inspect_elf.inspect_elf(ROOT / "build-linux-x64-zig" / "minigolf-data")
        # This target is a compile-only Linux check and intentionally keeps
        # symbols. The PortMaster strip policy is tested on AArch64 above.
        self.assertEqual(report["machine"], inspect_elf.EM_X86_64)
        self.assertEqual(report["linkage"], "dynamic")
        self.assertTrue(report["versions_inspected"])
        self.assertEqual(
            inspect_elf.validate(report, False, expected_machine=inspect_elf.EM_X86_64),
            [],
        )


if __name__ == "__main__":
    unittest.main()
