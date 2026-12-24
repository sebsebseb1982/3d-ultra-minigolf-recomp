#!/usr/bin/env python3
"""Inspect ELF64 architecture and dynamic dependencies without executing them.

Dynamic facts are recovered from PT_DYNAMIC and PT_LOAD, never from section
headers.  Section headers are used only for the optional stripped-binary check.
"""

from __future__ import annotations

import argparse
import io
import json
import os
from pathlib import Path
import re
import stat
import struct
import sys
from typing import Callable, Iterable

DEFAULT_MAX_ELF_SIZE = 1024 * 1024 * 1024
SNAPSHOT_CHUNK_SIZE = 1024 * 1024

EM_AARCH64 = 183
EM_X86_64 = 62
MACHINE_NAMES = {EM_AARCH64: "AArch64", EM_X86_64: "x86-64"}
MACHINE_IDS = {"aarch64": EM_AARCH64, "x86_64": EM_X86_64}

ET_EXEC = 2
ET_DYN = 3
ELF_TYPES = {0: "ET_NONE", 1: "ET_REL", ET_EXEC: "ET_EXEC", ET_DYN: "ET_DYN", 4: "ET_CORE"}
PT_LOAD = 1
PT_DYNAMIC = 2
PT_INTERP = 3
SHT_NULL = 0
SHT_STRTAB = 3
SHT_DYNAMIC = 6
SHT_NOBITS = 8
DT_NULL = 0
DT_NEEDED = 1
DT_STRTAB = 5
DT_STRSZ = 10
DT_SONAME = 14
DT_RPATH = 15
DT_RUNPATH = 29
DT_VERSYM = 0x6FFFFFF0
DT_FLAGS_1 = 0x6FFFFFFB
DT_VERDEF = 0x6FFFFFFC
DT_VERDEFNUM = 0x6FFFFFFD
DT_VERNEED = 0x6FFFFFFE
DT_VERNEEDNUM = 0x6FFFFFFF
DF_1_PIE = 0x08000000

ELF_HEADER = struct.Struct("<16sHHIQQQIHHHHHH")
SECTION_HEADER = struct.Struct("<IIQQQQIIQQ")
DYNAMIC_ENTRY = struct.Struct("<qQ")
VERNEED_ENTRY = struct.Struct("<HHIII")
VERNAUX_ENTRY = struct.Struct("<IHHII")
VERDEF_ENTRY = struct.Struct("<HHHHIII")
VERDAUX_ENTRY = struct.Struct("<II")
PN_XNUM = 0xFFFF
SHN_XINDEX = 0xFFFF
ADDRESS_SPACE_SIZE = 1 << 64
NUMERIC_VERSION = re.compile(r"\d+\.\d+(?:\.\d+)?")
GLIBC_NUMERIC_VERSION = re.compile(r"GLIBC_(\d+\.\d+(?:\.\d+)?)")
TAG_NAMES = {
    DT_NULL: "DT_NULL",
    DT_NEEDED: "DT_NEEDED",
    DT_STRTAB: "DT_STRTAB",
    DT_STRSZ: "DT_STRSZ",
    DT_SONAME: "DT_SONAME",
    DT_RPATH: "DT_RPATH",
    DT_RUNPATH: "DT_RUNPATH",
    DT_VERSYM: "DT_VERSYM",
    DT_FLAGS_1: "DT_FLAGS_1",
    DT_VERDEF: "DT_VERDEF",
    DT_VERDEFNUM: "DT_VERDEFNUM",
    DT_VERNEED: "DT_VERNEED",
    DT_VERNEEDNUM: "DT_VERNEEDNUM",
}


def c_string(data: bytes, offset: int) -> str:
    """Read one bounded, NUL-terminated string from an ELF string table."""
    if not isinstance(offset, int) or isinstance(offset, bool) or offset < 0 or offset >= len(data):
        raise ValueError("ELF string offset is outside the string table")
    end = data.find(b"\0", offset)
    if end < 0:
        raise ValueError("Unterminated ELF dynamic string")
    return data[offset:end].decode("utf-8", errors="replace")


def version_tuple(version: str) -> tuple[int, int, int]:
    match = re.fullmatch(r"(\d+)\.(\d+)(?:\.(\d+))?", version)
    if not match:
        raise ValueError(f"Invalid version: {version}")
    return int(match.group(1)), int(match.group(2)), int(match.group(3) or 0)


