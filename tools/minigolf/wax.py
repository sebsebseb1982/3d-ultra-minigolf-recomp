"""Read Sierra WAX audio and convert it to PCM16 WAV without changing the source.

The ADPCM decoder implements the documented Sierra variant: zero initial
predictor/index, low nibble before high nibble, and the combined SoX delta
expression.  Its 89-entry step table is checked against the v1.1 EXE, and real
mono files are compared with a separate decoder using the table extracted from
that EXE.  This is not independent SoX/RBXIT validation.  In particular, the
round-robin nibble/channel layout used for multichannel ADPCM remains an
explicit, unverified assumption; every multichannel file therefore carries a
review warning.

No input file is ever rewritten.  The command-line converter requires an
explicit output and refuses to replace an existing file unless --overwrite is
given.  Input and output limits are checked before allocating decode buffers.
"""

from __future__ import annotations

import argparse
from dataclasses import dataclass
import io
import json
import os
from pathlib import Path
import struct
import sys
import tempfile
from typing import Iterable
import wave

MAGIC = b"WAX:"
TYPE_PCM = 1
TYPE_ADPCM = 4
HEADER_STRUCT = struct.Struct("<4sIIHHIIHH2s")
HEADER_SIZE = HEADER_STRUCT.size
WAV_HEADER_SIZE = 44
DEFAULT_MAX_INPUT_SIZE = 64 * 1024 * 1024
DEFAULT_MAX_OUTPUT_SIZE = 256 * 1024 * 1024
MAX_CHANNELS = 8

_WINDOWS_FORBIDDEN_CHARACTERS = frozenset('<>:"/\\|?*')
_DOS_RESERVED_NAMES = frozenset(
    ["CON", "PRN", "AUX", "NUL", "CLOCK$", "CONIN$", "CONOUT$"]
    + [f"COM{number}" for number in range(1, 10)]
    + [f"LPT{number}" for number in range(1, 10)]
    + ["COM¹", "COM²", "COM³", "LPT¹", "LPT²", "LPT³"]
)

INDEX_TABLE = (-1, -1, -1, -1, 2, 4, 6, 8)
# All 89 uint16 little-endian values verified at file offset 0x58708 in
# patched-game-1.1/MINIGOLF-v1.1.EXE; notably indexes 18 and 19 are 41 and 45.
STEP_TABLE = (
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31,
    34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130,
    143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449,
    494, 544, 598, 658, 724, 796, 876, 963, 1060, 1166, 1282, 1411,
    1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026,
    4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487,
    12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794,
    32767,
)


class WaxError(ValueError):
    """A WAX file is malformed, unsupported, or exceeds a safety limit."""


@dataclass(frozen=True)
class WaxFile:
    """Parsed header and payload; ``datasize`` is the untrusted declaration."""

    wax_type: int
    datasize: int
    format_tag: int
    channels: int
    sample_rate: int
    avg_bytes_per_sec: int
    block_align: int
    bits_per_sample: int
    ck_id: bytes
    payload: bytes
    warnings: tuple[str, ...]

    @property
    def type_name(self) -> str:
        return "PCM" if self.wax_type == TYPE_PCM else "ADPCM"

    @property
    def stored_size(self) -> int:
        return len(self.payload)

    @property
    def file_size(self) -> int:
        return HEADER_SIZE + self.stored_size

    def as_dict(self) -> dict[str, object]:
        return {
            "type": self.wax_type,
            "type_name": self.type_name,
            "datasize": self.datasize,
            "stored_size": self.stored_size,
            "file_size": self.file_size,
            "format_tag": self.format_tag,
            "channels": self.channels,
            "sample_rate": self.sample_rate,
            "avg_bytes_per_sec": self.avg_bytes_per_sec,
            "block_align": self.block_align,
            "bits_per_sample": self.bits_per_sample,
            "ck_id": self.ck_id.decode("ascii", errors="backslashreplace"),
            "ck_id_hex": self.ck_id.hex(),
            "warnings": list(self.warnings),
        }


