"""Statically inspect and explicitly extract resources from DLX DLLs.

The target is parsed as data with :mod:`pefile`; it is never loaded or executed.
Dialog and string resources are extracted as their original, undecoded bytes.
Bitmap extraction converts packed, uncompressed Windows DIBs to BMP files by
adding a 14-byte BITMAPFILEHEADER.  No output is written unless extraction was
explicitly requested.
"""

from __future__ import annotations

import argparse
from dataclasses import dataclass
import errno
import json
import os
from pathlib import Path
import stat
import struct
import sys
import tempfile
from typing import Any, Iterable, Iterator

RT_BITMAP = 2
RT_DIALOG = 5
RT_STRING = 6

_RESOURCE_TYPE_NAMES = {
    1: "RT_CURSOR",
    2: "RT_BITMAP",
    3: "RT_ICON",
    4: "RT_MENU",
    5: "RT_DIALOG",
    6: "RT_STRING",
    9: "RT_ACCELERATOR",
    10: "RT_RCDATA",
    11: "RT_MESSAGETABLE",
    12: "RT_GROUP_CURSOR",
    14: "RT_GROUP_ICON",
    16: "RT_VERSION",
    24: "RT_MANIFEST",
}
_EXTRACTABLE_TYPES = {RT_BITMAP, RT_DIALOG, RT_STRING}
_RESOURCE_DIRECTORY_INDEX = 2
_IMAGE_FILE_DLL = 0x2000
_BMP_FILE_HEADER_SIZE = 14
_SUPPORTED_DIB_HEADERS = {40, 52, 56, 108, 124}
_MAX_FILE_SIZE = 1024 * 1024 * 1024
_MAX_OUTPUT_SIZE = 256 * 1024 * 1024
_MAX_RESOURCES = 100_000
_MAX_RESOURCE_NAME_BYTES = 64
_READ_CHUNK_SIZE = 1024 * 1024


class DLXFormatError(ValueError):
    """The PE resource tree or a DIB payload is malformed or unsupported."""


@dataclass(frozen=True)
class Resource:
    """One language-specific resource and its validated raw file range."""

    type_id: int | None
    type_name: str | None
    name_id: int | None
    name: str | None
    language_id: int
    rva: int
    offset: int
    size: int

    @property
    def type_label(self) -> str:
        if self.type_id is None:
            return self.type_name or "UNKNOWN"
        return _RESOURCE_TYPE_NAMES.get(self.type_id, f"ID{self.type_id}")

    @property
    def name_label(self) -> str:
        return self.name if self.name is not None else str(self.name_id)

    @property
    def identity(self) -> tuple[object, ...]:
        return (
            self.type_id,
            self.type_name,
            self.name_id,
            self.name,
            self.language_id,
        )

    def as_dict(self) -> dict[str, object]:
        return {
            "type": self.type_label,
            "type_id": self.type_id,
            "type_name": self.type_name,
            "name": self.name,
            "name_id": self.name_id,
            "language_id": self.language_id,
            "rva": self.rva,
            "offset": self.offset,
            "size": self.size,
        }


@dataclass(frozen=True)
class DIBInfo:
    """Validated layout of a packed, uncompressed Windows DIB."""

    header_size: int
    width: int
    height: int
    planes: int
    bits_per_pixel: int
    compression: int
    image_size: int
    colors_used: int
    palette_colors: int
    palette_size: int
    stride: int
    pixel_offset: int
    pixel_size: int

    @property
    def pixel_height(self) -> int:
        return abs(self.height)

    @property
    def bmp_pixel_offset(self) -> int:
        return _BMP_FILE_HEADER_SIZE + self.pixel_offset

    def as_dict(self) -> dict[str, object]:
        return {
            "header_size": self.header_size,
            "width": self.width,
            "height": self.height,
            "planes": self.planes,
            "bits_per_pixel": self.bits_per_pixel,
            "compression": self.compression,
            "image_size": self.image_size,
            "colors_used": self.colors_used,
            "palette_colors": self.palette_colors,
            "palette_size": self.palette_size,
            "stride": self.stride,
            "pixel_offset": self.pixel_offset,
            "bmp_pixel_offset": self.bmp_pixel_offset,
            "pixel_size": self.pixel_size,
        }