def _read_snapshot(path: Path, max_file_size: int) -> bytes:
    """Read a stable regular file without allocating the configured maximum."""
    if not isinstance(max_file_size, int) or isinstance(max_file_size, bool) or max_file_size < 1:
        raise ValueError("max_file_size must be positive")
    chunks: list[bytes] = []
    total = 0
    with path.open("rb") as stream:
        before = os.fstat(stream.fileno())
        if not stat.S_ISREG(before.st_mode):
            raise ValueError(f"ELF input is not a regular file: {path}")
        if before.st_size > max_file_size:
            raise ValueError(f"ELF exceeds the {max_file_size}-byte safety limit: {path}")
        expected_size = before.st_size
        while total <= max_file_size:
            if total < expected_size:
                request = min(SNAPSHOT_CHUNK_SIZE, expected_size - total)
            else:
                # One byte beyond the initial size is enough to detect growth;
                # do not issue a read sized from a potentially huge limit.
                request = 1
            chunk = stream.read(request)
            if not chunk:
                break
            chunks.append(chunk)
            total += len(chunk)
            if total > expected_size:
                # Stop after the growth probe instead of following a file that
                # keeps growing.  The limit and fstat checks below still apply.
                break
        after = os.fstat(stream.fileno())
    if total > max_file_size:
        raise ValueError(f"ELF exceeds the {max_file_size}-byte safety limit: {path}")
    if total != expected_size:
        change = "grew" if total > expected_size else "was truncated"
        raise RuntimeError(
            f"ELF changed while being read: file {change}: {path} "
            f"(expected {expected_size} bytes, read {total})"
        )
    before_metadata = (before.st_size, before.st_mtime_ns)
    after_metadata = (after.st_size, after.st_mtime_ns)
    if before_metadata != after_metadata:
        raise RuntimeError(f"ELF changed while being read: {path}")
    return b"".join(chunks)


def _checked_slice(data: bytes, offset: int, size: int, description: str) -> bytes:
    if offset < 0 or size < 0 or offset > len(data) or size > len(data) - offset:
        raise ValueError(f"{description} lies outside the file")
    return data[offset : offset + size]


def _section_layout(data: bytes, offset: int, entry_size: int, count: int, string_index: int) -> tuple[int, bool]:
    """Validate section ranges without making them necessary for dynamic facts."""
    if offset == 0:
        if count != 0 or string_index != 0:
            raise ValueError("Invalid ELF section header metadata")
        return 0, False
    if entry_size != SECTION_HEADER.size:
        raise ValueError("Unexpected ELF64 section header size")
    first = _checked_slice(data, offset, entry_size, "Section header zero")
    first_values = SECTION_HEADER.unpack(first)
    if count == 0:
        # Extended section numbering stores the real count in sh_size of section zero.
        count = first_values[5]
        if count == 0:
            raise ValueError("Extended ELF section count is zero")
    _checked_slice(data, offset, count * entry_size, "Section header table")
    if string_index == SHN_XINDEX:
        string_index = first_values[6]
    if string_index != 0 and string_index >= count:
        raise ValueError("ELF section name string table index is out of range")
    for index in range(count):
        values = SECTION_HEADER.unpack_from(data, offset + index * entry_size)
        section_type, section_offset, section_size = values[1], values[4], values[5]
        if section_type not in (SHT_NULL, SHT_NOBITS):
            _checked_slice(data, section_offset, section_size, f"Section {index} contents")
    return count, True


def _pyelftools(data: bytes, expected_segments: int) -> tuple[object, list[object]]:
    try:
        from elftools.elf.elffile import ELFFile
    except ImportError as error:
        raise RuntimeError("pyelftools is required; install tools/requirements-portmaster.txt") from error
    try:
        elf = ELFFile(io.BytesIO(data))
        # Extended phnum would make pyelftools consult section zero.  It is
        # rejected earlier so segment inspection never depends on sections.
        segments = list(elf.iter_segments())
    except Exception as error:
        raise ValueError(f"pyelftools could not parse ELF program headers: {error}") from error
    if len(segments) != expected_segments:
        raise ValueError("ELF program header count changed while parsing")
    return elf, segments


def _optional_section_facts(elf: object, expected_count: int, present: bool) -> tuple[list[str], bool, bool, str | None]:
    if not present:
        return [], False, False, "No section header table is present"
    try:
        sections = list(elf.iter_sections())  # type: ignore[attr-defined]
        if len(sections) != expected_count:
            raise ValueError("ELF section count changed while parsing")
        debug = [section.name for section in sections if section.name.startswith((".debug", ".zdebug"))]
        has_symbols = any(section.header["sh_type"] == "SHT_SYMTAB" for section in sections)
        return debug, has_symbols, True, None
    except Exception as error:
        # Dynamic inspection remains independent of sections.  Validation that
        # requires proof of stripping will reject this incomplete evidence.
        return [], False, False, f"Section headers could not be inspected: {error}"


