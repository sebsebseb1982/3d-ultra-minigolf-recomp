"""Palettes of the original game.

MINIGOLF.EXE holds RIFF PAL files as named PALETTE resources.  Each course also
has an RMP resource: five 256-byte color remapping tables followed by a 256
entry palette, of which ``FUN_004274c0`` installs entries 45 to 245 only.
"""

from __future__ import annotations

from pathlib import Path
import struct

COLOR_COUNT = 256
RIFF_PALETTE = struct.Struct("<4sI4s4sIHH")
RIFF_PALETTE_SIZE = RIFF_PALETTE.size + 4 * COLOR_COUNT

RMP_TABLE_COUNT = 5
RMP_PALETTE_OFFSET = RMP_TABLE_COUNT * COLOR_COUNT
RMP_SIZE = RMP_PALETTE_OFFSET + 4 * COLOR_COUNT
COURSE_FIRST_COLOR = 45
COURSE_COLOR_COUNT = 201


class PaletteError(ValueError):
    """A palette is missing or malformed."""


def _pack_rgb(entries: bytes) -> bytes:
    """Drop the flags byte of each four-byte PALETTEENTRY."""
    return b"".join(entries[i : i + 3] for i in range(0, len(entries), 4))


def course_palette(base: bytes, rmp: bytes) -> bytes:
    """Install the course colors of an RMP resource over a base palette."""
    if len(base) != 3 * COLOR_COUNT:
        raise PaletteError(f"Invalid base palette size {len(base)}")
    if len(rmp) != RMP_SIZE:
        raise PaletteError(f"Invalid RMP size {len(rmp)}, expected {RMP_SIZE}")
    colors = _pack_rgb(rmp[RMP_PALETTE_OFFSET:])
    first = 3 * COURSE_FIRST_COLOR
    end = first + 3 * COURSE_COLOR_COUNT
    return base[:first] + colors[first:end] + base[end:]


def parse_riff_palette(data: bytes) -> bytes:
    """Return 256 packed RGB triplets (768 bytes)."""
    if len(data) < RIFF_PALETTE_SIZE:
        raise PaletteError(f"Truncated RIFF palette: {len(data)} bytes")
    riff, riff_size, form, chunk, chunk_size, version, count = RIFF_PALETTE.unpack_from(data)
    if (riff, form, chunk) != (b"RIFF", b"PAL ", b"data"):
        raise PaletteError("Not a RIFF PAL resource")
    if riff_size != RIFF_PALETTE_SIZE - 8 or chunk_size != RIFF_PALETTE_SIZE - 20:
        raise PaletteError("Inconsistent RIFF palette sizes")
    if version != 0x300 or count != COLOR_COUNT:
        raise PaletteError(f"Unsupported palette version 0x{version:x}, {count} colors")
    return _pack_rgb(data[RIFF_PALETTE.size : RIFF_PALETTE_SIZE])


def load_exe_palette(executable: Path, name: str = "MINIGOLF") -> bytes:
    """Read a named PALETTE resource statically; the executable is never run."""
    import pefile

    try:
        with pefile.PE(str(executable)) as image:
            root = getattr(image, "DIRECTORY_ENTRY_RESOURCE", None)
            available = []
            for kind in root.entries if root else ():
                if str(kind.name) != "PALETTE":
                    continue
                for resource in kind.directory.entries:
                    available.append(str(resource.name))
                    if available[-1].upper() == name.upper():
                        block = resource.directory.entries[0].data.struct
                        return parse_riff_palette(
                            image.get_data(block.OffsetToData, block.Size)
                        )
    except pefile.PEFormatError as error:
        raise PaletteError(f"{executable} is not a valid PE file: {error}") from error
    raise PaletteError(
        f"No PALETTE resource {name!r}; available: {', '.join(available) or 'none'}"
    )