def inspect_dib(data: bytes | bytearray | memoryview) -> DIBInfo:
    """Validate a packed BI_RGB DIB and return its layout.

    BITMAPINFOHEADER and the compatible V2/V3/V4/V5 header sizes are accepted.
    Compressed DIBs, bitfields and OS/2 core headers are deliberately rejected.
    ``pixel_offset`` is relative to the DIB, not to the future BMP file.
    """

    raw = bytes(data)
    if len(raw) < 4:
        raise DLXFormatError("DIB is shorter than its header-size field")
    header_size = struct.unpack_from("<I", raw, 0)[0]
    if header_size not in _SUPPORTED_DIB_HEADERS:
        raise DLXFormatError(f"unsupported DIB header size: {header_size}")
    if len(raw) < header_size:
        raise DLXFormatError("DIB is truncated inside its information header")

    (
        _,
        width,
        height,
        planes,
        bits_per_pixel,
        compression,
        image_size,
        _,
        _,
        colors_used,
        _,
    ) = struct.unpack_from("<IiiHHIIiiII", raw, 0)
    if width <= 0:
        raise DLXFormatError(f"invalid DIB width: {width}")
    if height == 0 or height == -0x80000000:
        raise DLXFormatError(f"invalid DIB height: {height}")
    if planes != 1:
        raise DLXFormatError(f"invalid DIB plane count: {planes}")
    if bits_per_pixel not in {1, 4, 8, 16, 24, 32}:
        raise DLXFormatError(f"unsupported DIB bits per pixel: {bits_per_pixel}")
    if compression != 0:
        raise DLXFormatError(
            f"unsupported DIB compression {compression}; only BI_RGB (0) is safe"
        )

    if bits_per_pixel <= 8:
        maximum_colors = 1 << bits_per_pixel
        palette_colors = colors_used or maximum_colors
        if palette_colors > maximum_colors:
            raise DLXFormatError(
                f"DIB palette has {palette_colors} colors; maximum is {maximum_colors}"
            )
    else:
        palette_colors = colors_used
    palette_size = palette_colors * 4
    pixel_offset = header_size + palette_size

    stride = ((width * bits_per_pixel + 31) // 32) * 4
    pixel_size = stride * abs(height)
    if pixel_size > 0xFFFFFFFF:
        raise DLXFormatError("DIB pixel array exceeds the BMP 32-bit size field")
    if image_size not in {0, pixel_size}:
        raise DLXFormatError(
            f"DIB image size {image_size} does not match stride*height {pixel_size}"
        )
    pixel_end = pixel_offset + pixel_size
    if pixel_offset > len(raw) or pixel_end > len(raw):
        raise DLXFormatError(
            "DIB pixel array is out of bounds: "
            f"need bytes through {pixel_end}, have {len(raw)}"
        )

    return DIBInfo(
        header_size=header_size,
        width=width,
        height=height,
        planes=planes,
        bits_per_pixel=bits_per_pixel,
        compression=compression,
        image_size=image_size,
        colors_used=colors_used,
        palette_colors=palette_colors,
        palette_size=palette_size,
        stride=stride,
        pixel_offset=pixel_offset,
        pixel_size=pixel_size,
    )


def dib_to_bmp(data: bytes | bytearray | memoryview) -> bytes:
    """Return a real BMP by prepending a validated 14-byte file header."""

    raw = bytes(data)
    info = inspect_dib(raw)
    file_size = _BMP_FILE_HEADER_SIZE + len(raw)
    pixel_offset = info.bmp_pixel_offset
    if file_size > 0xFFFFFFFF or pixel_offset > 0xFFFFFFFF:
        raise DLXFormatError("BMP exceeds its 32-bit file header fields")
    file_header = struct.pack(
        "<2sIHHI", b"BM", file_size, 0, 0, pixel_offset
    )
    return file_header + raw


def _open_pe(data: bytes) -> Any:
    try:
        import pefile
    except ImportError as error:
        raise RuntimeError(
            "pefile is required; install tools/requirements-analysis.txt"
        ) from error

    pe = None
    try:
        pe = pefile.PE(data=data, fast_load=True)
        pe.parse_data_directories(
            directories=[
                pefile.DIRECTORY_ENTRY["IMAGE_DIRECTORY_ENTRY_RESOURCE"]
            ]
        )
        return pe
    except Exception as error:
        if pe is not None:
            pe.close()
        raise DLXFormatError(f"invalid PE/DLX: {error}") from error


def _rva_to_offset(pe: Any, data: bytes, rva: int, size: int) -> int:
    if rva < 0 or size <= 0 or rva + size > 0x100000000:
        raise DLXFormatError(f"invalid resource RVA/size: 0x{rva:x}/{size}")

    for section in pe.sections:
        section_rva = int(section.VirtualAddress)
        raw_size = int(section.SizeOfRawData)
        raw_offset = int(section.PointerToRawData)
        delta = rva - section_rva
        if delta < 0 or delta + size > raw_size:
            continue
        offset = raw_offset + delta
        if raw_offset < 0 or offset < 0 or offset + size > len(data):
            raise DLXFormatError(
                f"resource raw range is out of bounds: 0x{offset:x}/{size}"
            )
        return offset

    headers_size = int(pe.OPTIONAL_HEADER.SizeOfHeaders)
    if rva < headers_size and rva + size <= min(headers_size, len(data)):
        return rva
    raise DLXFormatError(
        f"resource RVA 0x{rva:x} with size {size} is outside raw PE data"
    )


def _entry_identity(entry: Any, description: str) -> tuple[int | None, str | None]:
    entry_id = getattr(entry, "id", None)
    raw_name = getattr(entry, "name", None)
    if (entry_id is None) == (raw_name is None):
        raise DLXFormatError(f"{description} must have exactly one ID or name")
    if raw_name is None:
        return int(entry_id), None

    if isinstance(raw_name, bytes):
        if len(raw_name) % 2:
            raise DLXFormatError(f"{description} has an odd UTF-16 name length")
        name = raw_name.decode("utf-16le")
    else:
        name = str(raw_name)
    if not name or "\x00" in name:
        raise DLXFormatError(f"{description} has an empty or NUL-containing name")
    return None, name


def _entries(directory: Any, description: str) -> Iterable[Any]:
    entries = getattr(directory, "entries", None)
    if entries is None:
        raise DLXFormatError(f"{description} is not a resource directory")
    return entries


def _parse_resources(data: bytes) -> tuple[Resource, ...]:
    pe = _open_pe(data)
    try:
        if not int(pe.FILE_HEADER.Characteristics) & _IMAGE_FILE_DLL:
            raise DLXFormatError("target is not marked as a DLL")
        directory = pe.OPTIONAL_HEADER.DATA_DIRECTORY[_RESOURCE_DIRECTORY_INDEX]
        directory_rva = int(directory.VirtualAddress)
        directory_size = int(directory.Size)
        root = getattr(pe, "DIRECTORY_ENTRY_RESOURCE", None)
        if not directory_rva and not directory_size:
            return ()
        if root is None:
            raise DLXFormatError("PE has a resource directory that pefile could not parse")
        _rva_to_offset(pe, data, directory_rva, directory_size)

        resources: list[Resource] = []
        seen: set[tuple[object, ...]] = set()
        for type_entry in _entries(root, "resource root"):
            type_id, type_name = _entry_identity(type_entry, "resource type")
            type_directory = getattr(type_entry, "directory", None)
            for name_entry in _entries(type_directory, "resource type"):
                name_id, name = _entry_identity(name_entry, "resource name")
                name_directory = getattr(name_entry, "directory", None)
                for language_entry in _entries(name_directory, "resource name"):
                    language_id, language_name = _entry_identity(
                        language_entry, "resource language"
                    )
                    if language_id is None or language_name is not None:
                        raise DLXFormatError("resource language must be numeric")
                    data_entry = getattr(language_entry, "data", None)
                    data_struct = getattr(data_entry, "struct", None)
                    if data_struct is None:
                        raise DLXFormatError("resource language has no data entry")
                    rva = int(data_struct.OffsetToData)
                    size = int(data_struct.Size)
                    offset = _rva_to_offset(pe, data, rva, size)
                    resource = Resource(
                        type_id=type_id,
                        type_name=type_name,
                        name_id=name_id,
                        name=name,
                        language_id=language_id,
                        rva=rva,
                        offset=offset,
                        size=size,
                    )
                    if resource.identity in seen:
                        raise DLXFormatError(
                            "duplicate resource identity: "
                            f"{resource.type_label}/{resource.name_label}/{language_id}"
                        )
                    seen.add(resource.identity)
                    resources.append(resource)
                    if len(resources) > _MAX_RESOURCES:
                        raise DLXFormatError(
                            f"resource count exceeds the {_MAX_RESOURCES} safety limit"
                        )
        return tuple(resources)
    finally:
        pe.close()


class DLXFile:
    """An in-memory, read-only snapshot of a DLX and its resource inventory."""

    def __init__(
        self, data: bytes | bytearray | memoryview, *, max_file_size: int = _MAX_FILE_SIZE
    ) -> None:
        if max_file_size <= 0:
            raise ValueError("max_file_size must be positive")
        # A memoryview's length counts elements, while bytes(data) copies nbytes.
        data_size = data.nbytes if isinstance(data, memoryview) else len(data)
        if data_size > max_file_size:
            raise DLXFormatError(
                f"DLX exceeds the {max_file_size}-byte input safety limit"
            )
        self._data = data if isinstance(data, bytes) else bytes(data)
        self.resources = _parse_resources(self._data)
        self._resource_set = frozenset(self.resources)

    @classmethod
    def from_path(
        cls, path: str | os.PathLike[str], *, max_file_size: int = _MAX_FILE_SIZE
    ) -> "DLXFile":
        if max_file_size <= 0:
            raise ValueError("max_file_size must be positive")
        source = Path(path)
        with source.open("rb") as stream:
            file_stat = os.fstat(stream.fileno())
            if not stat.S_ISREG(file_stat.st_mode):
                raise OSError(f"DLX input is not a regular file: {source}")
            file_size = file_stat.st_size
            if file_size > max_file_size:
                raise DLXFormatError(
                    f"DLX exceeds the {max_file_size}-byte input safety limit"
                )

            # Never size a read from max_file_size: a small file must not trigger
            # a huge allocation.  The extra byte and second fstat detect growth.
            data = bytearray()
            while len(data) < file_size:
                read_size = min(_READ_CHUNK_SIZE, file_size - len(data))
                chunk = stream.read(read_size)
                if not chunk:
                    raise DLXFormatError(
                        f"DLX input changed while being read: {source}"
                    )
                if len(chunk) > read_size:
                    raise DLXFormatError("DLX input exceeded its bounded read chunk")
                data.extend(chunk)
                if len(data) > max_file_size:
                    raise DLXFormatError(
                        f"DLX exceeds the {max_file_size}-byte input safety limit"
                    )
            if stream.read(1):
                raise DLXFormatError(f"DLX input grew while being read: {source}")
            if os.fstat(stream.fileno()).st_size != file_size:
                raise DLXFormatError(
                    f"DLX input changed while being read: {source}"
                )
        return cls(data, max_file_size=max_file_size)

    def __iter__(self) -> Iterator[Resource]:
        return iter(self.resources)

    def read(self, resource: Resource) -> bytes:
        """Return one inventoried resource after rechecking its raw bounds."""

        if resource not in self._resource_set:
            raise ValueError("resource does not belong to this DLX snapshot")
        end = resource.offset + resource.size
        if (
            resource.offset < 0
            or resource.size < 0
            or end < resource.offset
            or end > len(self._data)
        ):
            raise DLXFormatError("resource raw range is out of bounds")
        return self._data[resource.offset : end]


def normalize_resource_type(value: int | str) -> int:
    """Normalize an explicit extraction type; no type is implicit."""

    if isinstance(value, int) and not isinstance(value, bool):
        if value in _EXTRACTABLE_TYPES:
            return value
    else:
        text = str(value).strip().upper().replace("-", "_")
        aliases = {
            "2": RT_BITMAP,
            "BITMAP": RT_BITMAP,
            "RT_BITMAP": RT_BITMAP,
            "5": RT_DIALOG,
            "DIALOG": RT_DIALOG,
            "RT_DIALOG": RT_DIALOG,
            "6": RT_STRING,
            "STRING": RT_STRING,
            "RT_STRING": RT_STRING,
        }
        if text in aliases:
            return aliases[text]
    raise ValueError("extraction type must be RT_DIALOG, RT_STRING or RT_BITMAP")


def _safe_component(value: str) -> str:
    encoded = value.encode("utf-8")
    if not encoded or len(encoded) > _MAX_RESOURCE_NAME_BYTES:
        raise ValueError(
            f"resource name must contain 1 to {_MAX_RESOURCE_NAME_BYTES} UTF-8 bytes"
        )
    pieces: list[str] = []
    for byte in encoded:
        if (
            ord("A") <= byte <= ord("Z")
            or ord("a") <= byte <= ord("z")
            or ord("0") <= byte <= ord("9")
            or byte in {ord("-"), ord("_")}
        ):
            pieces.append(chr(byte))
        else:
            pieces.append(f"%{byte:02X}")
    return "".join(pieces)


def _resource_filename(resource: Resource, extension: str) -> str:
    if resource.name is not None:
        identity = f"name-{_safe_component(resource.name)}"
    else:
        identity = f"id-{resource.name_id}"
    return f"{resource.type_label}.{identity}.{resource.language_id}.{extension}"


def _output_directory(path: str | os.PathLike[str]) -> Path:
    root = Path(path)
    if not root.exists():
        raise FileNotFoundError(f"output directory does not exist: {root}")
    if not root.is_dir():
        raise NotADirectoryError(f"output path is not a directory: {root}")
    return root.resolve(strict=True)


def _validate_new_output_path(path: Path) -> None:
    if path.name in {"", ".", ".."}:
        raise ValueError(f"invalid output filename: {path}")
    parent = path.parent
    if not parent.exists():
        raise FileNotFoundError(f"output directory does not exist: {parent}")
    if not parent.is_dir():
        raise NotADirectoryError(f"output parent is not a directory: {parent}")
    if os.path.lexists(path):
        raise FileExistsError(
            errno.EEXIST, "refusing to overwrite an existing output", os.fspath(path)
        )


def atomic_write(path: str | os.PathLike[str], data: bytes | bytearray | memoryview) -> Path:
    """Atomically publish a new file without ever replacing an existing path.

    The temporary file is written and fsynced in the destination directory.
    A same-filesystem hard link publishes it atomically and fails if the
    destination appeared meanwhile.  No unsafe replace/rename fallback is used.
    """

    destination = Path(path)
    _validate_new_output_path(destination)
    payload = bytes(data)
    descriptor, temporary_name = tempfile.mkstemp(
        prefix=".dlx-", suffix=".tmp", dir=destination.parent
    )
    temporary = Path(temporary_name)
    open_descriptor: int | None = descriptor
    try:
        stream = os.fdopen(descriptor, "wb")
        open_descriptor = None
        with stream:
            stream.write(payload)
            stream.flush()
            os.fsync(stream.fileno())
        _validate_new_output_path(destination)
        os.link(temporary, destination)
    finally:
        if open_descriptor is not None:
            os.close(open_descriptor)
        try:
            temporary.unlink()
        except FileNotFoundError:
            pass
    return destination


def extract_resources(
    dlx: DLXFile,
    resource_types: Iterable[int | str] | int | str,
    output_dir: str | os.PathLike[str],
    *,
    raw_bitmaps: bool = False,
    max_output_size: int = _MAX_OUTPUT_SIZE,
) -> list[Path]:
    """Extract explicitly selected types, converting bitmaps to BMP by default.

    The output directory must already exist.  Every payload and destination is
    validated before the first write.  Retained payloads have a cumulative byte
    budget, including BMP headers and each overlapping resource range.  Atomicity
    and no-overwrite guarantees are per file; a batch is not rolled back if a
    later operating-system write fails.
    """

    if max_output_size <= 0:
        raise ValueError("max_output_size must be positive")
    values = (
        [resource_types]
        if isinstance(resource_types, (int, str))
        else list(resource_types)
    )
    if not values:
        raise ValueError("at least one explicit resource type is required")
    wanted = {normalize_resource_type(value) for value in values}
    root = _output_directory(output_dir)

    # Reserve the complete output size before reading any payload.  In
    # particular, overlapping input ranges still consume one budget per output.
    pending: list[tuple[Path, Resource, bool, int]] = []
    destinations: set[str] = set()
    total_size = 0
    for resource in dlx.resources:
        if resource.type_id not in wanted:
            continue
        convert_bitmap = resource.type_id == RT_BITMAP and not raw_bitmaps
        if resource.type_id == RT_BITMAP:
            extension = "bmp" if convert_bitmap else "dib"
        else:
            extension = "bin"
        output_size = resource.size + (
            _BMP_FILE_HEADER_SIZE if convert_bitmap else 0
        )
        total_size += output_size
        if total_size > max_output_size:
            raise DLXFormatError(
                "cumulative extraction size exceeds the "
                f"{max_output_size}-byte output safety limit"
            )
        destination = root / _resource_filename(resource, extension)
        if destination.parent != root:
            raise ValueError(f"resource output escapes its directory: {destination}")
        _validate_new_output_path(destination)
        collision_key = os.fspath(destination).casefold()
        if collision_key in destinations:
            raise ValueError(f"case-insensitive output collision: {destination}")
        destinations.add(collision_key)
        pending.append((destination, resource, convert_bitmap, output_size))

    jobs: list[tuple[Path, bytes]] = []
    for destination, resource, convert_bitmap, output_size in pending:
        payload = dlx.read(resource)
        if convert_bitmap:
            payload = dib_to_bmp(payload)
        if len(payload) != output_size:
            raise DLXFormatError("resource payload size changed during extraction")
        jobs.append((destination, payload))

    written: list[Path] = []
    for destination, payload in jobs:
        written.append(atomic_write(destination, payload))
    return written


def _type_argument(value: str) -> int:
    try:
        return normalize_resource_type(value)
    except ValueError as error:
        raise argparse.ArgumentTypeError(str(error)) from error


def main(argv: Iterable[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("target", type=Path, help="DLX file to inspect read-only")
    parser.add_argument(
        "--extract",
        action="append",
        default=[],
        type=_type_argument,
        metavar="TYPE",
        help="extract RT_DIALOG, RT_STRING and/or RT_BITMAP; repeatable",
    )
    parser.add_argument(
        "--output-dir",
        type=Path,
        help="existing directory for explicitly requested extraction",
    )
    parser.add_argument(
        "--raw-bitmap",
        action="store_true",
        help="write original DIB bytes instead of converting RT_BITMAP to BMP",
    )
    args = parser.parse_args(argv)
    if args.extract and args.output_dir is None:
        parser.error("--extract requires --output-dir")
    if not args.extract and args.output_dir is not None:
        parser.error("--output-dir is only valid with explicit --extract")
    if args.raw_bitmap and RT_BITMAP not in args.extract:
        parser.error("--raw-bitmap requires explicit --extract RT_BITMAP")

    try:
        dlx = DLXFile.from_path(args.target)
        extracted: list[Path] = []
        if args.extract:
            extracted = extract_resources(
                dlx,
                args.extract,
                args.output_dir,
                raw_bitmaps=args.raw_bitmap,
            )
        result: dict[str, object] = {
            "target": str(args.target.resolve()),
            "resources": [resource.as_dict() for resource in dlx.resources],
        }
        if args.extract:
            result["extracted"] = [os.fspath(path) for path in extracted]
    except (OSError, RuntimeError, ValueError) as error:
        parser.exit(1, f"error: {error}\n")

    sys.stdout.write(json.dumps(result, indent=2, ensure_ascii=False) + "\n")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