def _virtual_mapper(data: bytes, loads: list[object]) -> Callable[[int, int, str], int]:
    def map_virtual(address: int, size: int, description: str) -> int:
        if address < 0 or size <= 0 or address + size > ADDRESS_SPACE_SIZE:
            raise ValueError(f"Invalid virtual range for {description}")
        matches: list[int] = []
        for load in loads:
            header = load.header  # type: ignore[attr-defined]
            start = header["p_vaddr"]
            file_size = header["p_filesz"]
            if address >= start and address + size <= start + file_size:
                offset = header["p_offset"] + address - start
                _checked_slice(data, offset, size, description)
                matches.append(offset)
        if not matches:
            raise ValueError(f"{description} is not backed by a PT_LOAD file range")
        if len(set(matches)) != 1:
            raise ValueError(f"Ambiguous virtual-to-file mapping for {description}")
        return matches[0]

    return map_virtual


def _parse_interpreter(data: bytes, segments: list[object]) -> str | None:
    interpreters = [segment for segment in segments if segment.header["p_type"] == "PT_INTERP"]  # type: ignore[attr-defined]
    if not interpreters:
        return None
    if len(interpreters) != 1:
        raise ValueError("Multiple PT_INTERP segments are ambiguous")
    header = interpreters[0].header  # type: ignore[attr-defined]
    raw = _checked_slice(data, header["p_offset"], header["p_filesz"], "PT_INTERP")
    if not raw or raw[-1] != 0 or raw.count(b"\0") != 1:
        raise ValueError("PT_INTERP must contain exactly one NUL-terminated path")
    try:
        interpreter = raw[:-1].decode("utf-8")
    except UnicodeDecodeError as error:
        raise ValueError("PT_INTERP is not valid UTF-8") from error
    if not interpreter:
        raise ValueError("PT_INTERP is empty")
    return interpreter


def _dynamic_single(entries: list[tuple[int, int]], tag: int) -> int | None:
    values = [value for entry_tag, value in entries if entry_tag == tag]
    if len(values) > 1:
        name = TAG_NAMES.get(tag, f"dynamic tag {tag}")
        raise ValueError(f"Duplicate {name} entries are ambiguous")
    return values[0] if values else None


def _parse_verneed(
    data: bytes,
    entries: list[tuple[int, int]],
    map_virtual: Callable[[int, int, str], int],
    read_string: Callable[[int], str],
) -> list[dict[str, str]]:
    address = _dynamic_single(entries, DT_VERNEED)
    count = _dynamic_single(entries, DT_VERNEEDNUM)
    if address is None and count is None:
        return []
    if address is None or count is None or count <= 0:
        raise ValueError("DT_VERNEED and a positive DT_VERNEEDNUM must be present together")
    if count > len(data) // VERNEED_ENTRY.size:
        raise ValueError("DT_VERNEEDNUM exceeds the file size")
    requirements: list[dict[str, str]] = []
    current = address
    visited: set[int] = set()
    for index in range(count):
        offset = map_virtual(current, VERNEED_ENTRY.size, "DT_VERNEED entry")
        if offset in visited:
            raise ValueError("DT_VERNEED contains a loop")
        visited.add(offset)
        version, auxiliary_count, file_name, auxiliary, next_entry = VERNEED_ENTRY.unpack_from(data, offset)
        if version != 1 or auxiliary_count <= 0 or auxiliary <= 0:
            raise ValueError("Invalid ELF Verneed entry")
        if auxiliary_count > len(data) // VERNAUX_ENTRY.size:
            raise ValueError("Verneed auxiliary count exceeds the file size")
        library = read_string(file_name)
        if not library:
            raise ValueError("Empty library name in DT_VERNEED")
        auxiliary_address = current + auxiliary
        for auxiliary_index in range(auxiliary_count):
            auxiliary_offset = map_virtual(auxiliary_address, VERNAUX_ENTRY.size, "DT_VERNEED auxiliary")
            _hash, _flags, _other, name_offset, next_auxiliary = VERNAUX_ENTRY.unpack_from(data, auxiliary_offset)
            name = read_string(name_offset)
            if not name:
                raise ValueError("Empty version name in DT_VERNEED")
            requirements.append({"library": library, "version": name})
            if auxiliary_index + 1 < auxiliary_count:
                if next_auxiliary == 0:
                    raise ValueError("Truncated DT_VERNEED auxiliary chain")
                auxiliary_address += next_auxiliary
            elif next_auxiliary != 0:
                raise ValueError("Unterminated DT_VERNEED auxiliary chain")
        if index + 1 < count:
            if next_entry == 0:
                raise ValueError("Truncated DT_VERNEED entry chain")
            current += next_entry
        elif next_entry != 0:
            raise ValueError("Unterminated DT_VERNEED entry chain")
    return requirements