@dataclass(frozen=True)
class ConversionResult:
    source: Path
    destination: Path
    input_size: int
    output_size: int
    warnings: tuple[str, ...]


class AdpcmDecoder:
    """Mutable predictor/index state for one Sierra ADPCM channel."""

    __slots__ = ("predictor", "index")

    def __init__(self) -> None:
        self.predictor = 0
        self.index = 0

    def decode(self, code: int) -> int:
        """Decode one four-bit code and return its signed PCM16 sample."""
        if not 0 <= code <= 15:
            raise ValueError(f"ADPCM code outside 0..15: {code}")
        magnitude = code & 7
        step = STEP_TABLE[self.index]
        delta = (step * (2 * magnitude + 1)) >> 3
        if code & 8:
            self.predictor -= delta
        else:
            self.predictor += delta
        self.predictor = max(-32768, min(32767, self.predictor))
        self.index = max(0, min(88, self.index + INDEX_TABLE[magnitude]))
        return self.predictor


def _validate_limit(value: int, name: str) -> None:
    if not isinstance(value, int) or isinstance(value, bool) or value < 0:
        raise ValueError(f"{name} must be a non-negative integer")


def _validate_channels(channels: int, maximum: int) -> None:
    if not isinstance(maximum, int) or isinstance(maximum, bool) or maximum < 1:
        raise ValueError("max_channels must be a positive integer")
    if not 1 <= channels <= maximum:
        raise WaxError(f"Invalid channel count {channels}; allowed range is 1..{maximum}")


