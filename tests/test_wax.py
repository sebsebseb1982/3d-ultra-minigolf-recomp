from __future__ import annotations

from contextlib import redirect_stderr, redirect_stdout
import io
import json
from pathlib import Path
import struct
import sys
import tempfile
import unittest
import wave

REPO_ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO_ROOT / "tools"))

from minigolf.wax import (
    HEADER_SIZE,
    MAGIC,
    TYPE_ADPCM,
    TYPE_PCM,
    STEP_TABLE,
    AdpcmDecoder,
    WaxError,
    convert_file,
    decode_adpcm,
    main,
    output_path_for,
    parse_wax,
    read_wax,
    wav_name_for,
    wax_to_wav,
)


TEST_HEADER = struct.Struct("<4sIIHHIIHH2s")
EXE_PATH = REPO_ROOT / "patched-game-1.1" / "MINIGOLF-v1.1.EXE"
EXE_STEP_TABLE_OFFSET = 0x58708
EXE_STEP_TABLE_COUNT = 89
REAL_WAX_DIRECTORY = REPO_ROOT / "analysis" / "extracted" / "main"
REFERENCE_INDEX_TABLE = (-1, -1, -1, -1, 2, 4, 6, 8)


def make_wax(
    payload: bytes = b"",
    *,
    wax_type: int = TYPE_ADPCM,
    datasize: int | None = None,
    magic: bytes = MAGIC,
    format_tag: int = 1,
    channels: int = 1,
    sample_rate: int = 22050,
    avg_bytes_per_sec: int | None = None,
    block_align: int | None = None,
    bits_per_sample: int = 16,
    ck_id: bytes = b"da",
) -> bytes:
    if datasize is None:
        datasize = len(payload) * (4 if wax_type == TYPE_ADPCM else 1)
    if block_align is None:
        block_align = channels * (2 if wax_type == TYPE_ADPCM else bits_per_sample // 8)
    if avg_bytes_per_sec is None:
        avg_bytes_per_sec = sample_rate * block_align
    return TEST_HEADER.pack(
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
    ) + payload


def extract_exe_step_table() -> tuple[int, ...]:
    """Read the reference table directly from the EXE, without importer code."""
    with EXE_PATH.open("rb") as stream:
        stream.seek(EXE_STEP_TABLE_OFFSET)
        encoded = stream.read(EXE_STEP_TABLE_COUNT * 2)
    if len(encoded) != EXE_STEP_TABLE_COUNT * 2:
        raise AssertionError("The EXE does not contain the complete 89-entry step table")
    return struct.unpack(f"<{EXE_STEP_TABLE_COUNT}H", encoded)


def decode_real_wax_with_exe_table(
    raw: bytes, step_table: tuple[int, ...]
) -> tuple[bytes, frozenset[int]]:
    """Independent mono reference decoder; never uses the implementation table."""
    header = TEST_HEADER.unpack_from(raw)
    if header[0] != b"WAX:" or header[1] != 4 or header[4] != 1:
        raise AssertionError("The real-file reference comparison expects mono ADPCM WAX")

    payload = raw[TEST_HEADER.size :]
    decoded = bytearray(len(payload) * 4)
    predictor = 0
    index = 0
    offset = 0
    visited_indices: set[int] = set()
    for byte in payload:
        for code in (byte & 0x0F, byte >> 4):
            visited_indices.add(index)
            magnitude = code & 7
            delta = (step_table[index] * (2 * magnitude + 1)) >> 3
            predictor += -delta if code & 8 else delta
            predictor = max(-32768, min(32767, predictor))
            struct.pack_into("<h", decoded, offset, predictor)
            offset += 2
            index = max(0, min(88, index + REFERENCE_INDEX_TABLE[magnitude]))
    return bytes(decoded), frozenset(visited_indices)


def read_wav(encoded: bytes) -> tuple[tuple[int, int, int, int, str], bytes]:
    with wave.open(io.BytesIO(encoded), "rb") as stream:
        parameters = (
            stream.getnchannels(),
            stream.getsampwidth(),
            stream.getframerate(),
            stream.getnframes(),
            stream.getcomptype(),
        )
        frames = stream.readframes(stream.getnframes())
    return parameters, frames


class AdpcmTests(unittest.TestCase):
    def test_low_nibble_then_high_nibble_vector(self) -> None:
        decoded = decode_adpcm(b"\x17")
        self.assertEqual(struct.unpack("<2h", decoded), (13, 19))

    def test_second_vector_and_final_index(self) -> None:
        decoder = AdpcmDecoder()
        samples = [decoder.decode(7), decoder.decode(7)]
        self.assertEqual(samples, [13, 43])
        self.assertEqual(decoder.index, 16)
        self.assertEqual(struct.unpack("<2h", decode_adpcm(b"\x77")), (13, 43))

    def test_exe_77_74_vector_uses_step_index_18(self) -> None:
        decoder = AdpcmDecoder()
        indices = []
        samples = []
        for code in (7, 7, 4, 7):
            indices.append(decoder.index)
            samples.append(decoder.decode(code))
        self.assertEqual(indices, [0, 8, 16, 18])
        self.assertEqual(samples, [13, 43, 81, 157])
        self.assertEqual(
            struct.unpack("<4h", decode_adpcm(b"\x77\x74")),
            (13, 43, 81, 157),
        )

    def test_independent_vector_uses_step_index_18(self) -> None:
        decoder = AdpcmDecoder()
        indices = []
        samples = []
        for code in (4, 7, 7, 7):
            indices.append(decoder.index)
            samples.append(decoder.decode(code))
        self.assertEqual(indices, [0, 2, 10, 18])
        self.assertEqual(samples, [7, 23, 58, 134])
        self.assertEqual(
            struct.unpack("<4h", decode_adpcm(b"\x74\x77")),
            (7, 23, 58, 134),
        )

    def test_independent_vector_uses_step_index_19(self) -> None:
        decoder = AdpcmDecoder()
        indices = []
        samples = []
        for code in (5, 0, 7, 7, 7, 0):
            indices.append(decoder.index)
            samples.append(decoder.decode(code))
        self.assertEqual(indices, [0, 4, 3, 11, 19, 27])
        self.assertEqual(samples, [9, 10, 28, 67, 151, 163])
        self.assertEqual(
            struct.unpack("<6h", decode_adpcm(b"\x05\x77\x07")),
            (9, 10, 28, 67, 151, 163),
        )

    def test_predictor_saturates_in_both_directions(self) -> None:
        positive = AdpcmDecoder()
        negative = AdpcmDecoder()
        for _ in range(200):
            positive_sample = positive.decode(7)
            negative_sample = negative.decode(15)
        self.assertEqual(positive_sample, 32767)
        self.assertEqual(positive.predictor, 32767)
        self.assertEqual(positive.index, 88)
        self.assertEqual(negative_sample, -32768)
        self.assertEqual(negative.predictor, -32768)
        self.assertEqual(negative.index, 88)

    def test_index_saturates_at_zero(self) -> None:
        decoder = AdpcmDecoder()
        decoder.index = 88
        for _ in range(100):
            decoder.decode(0)
        self.assertEqual(decoder.index, 0)

    def test_decode_rejects_invalid_code(self) -> None:
        with self.assertRaisesRegex(ValueError, "0..15"):
            AdpcmDecoder().decode(16)

    def test_output_limit_is_checked_before_decoding(self) -> None:
        with self.assertRaisesRegex(WaxError, "limit"):
            decode_adpcm(b"\x17", max_output_size=3)

    def test_incomplete_multichannel_frame_is_explicit_error(self) -> None:
        with self.assertRaisesRegex(WaxError, "incomplete"):
            decode_adpcm(b"\x17", channels=3)


@unittest.skipUnless(EXE_PATH.is_file(), "real v1.1 EXE is absent")
class ExeReferenceTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.exe_step_table = extract_exe_step_table()

    def test_all_89_step_values_match_the_exe(self) -> None:
        self.assertEqual(len(self.exe_step_table), 89)
        self.assertEqual(tuple(STEP_TABLE), self.exe_step_table)
        self.assertEqual(
            (self.exe_step_table[18], self.exe_step_table[19]),
            (41, 45),
        )

    @unittest.skipUnless(REAL_WAX_DIRECTORY.is_dir(), "extracted main.rbx is absent")
    def test_all_45_real_wax_files_match_independent_exe_decoder(self) -> None:
        paths = sorted(REAL_WAX_DIRECTORY.glob("*.WAX"))
        self.assertEqual(len(paths), 45)
        covered_indices: set[int] = set()
        for path in paths:
            with self.subTest(path=path.name):
                raw = path.read_bytes()
                expected, visited = decode_real_wax_with_exe_table(
                    raw, self.exe_step_table
                )
                actual = decode_adpcm(raw[TEST_HEADER.size :])
                covered_indices.update(visited)
                self.assertEqual(actual, expected)
        self.assertTrue({18, 19}.issubset(covered_indices))


class ParserTests(unittest.TestCase):
    def test_header_offsets_and_payload_boundary(self) -> None:
        raw = make_wax(
            b"\x17\x77",
            datasize=1234,
            sample_rate=11025,
            avg_bytes_per_sec=22050,
            block_align=2,
            bits_per_sample=16,
        )
        self.assertEqual(TEST_HEADER.size, 30)
        self.assertEqual(HEADER_SIZE, 30)
        self.assertEqual(raw[:4], b"WAX:")
        self.assertEqual(struct.unpack_from("<I", raw, 4)[0], TYPE_ADPCM)
        self.assertEqual(struct.unpack_from("<I", raw, 8)[0], 1234)
        self.assertEqual(struct.unpack_from("<H", raw, 12)[0], 1)
        self.assertEqual(struct.unpack_from("<H", raw, 14)[0], 1)
        self.assertEqual(struct.unpack_from("<I", raw, 16)[0], 11025)
        self.assertEqual(struct.unpack_from("<I", raw, 20)[0], 22050)
        self.assertEqual(struct.unpack_from("<H", raw, 24)[0], 2)
        self.assertEqual(struct.unpack_from("<H", raw, 26)[0], 16)
        self.assertEqual(raw[28:30], b"da")
        parsed = parse_wax(raw)
        self.assertEqual(parsed.datasize, 1234)
        self.assertEqual(parsed.payload, b"\x17\x77")
        self.assertEqual(parsed.stored_size, 2)
        self.assertEqual(parsed.file_size, 32)

    def test_adpcm_datasize_mismatch_is_warning_not_rejection(self) -> None:
        parsed = parse_wax(make_wax(b"\x17", datasize=999999))
        self.assertTrue(any("datasize" in warning for warning in parsed.warnings))
        parameters, frames = read_wav(wax_to_wav(parsed))
        self.assertEqual(parameters, (1, 2, 22050, 2, "NONE"))
        self.assertEqual(struct.unpack("<2h", frames), (13, 19))

    def test_ckid_and_multichannel_are_visible_warnings(self) -> None:
        parsed = parse_wax(make_wax(b"\x17\x77", channels=2, ck_id=b"XX"))
        self.assertTrue(any("ckID" in warning for warning in parsed.warnings))
        self.assertTrue(any("Multichannel" in warning for warning in parsed.warnings))
        parameters, frames = read_wav(wax_to_wav(parsed))
        self.assertEqual(parameters, (2, 2, 22050, 2, "NONE"))
        # A single stream, as in the original: the samples alternate channels.
        self.assertEqual(struct.unpack("<4h", frames), (13, 19, 45, 103))

    def test_adpcm_suspect_metadata_does_not_control_output(self) -> None:
        parsed = parse_wax(
            make_wax(
                b"\x17",
                datasize=0,
                bits_per_sample=8,
                block_align=1,
                avg_bytes_per_sec=1,
                format_tag=7,
            )
        )
        self.assertGreaterEqual(len(parsed.warnings), 5)
        parameters, frames = read_wav(wax_to_wav(parsed))
        self.assertEqual(parameters[:4], (1, 2, 22050, 2))
        self.assertEqual(struct.unpack("<2h", frames), (13, 19))

    def test_rejects_truncated_header(self) -> None:
        for size in (0, 1, HEADER_SIZE - 1):
            with self.subTest(size=size), self.assertRaisesRegex(WaxError, "Truncated"):
                parse_wax(b"\0" * size)

    def test_rejects_bad_magic(self) -> None:
        with self.assertRaisesRegex(WaxError, "magic"):
            parse_wax(make_wax(magic=b"NOPE"))

    def test_rejects_unknown_type(self) -> None:
        with self.assertRaisesRegex(WaxError, "type 7"):
            parse_wax(make_wax(wax_type=7))

    def test_rejects_zero_channels_and_sample_rate(self) -> None:
        with self.assertRaisesRegex(WaxError, "channel"):
            parse_wax(make_wax(channels=0))
        with self.assertRaisesRegex(WaxError, "sample rate"):
            parse_wax(make_wax(sample_rate=0))

    def test_rejects_excessive_channels_using_explicit_limit(self) -> None:
        with self.assertRaisesRegex(WaxError, "allowed range"):
            parse_wax(make_wax(channels=2), max_channels=1)

    def test_input_limit(self) -> None:
        raw = make_wax(b"\x17")
        with self.assertRaisesRegex(WaxError, "limit"):
            parse_wax(raw, max_input_size=HEADER_SIZE)

    def test_pcm_header_exceptions(self) -> None:
        cases = (
            ({"format_tag": 2}, "format tag"),
            ({"bits_per_sample": 24}, "width"),
            ({"datasize": 3}, "datasize"),
            ({"payload": b"\0"}, "aligned"),
        )
        for overrides, message in cases:
            with self.subTest(message=message):
                arguments = {"wax_type": TYPE_PCM, "payload": b"\0\0", **overrides}
                with self.assertRaisesRegex(WaxError, message):
                    parse_wax(make_wax(**arguments))

    def test_pcm_metadata_mismatch_is_warning(self) -> None:
        parsed = parse_wax(
            make_wax(
                b"\0\0",
                wax_type=TYPE_PCM,
                block_align=99,
                avg_bytes_per_sec=99,
            )
        )
        self.assertEqual(len(parsed.warnings), 2)
        self.assertTrue(all("metadata" in warning for warning in parsed.warnings))


class PcmConversionTests(unittest.TestCase):
    def test_pcm16_is_copied_to_standard_wav(self) -> None:
        samples = (-32768, -1, 0, 32767)
        payload = struct.pack("<4h", *samples)
        encoded = wax_to_wav(
            make_wax(payload, wax_type=TYPE_PCM, sample_rate=8000)
        )
        parameters, frames = read_wav(encoded)
        self.assertEqual(parameters, (1, 2, 8000, 4, "NONE"))
        self.assertEqual(frames, payload)
        self.assertEqual(struct.unpack("<4h", frames), samples)
        self.assertEqual(encoded[:4], b"RIFF")
        self.assertEqual(encoded[8:12], b"WAVE")

    def test_pcm8_unsigned_is_expanded_to_pcm16(self) -> None:
        encoded = wax_to_wav(
            make_wax(
                b"\x00\x80\xff",
                wax_type=TYPE_PCM,
                bits_per_sample=8,
                sample_rate=8000,
            )
        )
        parameters, frames = read_wav(encoded)
        self.assertEqual(parameters, (1, 2, 8000, 3, "NONE"))
        self.assertEqual(struct.unpack("<3h", frames), (-32768, 0, 32512))

    def test_wav_output_limit_includes_header(self) -> None:
        with self.assertRaisesRegex(WaxError, "limit"):
            wax_to_wav(make_wax(b"\x17"), max_output_size=47)
        with self.assertRaisesRegex(WaxError, "smaller"):
            wax_to_wav(make_wax(), max_output_size=43)


class FileSafetyTests(unittest.TestCase):
    def setUp(self) -> None:
        self.temporary = tempfile.TemporaryDirectory()
        self.root = Path(self.temporary.name)

    def tearDown(self) -> None:
        self.temporary.cleanup()

    def make_source(self, data: bytes | None = None) -> Path:
        source = self.root / "sample.WAX"
        source.write_bytes(make_wax(b"\x17") if data is None else data)
        return source

    def test_existing_output_is_preserved_without_overwrite_flag(self) -> None:
        source = self.make_source()
        original_source = source.read_bytes()
        destination = self.root / "existing.wav"
        destination.write_bytes(b"do not replace")
        with self.assertRaises(FileExistsError):
            convert_file(source, destination)
        self.assertEqual(destination.read_bytes(), b"do not replace")
        self.assertEqual(source.read_bytes(), original_source)

        result = convert_file(source, destination, overwrite=True)
        self.assertEqual(result.output_size, destination.stat().st_size)
        self.assertEqual(read_wav(destination.read_bytes())[0][:4], (1, 2, 22050, 2))
        self.assertEqual(source.read_bytes(), original_source)

    def test_input_cannot_be_overwritten_as_output(self) -> None:
        source = self.make_source()
        original = source.read_bytes()
        with self.assertRaisesRegex(WaxError, "own output"):
            convert_file(source, source, overwrite=True)
        self.assertEqual(source.read_bytes(), original)

    def test_traversal_cannot_escape_output_directory(self) -> None:
        for name in ("../escape.WAX", r"..\escape.WAX", "/tmp/escape.WAX", "C:escape.WAX", ".."):
            with self.subTest(name=name), self.assertRaisesRegex(WaxError, "Unsafe"):
                wav_name_for(name)
        output = self.root / "output"
        output.mkdir()
        destination = output_path_for(Path("..") / "escape.WAX", output)
        self.assertEqual(destination, output.resolve() / "escape.wav")
        self.assertEqual(destination.parent.resolve(), output.resolve())

    def test_rejects_windows_forbidden_and_trailing_characters(self) -> None:
        names = (
            "BAD?.WAX",
            "BAD<.WAX",
            "BAD>.WAX",
            'BAD".WAX',
            "BAD|.WAX",
            "BAD*.WAX",
            "BAD\x01.WAX",
            "BAD\x7f.WAX",
            "NAME.",
            "NAME ",
            "NAME..WAX",
            "NAME .WAX",
        )
        for name in names:
            with self.subTest(name=name), self.assertRaisesRegex(WaxError, "Unsafe"):
                wav_name_for(name)

    def test_rejects_dos_reserved_names(self) -> None:
        names = (
            "CON.WAX",
            "con.WAX",
            "NUL.WAX",
            "COM1.WAX",
            "lpt9.WAX",
            "CON .WAX",
            "COM¹.WAX",
            "CLOCK$.WAX",
        )
        for name in names:
            with self.subTest(name=name), self.assertRaisesRegex(
                WaxError, "DOS-reserved"
            ):
                wav_name_for(name)

    def test_rejects_case_insensitive_output_collisions(self) -> None:
        first = wav_name_for("Case.WAX")
        with self.assertRaisesRegex(WaxError, "collision"):
            wav_name_for("case.WAX", (first,))
        with self.assertRaisesRegex(WaxError, "collision"):
            wav_name_for("sound.WAX", ("sound.wav",))

        output = self.root / "output"
        output.mkdir()
        existing = output / "SOUND.wav"
        existing.write_bytes(b"do not replace")
        with self.assertRaisesRegex(WaxError, "collision"):
            output_path_for(Path("sound.WAX"), output)
        self.assertEqual(existing.read_bytes(), b"do not replace")

    def test_read_limit_and_missing_output_parent(self) -> None:
        source = self.make_source()
        with self.assertRaisesRegex(WaxError, "limit"):
            read_wax(source, max_input_size=HEADER_SIZE)
        destination = self.root / "missing" / "out.wav"
        with self.assertRaises(FileNotFoundError):
            convert_file(source, destination)
        self.assertFalse(destination.exists())

    def test_failed_conversion_leaves_no_output(self) -> None:
        source = self.make_source(b"not a WAX file")
        destination = self.root / "bad.wav"
        with self.assertRaises(WaxError):
            convert_file(source, destination)
        self.assertFalse(destination.exists())


class CommandLineTests(unittest.TestCase):
    def setUp(self) -> None:
        self.temporary = tempfile.TemporaryDirectory()
        self.root = Path(self.temporary.name)
        self.source = self.root / "sample.WAX"
        self.source.write_bytes(make_wax(b"\x17"))

    def tearDown(self) -> None:
        self.temporary.cleanup()

    def run_cli(self, arguments: list[str]) -> tuple[int, str, str]:
        stdout = io.StringIO()
        stderr = io.StringIO()
        with redirect_stdout(stdout), redirect_stderr(stderr):
            status = main(arguments)
        return status, stdout.getvalue(), stderr.getvalue()

    def test_list_info_and_explicit_convert(self) -> None:
        status, output, error = self.run_cli(["info", str(self.source), "--json"])
        self.assertEqual((status, error), (0, ""))
        self.assertEqual(json.loads(output)["type_name"], "ADPCM")

        status, output, error = self.run_cli(["list", str(self.source)])
        self.assertEqual((status, error), (0, ""))
        self.assertIn("ADPCM", output)
        self.assertIn("stored=1", output)

        destination = self.root / "explicit.wav"
        status, output, error = self.run_cli(
            ["convert", str(self.source), str(destination)]
        )
        self.assertEqual((status, error), (0, ""))
        self.assertIn(str(destination), output)
        self.assertEqual(read_wav(destination.read_bytes())[0][:4], (1, 2, 22050, 2))

    def test_convert_to_existing_directory_derives_safe_name(self) -> None:
        output = self.root / "outputs"
        output.mkdir()
        status, _, error = self.run_cli(["convert", str(self.source), str(output)])
        self.assertEqual((status, error), (0, ""))
        self.assertTrue((output / "sample.wav").is_file())

    def test_cli_overwrite_allows_an_exact_derived_destination(self) -> None:
        output = self.root / "outputs"
        output.mkdir()
        destination = output / "sample.wav"
        destination.write_bytes(b"original")
        status, _, error = self.run_cli(
            ["convert", str(self.source), str(output), "--overwrite"]
        )
        self.assertEqual((status, error), (0, ""))
        self.assertEqual(read_wav(destination.read_bytes())[0][:4], (1, 2, 22050, 2))

    def test_cli_does_not_overwrite_by_default(self) -> None:
        destination = self.root / "existing.wav"
        destination.write_bytes(b"original")
        stderr = io.StringIO()
        with redirect_stderr(stderr), self.assertRaises(SystemExit) as raised:
            main(["convert", str(self.source), str(destination)])
        self.assertEqual(raised.exception.code, 1)
        self.assertIn("Refusing to overwrite", stderr.getvalue())
        self.assertEqual(destination.read_bytes(), b"original")


if __name__ == "__main__":
    unittest.main()