def _parse_verdef(
    data: bytes,
    entries: list[tuple[int, int]],
    map_virtual: Callable[[int, int, str], int],
    read_string: Callable[[int], str],
) -> list[dict[str, object]]:
    address = _dynamic_single(entries, DT_VERDEF)
    count = _dynamic_single(entries, DT_VERDEFNUM)
    if address is None and count is None:
        return []
    if address is None or count is None or count <= 0:
        raise ValueError("DT_VERDEF and a positive DT_VERDEFNUM must be present together")
    if count > len(data) // VERDEF_ENTRY.size:
        raise ValueError("DT_VERDEFNUM exceeds the file size")
    definitions: list[dict[str, object]] = []
    current = address
    visited: set[int] = set()
    for index in range(count):
        offset = map_virtual(current, VERDEF_ENTRY.size, "DT_VERDEF entry")
        if offset in visited:
            raise ValueError("DT_VERDEF contains a loop")
        visited.add(offset)
        version, _flags, version_index, auxiliary_count, _hash, auxiliary, next_entry = VERDEF_ENTRY.unpack_from(data, offset)
        if version != 1 or auxiliary_count <= 0 or auxiliary <= 0:
            raise ValueError("Invalid ELF Verdef entry")
        if auxiliary_count > len(data) // VERDAUX_ENTRY.size:
            raise ValueError("Verdef auxiliary count exceeds the file size")
        auxiliary_address = current + auxiliary
        for auxiliary_index in range(auxiliary_count):
            auxiliary_offset = map_virtual(auxiliary_address, VERDAUX_ENTRY.size, "DT_VERDEF auxiliary")
            name_offset, next_auxiliary = VERDAUX_ENTRY.unpack_from(data, auxiliary_offset)
            name = read_string(name_offset)
            if not name:
                raise ValueError("Empty version name in DT_VERDEF")
            definitions.append(
                {
                    "version": name,
                    "index": version_index,
                    "role": "definition" if auxiliary_index == 0 else "dependency",
                }
            )
            if auxiliary_index + 1 < auxiliary_count:
                if next_auxiliary == 0:
                    raise ValueError("Truncated DT_VERDEF auxiliary chain")
                auxiliary_address += next_auxiliary
            elif next_auxiliary != 0:
                raise ValueError("Unterminated DT_VERDEF auxiliary chain")
        if index + 1 < count:
            if next_entry == 0:
                raise ValueError("Truncated DT_VERDEF entry chain")
            current += next_entry
        elif next_entry != 0:
            raise ValueError("Unterminated DT_VERDEF entry chain")
    return definitions


def _version_facts(requirements: list[dict[str, str]], definitions: list[dict[str, object]]) -> dict[str, object]:
    names = {item["version"] for item in requirements}
    names.update(str(item["version"]) for item in definitions)
    glibc_versions = {
        match.group(1)
        for item in requirements
        if (match := GLIBC_NUMERIC_VERSION.fullmatch(item["version"])) is not None
    }
    ordered_glibc = sorted(glibc_versions, key=version_tuple)
    return {
        "version_requirements": sorted(requirements, key=lambda item: (item["library"], item["version"])),
        "version_definitions": definitions,
        "version_names": sorted(names),
        "glibc_versions": ordered_glibc,
        "maximum_glibc_version": ordered_glibc[-1] if ordered_glibc else None,
        "glibc_private": "GLIBC_PRIVATE" in names,
    }


def _parse_dynamic(data: bytes, dynamic: object, loads: list[object]) -> dict[str, object]:
    header = dynamic.header  # type: ignore[attr-defined]
    offset = header["p_offset"]
    size = header["p_filesz"]
    if size == 0 or size % DYNAMIC_ENTRY.size != 0:
        raise ValueError("PT_DYNAMIC size is not a non-empty array of ELF64 dynamic entries")
    _checked_slice(data, offset, size, "PT_DYNAMIC")
    entries: list[tuple[int, int]] = []
    for position in range(offset, offset + size, DYNAMIC_ENTRY.size):
        entry = DYNAMIC_ENTRY.unpack_from(data, position)
        entries.append(entry)
        if entry[0] == DT_NULL:
            break
    else:
        raise ValueError("PT_DYNAMIC has no DT_NULL terminator")

    map_virtual = _virtual_mapper(data, loads)
    string_address = _dynamic_single(entries, DT_STRTAB)
    string_size = _dynamic_single(entries, DT_STRSZ)
    if (string_address is None) != (string_size is None):
        raise ValueError("DT_STRTAB and DT_STRSZ must be present together")
    strings: bytes | None = None
    if string_address is not None and string_size is not None:
        if string_size <= 0:
            raise ValueError("DT_STRSZ must be positive")
        string_offset = map_virtual(string_address, string_size, "DT_STRTAB")
        strings = _checked_slice(data, string_offset, string_size, "DT_STRTAB")

    def read_string(string_offset: int) -> str:
        if strings is None:
            raise ValueError("Dynamic strings require DT_STRTAB and DT_STRSZ")
        return c_string(strings, string_offset)

    needed: list[str] = []
    for tag, value in entries:
        if tag == DT_NEEDED:
            name = read_string(value)
            if not name:
                raise ValueError("Empty DT_NEEDED dependency")
            needed.append(name)
    soname_offset = _dynamic_single(entries, DT_SONAME)
    soname = read_string(soname_offset) if soname_offset is not None else None
    if soname == "":
        raise ValueError("DT_SONAME is empty")
    rpath_offset = _dynamic_single(entries, DT_RPATH)
    runpath_offset = _dynamic_single(entries, DT_RUNPATH)
    rpath = read_string(rpath_offset).split(":") if rpath_offset is not None else []
    runpath = read_string(runpath_offset).split(":") if runpath_offset is not None else []
    requirements = _parse_verneed(data, entries, map_virtual, read_string)
    definitions = _parse_verdef(data, entries, map_virtual, read_string)
    facts = _version_facts(requirements, definitions)
    facts.update(
        {
            "needed": needed,
            "soname": soname,
            "rpath": rpath,
            "runpath": runpath,
            "flags_1": _dynamic_single(entries, DT_FLAGS_1) or 0,
        }
    )
    return facts