def parse_wax(
    data: bytes | bytearray | memoryview,
    *,
    max_input_size: int = DEFAULT_MAX_INPUT_SIZE,
    max_channels: int = MAX_CHANNELS,
) -> WaxFile:
    """Parse and validate a bounded in-memory WAX file.

    ADPCM ``datasize`` describes decoded audio in the reference format, not
    necessarily the stored nibble count.  A mismatch is consequently a warning
    and never controls allocation or truncation.  PCM is stricter because its
    stored and declared byte counts have the same meaning.
    """
    _validate_limit(max_input_size, "max_input_size")
    _validate_channels(1, max_channels)
    if len(data) > max_input_size:
        raise WaxError(
            f"WAX input has {len(data)} bytes; limit is {max_input_size} bytes"
        )
    if len(data) < HEADER_SIZE:
        raise WaxError(
            f"Truncated WAX header: expected {HEADER_SIZE} bytes, got {len(data)}"
        )

    (
        magic,
        wax_type,
        datasize,
        format_tag,
        channels,
        sample_rate,
        avg_bytes_per_sec,
        block_align,
        bits_per_sample,
        ck_id,
    ) = HEADER_STRUCT.unpack_from(data)
    if magic != MAGIC:
        raise WaxError(f"Bad WAX magic: expected {MAGIC!r}, got {magic!r}")
    if wax_type not in (TYPE_PCM, TYPE_ADPCM):
        raise WaxError(f"Unsupported WAX type {wax_type}; expected 1 (PCM) or 4 (ADPCM)")
    _validate_channels(channels, max_channels)
    if sample_rate == 0:
        raise WaxError("Invalid WAX sample rate: zero")

    payload = bytes(data[HEADER_SIZE:])
    warnings: list[str] = []
    if ck_id != b"da":
        warnings.append(f"Unexpected ckID {ck_id!r} (expected b'da'); manual review recommended")
    if channels != 1:
        warnings.append(
            f"Multichannel WAX ({channels} channels): channel order and ADPCM "
            "nibble/state interleaving are unverified; review output against SoX"
        )
    if format_tag != 1:
        warnings.append(f"Unexpected WAX format tag {format_tag}; manual review recommended")

    bytes_per_output_sample = 2 if wax_type == TYPE_ADPCM else bits_per_sample // 8
    if wax_type == TYPE_PCM:
        if format_tag != 1:
            raise WaxError(f"Unsupported PCM format tag {format_tag}; expected 1")
        if bits_per_sample not in (8, 16):
            raise WaxError(
                f"Unsupported PCM width {bits_per_sample}; only 8-bit unsigned "
                "and 16-bit signed little-endian input are implemented"
            )
        frame_align = channels * (bits_per_sample // 8)
        if len(payload) % frame_align:
            raise WaxError(
                f"PCM payload size {len(payload)} is not aligned to {frame_align}-byte frames"
            )
        if datasize != len(payload):
            raise WaxError(
                f"PCM datasize {datasize} does not match stored payload size {len(payload)}"
            )
    else:
        decoded_size = len(payload) * 4
        if datasize != decoded_size:
            warnings.append(
                f"ADPCM datasize {datasize} differs from decoded payload size "
                f"{decoded_size}; the declaration is advisory and was not used for allocation"
            )
        if bits_per_sample != 16:
            warnings.append(
                f"ADPCM header declares {bits_per_sample} bits; conversion output is always PCM16"
            )
        if (len(payload) * 2) % channels:
            warnings.append("ADPCM payload ends with an incomplete multichannel frame")

    expected_align = channels * bytes_per_output_sample
    if block_align != expected_align:
        warnings.append(
            f"Header block align {block_align} differs from expected {expected_align}; "
            "metadata requires review"
        )
    expected_average = sample_rate * expected_align
    if avg_bytes_per_sec != expected_average:
        warnings.append(
            f"Header average bytes/sec {avg_bytes_per_sec} differs from expected "
            f"{expected_average}; metadata requires review"
        )

    return WaxFile(
        wax_type=wax_type,
        datasize=datasize,
        format_tag=format_tag,
        channels=channels,
        sample_rate=sample_rate,
        avg_bytes_per_sec=avg_bytes_per_sec,
        block_align=block_align,
        bits_per_sample=bits_per_sample,
        ck_id=ck_id,
        payload=payload,
        warnings=tuple(warnings),
    )


def read_wax(
    path: Path,
    *,
    max_input_size: int = DEFAULT_MAX_INPUT_SIZE,
    max_channels: int = MAX_CHANNELS,
) -> WaxFile:
    """Read at most ``max_input_size`` bytes, including during file growth races."""
    _validate_limit(max_input_size, "max_input_size")
    path = Path(path)
    with path.open("rb") as stream:
        if os.fstat(stream.fileno()).st_size > max_input_size:
            raise WaxError(f"WAX input {path} exceeds the {max_input_size}-byte limit")
        data = stream.read(max_input_size)
        if len(data) == max_input_size and stream.read(1):
            raise WaxError(f"WAX input {path} exceeds the {max_input_size}-byte limit")
    return parse_wax(data, max_input_size=max_input_size, max_channels=max_channels)


def decode_adpcm(
    payload: bytes | bytearray | memoryview,
    *,
    channels: int = 1,
    max_output_size: int = DEFAULT_MAX_OUTPUT_SIZE,
    max_channels: int = MAX_CHANNELS,
) -> bytes:
    """Decode Sierra ADPCM nibbles to interleaved signed little-endian PCM16.

    Each channel starts with independent zero predictor/index state.  Codes are
    consumed low nibble then high nibble and assigned round-robin to channels.
    That multichannel layout is a documented assumption requiring SoX comparison,
    not a claim of bit-exact fidelity.
    """
    _validate_limit(max_output_size, "max_output_size")
    _validate_channels(channels, max_channels)
    sample_count = len(payload) * 2
    if sample_count % channels:
        raise WaxError(
            f"ADPCM payload produces {sample_count} samples, incomplete for {channels} channels"
        )
    output_size = sample_count * 2
    if output_size > max_output_size:
        raise WaxError(
            f"ADPCM decoding would produce {output_size} bytes; limit is {max_output_size}"
        )
    if output_size > 0xFFFFFFFF:
        raise WaxError("ADPCM output is too large for a standard WAV data chunk")

    data = bytes(payload)
    decoded = bytearray(output_size)
    states = [AdpcmDecoder() for _ in range(channels)]
    channel = 0
    offset = 0
    for byte in data:
        for code in (byte & 0x0F, byte >> 4):
            sample = states[channel].decode(code)
            struct.pack_into("<h", decoded, offset, sample)
            offset += 2
            channel += 1
            if channel == channels:
                channel = 0
    return bytes(decoded)


def _pcm_to_pcm16(payload: bytes, bits_per_sample: int, max_output_size: int) -> bytes:
    if bits_per_sample == 16:
        if len(payload) > max_output_size:
            raise WaxError(
                f"PCM output has {len(payload)} bytes; limit is {max_output_size}"
            )
        return payload
    output_size = len(payload) * 2
    if output_size > max_output_size:
        raise WaxError(
            f"8-bit PCM expansion would produce {output_size} bytes; limit is {max_output_size}"
        )
    decoded = bytearray(output_size)
    for index, value in enumerate(payload):
        struct.pack_into("<h", decoded, index * 2, (value - 128) << 8)
    return bytes(decoded)


def wax_to_wav(
    wax: WaxFile | bytes | bytearray | memoryview,
    *,
    max_input_size: int = DEFAULT_MAX_INPUT_SIZE,
    max_output_size: int = DEFAULT_MAX_OUTPUT_SIZE,
) -> bytes:
    """Return a complete PCM16 WAV built with the standard-library wave module."""
    _validate_limit(max_output_size, "max_output_size")
    parsed = (
        wax
        if isinstance(wax, WaxFile)
        else parse_wax(wax, max_input_size=max_input_size)
    )
    if max_output_size < WAV_HEADER_SIZE:
        raise WaxError(
            f"WAV output limit {max_output_size} is smaller than the {WAV_HEADER_SIZE}-byte header"
        )
    raw_limit = max_output_size - WAV_HEADER_SIZE
    if parsed.wax_type == TYPE_ADPCM:
        estimated_size = len(parsed.payload) * 4
    elif parsed.bits_per_sample == 8:
        estimated_size = len(parsed.payload) * 2
    else:
        estimated_size = len(parsed.payload)
    if estimated_size > raw_limit:
        raise WaxError(
            f"WAV conversion would produce about {estimated_size + WAV_HEADER_SIZE} bytes; "
            f"limit is {max_output_size}"
        )

    if parsed.wax_type == TYPE_ADPCM:
        pcm = decode_adpcm(
            parsed.payload,
            channels=parsed.channels,
            max_output_size=raw_limit,
        )
    else:
        pcm = _pcm_to_pcm16(parsed.payload, parsed.bits_per_sample, raw_limit)

    buffer = io.BytesIO()
    try:
        with wave.open(buffer, "wb") as output:
            output.setnchannels(parsed.channels)
            output.setsampwidth(2)
            output.setframerate(parsed.sample_rate)
            output.writeframes(pcm)
    except (wave.Error, struct.error, OverflowError) as error:
        raise WaxError(f"Could not construct PCM16 WAV: {error}") from error
    encoded = buffer.getvalue()
    if len(encoded) > max_output_size:
        raise WaxError(
            f"WAV output has {len(encoded)} bytes; limit is {max_output_size}"
        )
    return encoded


def wav_name_for(
    source_name: str, existing_names: Iterable[str] = ()
) -> str:
    """Return a safe local WAV name and reject Windows/case collisions.

    ``existing_names`` is checked case-insensitively against the derived output.
    Exact existing destinations are filtered by :func:`output_path_for`, leaving
    overwrite policy to :func:`convert_file`.
    """
    if (
        not source_name
        or source_name in {".", ".."}
        or any(
            character in _WINDOWS_FORBIDDEN_CHARACTERS
            or ord(character) < 32
            or ord(character) == 127
            for character in source_name
        )
        or source_name.endswith((" ", "."))
    ):
        raise WaxError(f"Unsafe WAX source name for output derivation: {source_name!r}")
    stem = Path(source_name).stem
    if not stem or stem in {".", ".."}:
        raise WaxError(f"Cannot derive a WAV name from {source_name!r}")

    # Windows treats device names as reserved even when an extension follows.
    # Spaces before the extension and superscript digits are significant here.
    dos_name = source_name.split(".", 1)[0].strip(" ").upper()
    if dos_name in _DOS_RESERVED_NAMES:
        raise WaxError(f"DOS-reserved WAX source name: {source_name!r}")
    if stem.endswith((" ", ".")):
        raise WaxError(f"Unsafe WAX source name for output derivation: {source_name!r}")

    output_name = stem + ".wav"
    folded_output = output_name.casefold()
    for existing_name in existing_names:
        if existing_name.casefold() == folded_output:
            raise WaxError(
                "Case-insensitive WAV output collision: "
                f"{output_name!r} versus {existing_name!r}"
            )
    return output_name


def output_path_for(source: Path, output_directory: Path) -> Path:
    """Derive a destination directly inside an existing output directory."""
    root = Path(output_directory).resolve(strict=True)
    if not root.is_dir():
        raise WaxError(f"Output location is not a directory: {output_directory}")
    source_name = Path(source).name
    output_name = wav_name_for(source_name)
    destination = root / wav_name_for(
        source_name,
        (
            entry.name
            for entry in root.iterdir()
            if entry.name != output_name
        ),
    )
    if destination.parent.resolve() != root:
        raise WaxError(f"Refusing to write outside output directory: {destination}")
    return destination


def _write_new(destination: Path, data: bytes) -> None:
    created = False
    try:
        with destination.open("xb") as stream:
            created = True
            stream.write(data)
    except Exception:
        if created:
            try:
                destination.unlink()
            except OSError:
                pass
        raise


def _write_overwrite(destination: Path, data: bytes) -> None:
    descriptor, temporary_name = tempfile.mkstemp(
        dir=destination.parent, prefix=f".{destination.name}.", suffix=".tmp"
    )
    temporary = Path(temporary_name)
    try:
        with os.fdopen(descriptor, "wb") as stream:
            stream.write(data)
            stream.flush()
            os.fsync(stream.fileno())
        os.replace(temporary, destination)
    finally:
        try:
            temporary.unlink()
        except FileNotFoundError:
            pass


def convert_file(
    source: Path,
    destination: Path,
    *,
    overwrite: bool = False,
    max_input_size: int = DEFAULT_MAX_INPUT_SIZE,
    max_output_size: int = DEFAULT_MAX_OUTPUT_SIZE,
) -> ConversionResult:
    """Convert one file to an explicit destination without modifying the source."""
    source = Path(source)
    destination = Path(destination)
    if source.resolve() == destination.resolve():
        raise WaxError(f"Refusing to use WAX input as its own output: {source}")
    if destination.is_dir():
        raise IsADirectoryError(f"Output is a directory, not a WAV filename: {destination}")
    if destination.exists() and not overwrite:
        raise FileExistsError(f"Refusing to overwrite existing output: {destination}")
    if not destination.parent.is_dir():
        raise FileNotFoundError(f"Output parent directory does not exist: {destination.parent}")

    parsed = read_wax(source, max_input_size=max_input_size)
    encoded = wax_to_wav(parsed, max_output_size=max_output_size)
    if overwrite:
        _write_overwrite(destination, encoded)
    else:
        _write_new(destination, encoded)
    return ConversionResult(
        source=source,
        destination=destination,
        input_size=parsed.file_size,
        output_size=len(encoded),
        warnings=parsed.warnings,
    )


def _nonnegative_integer(value: str) -> int:
    try:
        parsed = int(value)
    except ValueError as error:
        raise argparse.ArgumentTypeError("expected a non-negative integer") from error
    if parsed < 0:
        raise argparse.ArgumentTypeError("expected a non-negative integer")
    return parsed


def _add_input_limit(parser: argparse.ArgumentParser) -> None:
    parser.add_argument(
        "--max-input-size",
        type=_nonnegative_integer,
        default=DEFAULT_MAX_INPUT_SIZE,
        metavar="BYTES",
        help=f"input safety limit (default: {DEFAULT_MAX_INPUT_SIZE})",
    )


def _expand_inputs(inputs: Iterable[Path]) -> list[Path]:
    expanded: list[Path] = []
    for path in inputs:
        if path.is_dir():
            expanded.extend(
                sorted(
                    (
                        item
                        for item in path.iterdir()
                        if item.is_file() and item.suffix.casefold() == ".wax"
                    ),
                    key=lambda item: item.name.casefold(),
                )
            )
        else:
            expanded.append(path)
    return expanded


def _print_info(path: Path, parsed: WaxFile) -> None:
    print(f"Path: {path}")
    for key, value in parsed.as_dict().items():
        if key != "warnings":
            print(f"{key}: {value}")
    if parsed.warnings:
        print("Warnings:")
        for warning in parsed.warnings:
            print(f"  - {warning}")
    else:
        print("Warnings: none")


def main(argv: Iterable[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    subparsers = parser.add_subparsers(dest="command", required=True)

    list_parser = subparsers.add_parser("list", help="List WAX files or a directory's WAX files")
    list_parser.add_argument("inputs", nargs="+", type=Path)
    list_parser.add_argument("--json", action="store_true", help="Emit JSON records")
    _add_input_limit(list_parser)

    info_parser = subparsers.add_parser("info", help="Show all header fields and warnings")
    info_parser.add_argument("input", type=Path)
    info_parser.add_argument("--json", action="store_true", help="Emit a JSON record")
    _add_input_limit(info_parser)

    convert_parser = subparsers.add_parser("convert", help="Convert WAX to an explicit PCM16 WAV output")
    convert_parser.add_argument("source", type=Path)
    convert_parser.add_argument(
        "output",
        type=Path,
        help="explicit WAV filename, or an existing directory for a safely derived name",
    )
    convert_parser.add_argument("--overwrite", action="store_true", help="Replace an existing output")
    _add_input_limit(convert_parser)
    convert_parser.add_argument(
        "--max-output-size",
        type=_nonnegative_integer,
        default=DEFAULT_MAX_OUTPUT_SIZE,
        metavar="BYTES",
        help=f"WAV safety limit (default: {DEFAULT_MAX_OUTPUT_SIZE})",
    )
    args = parser.parse_args(argv)

    if args.command == "list":
        records: list[dict[str, object]] = []
        failed = False
        for path in _expand_inputs(args.inputs):
            try:
                parsed = read_wax(path, max_input_size=args.max_input_size)
            except (OSError, WaxError) as error:
                failed = True
                records.append({"path": str(path), "error": str(error)})
                if not args.json:
                    print(f"{path}: error: {error}", file=sys.stderr)
                continue
            record = {"path": str(path), **parsed.as_dict()}
            records.append(record)
            if not args.json:
                print(
                    f"{path}: {parsed.type_name} type={parsed.wax_type} "
                    f"channels={parsed.channels} rate={parsed.sample_rate} "
                    f"stored={parsed.stored_size} declared={parsed.datasize}"
                )
                for warning in parsed.warnings:
                    print(f"  warning: {warning}")
        if args.json:
            print(json.dumps(records, indent=2, ensure_ascii=False))
        elif not records:
            print("No WAX files found")
        return 1 if failed else 0

    try:
        if args.command == "info":
            parsed = read_wax(args.input, max_input_size=args.max_input_size)
            if args.json:
                print(
                    json.dumps(
                        {"path": str(args.input), **parsed.as_dict()},
                        indent=2,
                        ensure_ascii=False,
                    )
                )
            else:
                _print_info(args.input, parsed)
            return 0

        destination = (
            output_path_for(args.source, args.output)
            if args.output.is_dir()
            else args.output
        )
        result = convert_file(
            args.source,
            destination,
            overwrite=args.overwrite,
            max_input_size=args.max_input_size,
            max_output_size=args.max_output_size,
        )
    except (OSError, WaxError) as error:
        parser.exit(1, f"error: {error}\n")

    for warning in result.warnings:
        print(f"warning: {result.source}: {warning}", file=sys.stderr)
    print(
        f"Wrote {result.destination} ({result.output_size} bytes) "
        f"from {result.source} ({result.input_size} bytes)"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