def _non_inspectable(report: dict[str, object], message: str) -> dict[str, object]:
    report["linkage"] = "non-inspectable"
    report["versions_inspected"] = False
    report["version_scope"] = "incomplete"
    report["version_requirements"] = []
    report["version_definitions"] = []
    report["version_names"] = []
    report["glibc_versions"] = []
    report["maximum_glibc_version"] = None
    report["glibc_private"] = False
    errors = report["inspection_errors"]
    assert isinstance(errors, list)
    errors.append(message)
    return report


def inspect_elf(path: Path, max_file_size: int = DEFAULT_MAX_ELF_SIZE) -> dict[str, object]:
    """Return segment-based ELF facts, or an explicitly non-inspectable report.

    At most ``max_file_size`` bytes are read from a stable regular file.
    Truncated headers/tables and out-of-file ranges raise ValueError.  A fully
    bounded ELF that cannot safely be classified returns linkage
    ``non-inspectable`` with ``versions_inspected=False``.
    """
    path = Path(path)
    data = _read_snapshot(path, max_file_size)
    if len(data) < ELF_HEADER.size or data[:4] != b"\x7fELF":
        raise ValueError(f"Not an ELF file: {path}")
    if data[4] != 2 or data[5] != 1:
        raise ValueError("Only little-endian ELF64 is supported")
    header = ELF_HEADER.unpack_from(data)
    (_ident, elf_type, machine, version, _entry, phoff, shoff, _flags, ehsize,
     phentsize, phnum, shentsize, shnum, shstrndx) = header
    if _ident[6] != 1 or version != 1 or ehsize != ELF_HEADER.size:
        raise ValueError("Unsupported ELF identification or header version")
    if phnum == PN_XNUM:
        raise ValueError("Extended program header numbering requires section headers and is not supported")
    if phentsize != 56:
        raise ValueError("Unexpected ELF64 program header size")
    if phnum and phoff < ehsize:
        raise ValueError("ELF program header table overlaps the ELF header")
    _checked_slice(data, phoff, phnum * phentsize, "Program header table")
    section_count, sections_present = _section_layout(data, shoff, shentsize, shnum, shstrndx)
    elf, segments = _pyelftools(data, phnum)
    py_header = elf.header  # type: ignore[attr-defined]
    for key, expected in (
        ("e_phoff", phoff), ("e_shoff", shoff), ("e_ehsize", ehsize),
        ("e_phentsize", phentsize), ("e_phnum", phnum), ("e_shentsize", shentsize),
        ("e_shnum", shnum), ("e_shstrndx", shstrndx),
    ):
        if py_header[key] != expected:
            raise ValueError(f"pyelftools disagrees on ELF header field {key}")

    loads: list[object] = []
    dynamics: list[object] = []
    for index, segment in enumerate(segments):
        segment_header = segment.header  # type: ignore[attr-defined]
        offset = segment_header["p_offset"]
        file_size = segment_header["p_filesz"]
        memory_size = segment_header["p_memsz"]
        virtual_address = segment_header["p_vaddr"]
        alignment = segment_header["p_align"]
        if file_size > memory_size:
            raise ValueError(f"Segment {index} has p_filesz greater than p_memsz")
        if virtual_address + memory_size > ADDRESS_SPACE_SIZE:
            raise ValueError(f"Segment {index} has an overflowing virtual range")
        _checked_slice(data, offset, file_size, f"Segment {index}")
        if alignment not in (0, 1) and alignment & (alignment - 1):
            raise ValueError(f"Segment {index} has a non-power-of-two alignment")
        if segment_header["p_type"] == "PT_LOAD":
            if alignment > 1 and virtual_address % alignment != offset % alignment:
                raise ValueError(f"PT_LOAD segment {index} has incongruent file/virtual addresses")
            loads.append(segment)
        elif segment_header["p_type"] == "PT_DYNAMIC":
            dynamics.append(segment)

    debug_sections, has_symbols, sections_inspected, section_error = _optional_section_facts(
        elf, section_count, sections_present
    )
    report: dict[str, object] = {
        "path": str(path.resolve()),
        "size": len(data),
        "class": "ELF64",
        "endianness": "little",
        "machine": machine,
        "machine_name": MACHINE_NAMES.get(machine, f"unknown({machine})"),
        "elf_type": ELF_TYPES.get(elf_type, f"unknown({elf_type})"),
        "linkage": "non-inspectable",
        "executable": elf_type == ET_EXEC,
        "needed": [],
        "soname": None,
        "rpath": [],
        "runpath": [],
        "interpreter": None,
        "load_segments": len(loads),
        "dynamic_segments": len(dynamics),
        "versions_inspected": False,
        "version_scope": "incomplete",
        "version_requirements": [],
        "version_definitions": [],
        "version_names": [],
        "glibc_versions": [],
        "maximum_glibc_version": None,
        "glibc_private": False,
        "debug_sections": debug_sections,
        "has_symbol_table": has_symbols,
        "section_headers_present": sections_present,
        "sections_inspected": sections_inspected,
        "section_error": section_error,
        "inspection_errors": [],
    }
    if not loads:
        return _non_inspectable(report, "ELF has no PT_LOAD segment")
    try:
        interpreter = _parse_interpreter(data, segments)
    except ValueError as error:
        return _non_inspectable(report, str(error))
    report["interpreter"] = interpreter
    if len(dynamics) > 1:
        return _non_inspectable(report, "Multiple PT_DYNAMIC segments are ambiguous")
    if not dynamics:
        if interpreter is not None:
            return _non_inspectable(report, "PT_INTERP exists without PT_DYNAMIC")
        if elf_type == ET_EXEC:
            # There are no dynamic versions to collect; reaching this explicit
            # static classification completes the applicable inspection.
            report["linkage"] = "static"
            report["versions_inspected"] = True
            report["version_scope"] = "not-applicable-static"
            return report
        return _non_inspectable(report, "Only ET_EXEC without PT_DYNAMIC/PT_INTERP can be confirmed static")
    if elf_type not in (ET_EXEC, ET_DYN):
        return _non_inspectable(report, "PT_DYNAMIC is only supported for ET_EXEC and ET_DYN")
    try:
        facts = _parse_dynamic(data, dynamics[0], loads)
    except (ValueError, struct.error) as error:
        return _non_inspectable(report, f"Dynamic inspection failed: {error}")
    for key in ("needed", "soname", "rpath", "runpath", "version_requirements", "version_definitions",
                "version_names", "glibc_versions", "maximum_glibc_version", "glibc_private"):
        report[key] = facts[key]
    flags_1 = facts["flags_1"]
    assert isinstance(flags_1, int)
    executable = elf_type == ET_EXEC or bool(flags_1 & DF_1_PIE) or interpreter is not None
    report["executable"] = executable
    if executable and interpreter is None:
        return _non_inspectable(report, "Dynamic executable has no valid PT_INTERP")
    report["linkage"] = "dynamic"
    report["versions_inspected"] = True
    report["version_scope"] = "complete"
    return report


def glibc_requirements(path: Path) -> list[dict[str, str]]:
    """Compatibility wrapper returning GLIBC requirements, including PRIVATE."""
    report = inspect_elf(path)
    if report["linkage"] == "non-inspectable":
        raise ValueError("; ".join(report["inspection_errors"]))  # type: ignore[arg-type]
    requirements: list[dict[str, str]] = []
    for item in report["version_requirements"]:  # type: ignore[union-attr]
        name = item["version"]
        if not name.startswith("GLIBC_"):
            continue
        match = GLIBC_NUMERIC_VERSION.fullmatch(name)
        requirements.append({"library": item["library"], "version": match.group(1) if match else name})

    def sort_key(item: dict[str, str]) -> tuple[object, ...]:
        value = item["version"]
        numeric = NUMERIC_VERSION.fullmatch(value) is not None
        return item["library"], 0 if numeric else 1, version_tuple(value) if numeric else (0, 0, 0), value

    return sorted(requirements, key=sort_key)


def section_facts(path: Path) -> tuple[list[str], bool]:
    """Compatibility wrapper for the optional section-based strip facts."""
    report = inspect_elf(path)
    if not report["section_headers_present"]:
        return [], False
    if not report["sections_inspected"]:
        raise ValueError(str(report["section_error"]))
    return list(report["debug_sections"]), bool(report["has_symbol_table"])  # type: ignore[arg-type]


def _integer(value: object) -> bool:
    return isinstance(value, int) and not isinstance(value, bool)


def validate(
    report: dict[str, object],
    require_sdl: bool,
    max_glibc: str = "2.28",
    expected_machine: int = EM_AARCH64,
    require_stripped: bool = False,
) -> list[str]:
    """Fail closed unless the report contains complete PortMaster evidence."""
    if not isinstance(report, dict):
        return ["Invalid ELF report: expected an object"]
    errors: list[str] = []
    allowed_glibc = version_tuple(max_glibc)
    required = (
        "class", "endianness", "machine", "machine_name", "elf_type", "linkage", "executable",
        "needed", "rpath", "runpath", "interpreter", "load_segments", "dynamic_segments",
        "versions_inspected", "version_requirements", "version_definitions", "version_names",
        "glibc_versions", "maximum_glibc_version", "glibc_private", "inspection_errors",
    )
    for key in required:
        if key not in report:
            errors.append(f"Missing ELF evidence: {key}")
    if report.get("class") != "ELF64" or report.get("endianness") != "little":
        errors.append("Only little-endian ELF64 evidence is accepted")

    machine = report.get("machine")
    if not _integer(machine):
        errors.append("Missing or invalid ELF machine evidence")
    elif machine != expected_machine:
        expected_name = MACHINE_NAMES.get(expected_machine, str(expected_machine))
        errors.append(f"Expected {expected_name}, got {report.get('machine_name', machine)}")
    expected_machine_name = MACHINE_NAMES.get(machine, f"unknown({machine})") if _integer(machine) else None
    if expected_machine_name is not None and report.get("machine_name") != expected_machine_name:
        errors.append("Inconsistent machine_name evidence")

    def string_list(key: str) -> list[str]:
        value = report.get(key)
        if not isinstance(value, list) or any(not isinstance(item, str) for item in value):
            errors.append(f"Missing or invalid {key} evidence")
            return []
        return value

    needed = string_list("needed")
    rpath = string_list("rpath")
    runpath = string_list("runpath")
    version_names = string_list("version_names")
    glibc_versions = string_list("glibc_versions")
    inspection_errors = string_list("inspection_errors")
    for message in inspection_errors:
        errors.append(f"ELF inspection failed: {message}")

    load_segments = report.get("load_segments")
    if not _integer(load_segments) or load_segments < 1:
        errors.append("A positive PT_LOAD segment count is required")
    dynamic_segments = report.get("dynamic_segments")
    if not _integer(dynamic_segments) or dynamic_segments < 0:
        errors.append("Missing or invalid PT_DYNAMIC segment count")
    if not isinstance(report.get("executable"), bool):
        errors.append("Missing or invalid executable classification")
    interpreter = report.get("interpreter")
    if interpreter is not None and (not isinstance(interpreter, str) or not interpreter):
        errors.append("Invalid PT_INTERP evidence")
    if report.get("versions_inspected") is not True:
        errors.append("Symbol versions were not completely inspected")

    raw_requirements = report.get("version_requirements")
    requirements: list[dict[str, str]] = []
    if not isinstance(raw_requirements, list):
        errors.append("Missing or invalid version_requirements evidence")
    else:
        for item in raw_requirements:
            if (not isinstance(item, dict) or not isinstance(item.get("library"), str)
                    or not item["library"] or not isinstance(item.get("version"), str) or not item["version"]):
                errors.append("Invalid symbol version requirement evidence")
                continue
            requirements.append({"library": item["library"], "version": item["version"]})
    raw_definitions = report.get("version_definitions")
    definitions: list[dict[str, object]] = []
    if not isinstance(raw_definitions, list):
        errors.append("Missing or invalid version_definitions evidence")
    else:
        for item in raw_definitions:
            if not isinstance(item, dict) or not isinstance(item.get("version"), str) or not item["version"]:
                errors.append("Invalid symbol version definition evidence")
                continue
            definitions.append(item)

    linkage = report.get("linkage")
    if linkage not in ("static", "dynamic"):
        errors.append("ELF linkage is not inspectable as explicitly static or dynamic")
    elif linkage == "static":
        if (report.get("elf_type") != "ET_EXEC" or report.get("executable") is not True
                or dynamic_segments != 0 or interpreter is not None):
            errors.append("Static ELF classification is inconsistent")
        if needed or requirements or definitions or version_names or glibc_versions:
            errors.append("Static ELF unexpectedly contains dynamic dependency/version evidence")
        if report.get("maximum_glibc_version") is not None or report.get("glibc_private") is not False:
            errors.append("Static ELF has inconsistent glibc evidence")
    else:
        if report.get("executable") is not True or report.get("elf_type") not in ("ET_EXEC", "ET_DYN"):
            errors.append("PortMaster requires an explicitly identified executable")
        if dynamic_segments != 1:
            errors.append("Dynamic ELF must have exactly one inspected PT_DYNAMIC segment")
        if not needed:
            errors.append("Dynamic ELF has no DT_NEEDED evidence")
        if not requirements:
            errors.append("Dynamic ELF has no symbol version requirements; cannot enforce policy")
        if not isinstance(interpreter, str) or not interpreter:
            errors.append("Dynamic executable has no PT_INTERP evidence")

    numeric_glibc = {
        match.group(1)
        for item in requirements
        if (match := GLIBC_NUMERIC_VERSION.fullmatch(item["version"])) is not None
    }
    ordered_glibc = sorted(numeric_glibc, key=version_tuple)
    computed_maximum = ordered_glibc[-1] if ordered_glibc else None
    all_names = {item["version"] for item in requirements}
    all_names.update(str(item["version"]) for item in definitions)
    computed_private = "GLIBC_PRIVATE" in all_names
    if glibc_versions != ordered_glibc:
        errors.append("Inconsistent glibc_versions evidence")
    if version_names != sorted(all_names):
        errors.append("Inconsistent version_names evidence; all namespaces must be collected")
    if report.get("glibc_private") is not computed_private:
        errors.append("Inconsistent GLIBC_PRIVATE evidence")
    if computed_private:
        errors.append("GLIBC_PRIVATE is not allowed on PortMaster")
    for name in sorted(all_names):
        if name.startswith("GLIBC_") and name != "GLIBC_PRIVATE" and not GLIBC_NUMERIC_VERSION.fullmatch(name):
            errors.append(f"Unsupported GLIBC version namespace cannot be validated: {name}")

    maximum = report.get("maximum_glibc_version")
    if maximum is not None and not isinstance(maximum, str):
        errors.append("Invalid maximum_glibc_version evidence")
    elif isinstance(maximum, str):
        try:
            version_tuple(maximum)
        except ValueError:
            errors.append("Invalid maximum_glibc_version evidence")
    if maximum != computed_maximum:
        errors.append("Inconsistent maximum_glibc_version evidence")
    if linkage == "dynamic" and computed_maximum is None:
        errors.append("No numeric GLIBC requirement is available for ceiling validation")
    if computed_maximum is not None and version_tuple(computed_maximum) > allowed_glibc:
        errors.append(f"Requires glibc {computed_maximum}, newer than allowed {max_glibc}")

    if require_sdl and "libSDL2-2.0.so.0" not in needed:
        errors.append("libSDL2-2.0.so.0 is missing from DT_NEEDED")
    if any("libstdc++" in item for item in needed):
        errors.append("libstdc++ must not be required on the device")
    if rpath or runpath:
        errors.append("RPATH/RUNPATH must be empty for PortMaster")
    if any(
        item.startswith(("/", "\\")) or re.match(r"^[A-Za-z]:[\\/]", item)
        or "_work" in item or "build-portmaster" in item
        for item in needed
    ):
        errors.append("Absolute/build-path dependency found")

    if require_stripped:
        if (report.get("section_headers_present") is not True
                or report.get("sections_inspected") is not True):
            errors.append("Cannot prove the binary is stripped without successfully inspected section headers")
        debug_sections = report.get("debug_sections")
        if not isinstance(debug_sections, list) or any(not isinstance(item, str) for item in debug_sections):
            errors.append("Missing or invalid debug_sections evidence")
            debug_sections = []
        if not isinstance(report.get("has_symbol_table"), bool):
            errors.append("Missing or invalid has_symbol_table evidence")
        if debug_sections or report.get("has_symbol_table") is True:
            errors.append("Binary contains debug sections or a symbol table; strip it for PortMaster")
    return errors


def main(argv: Iterable[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("--require-sdl", action="store_true")
    parser.add_argument("--max-glibc", default="2.28")
    parser.add_argument("--expected-machine", choices=sorted(MACHINE_IDS), default="aarch64")
    parser.add_argument("--require-stripped", action="store_true")
    parser.add_argument("--output", type=Path)
    args = parser.parse_args(argv)
    try:
        report = inspect_elf(args.binary)
        errors = validate(
            report,
            args.require_sdl,
            args.max_glibc,
            MACHINE_IDS[args.expected_machine],
            args.require_stripped,
        )
        report["errors"] = errors
        report["status"] = "ok" if not errors else "failed"
    except (OSError, ValueError, RuntimeError, struct.error) as error:
        parser.exit(1, f"error: {error}\n")
    encoded = json.dumps(report, indent=2) + "\n"
    if args.output:
        args.output.parent.mkdir(parents=True, exist_ok=True)
        args.output.write_text(encoded, encoding="utf-8", newline="\n")
    else:
        sys.stdout.write(encoded)
    print(f"{args.binary}: {report['status']} ({report['machine_name']})")
    print(f"linkage: {report['linkage']}; PT_INTERP: {report['interpreter'] or 'none'}")
    print("DT_NEEDED: " + (", ".join(report["needed"]) or "none"))
    print("glibc versions: " + (", ".join(report["glibc_versions"]) or "none"))
    print("all symbol versions: " + (", ".join(report["version_names"]) or "none"))
    print(f"debug sections: {len(report['debug_sections'])}; symbol table: {report['has_symbol_table']}")
    for error in errors:
        print(f"error: {error}", file=sys.stderr)
    return 0 if not errors else 1


if __name__ == "__main__":
    raise SystemExit(main())
