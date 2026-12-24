from contextlib import redirect_stderr, redirect_stdout
import io
import json
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))

from minigolf.source_map import (
    build_source_map,
    extract_assertion_references,
    main,
    parse_assertion_symbol,
)


IO_SYMBOL = "s_E__MiniGolf_Io_Resource_cpp_00457170"
DPLAY_SYMBOL = "s_E__MiniGolf_Multi_NET_DPlay_cpp_00458350"


class AssertionSymbolTests(unittest.TestCase):
    def test_module_and_source_preserve_filename_underscores(self) -> None:
        self.assertEqual(
            parse_assertion_symbol(IO_SYMBOL),
            {
                "module": "Io",
                "source": "Io/Resource.cpp",
                "symbol_address": "00457170",
            },
        )
        self.assertEqual(
            parse_assertion_symbol(DPLAY_SYMBOL)["source"],
            "Multi/NET_DPlay.cpp",
        )

    def test_absent_or_malformed_symbol_is_ignored(self) -> None:
        self.assertIsNone(parse_assertion_symbol("DAT_00457170"))
        self.assertIsNone(parse_assertion_symbol("s_E__MiniGolf_Broken"))


class AssertionExtractionTests(unittest.TestCase):
    def test_multiline_calls_literal_and_dynamic_lines(self) -> None:
        text = f'''const char *ignored = "FUN_004317c0({IO_SYMBOL},0x1,0);";
/* FUN_004317c0({IO_SYMBOL},0x2,0); */
void example(void) {{
  FUN_004317c0(
    {IO_SYMBOL},
    0x43,
    FUN_00401000(1,2)
  );
  FUN_004317c0({DPLAY_SYMBOL},uVar2,pcVar3);
  FUN_004317c0({IO_SYMBOL},67,"literal decimal");
  FUN_004317c0({IO_SYMBOL},0103U,"octal with suffix");
}}
'''
        references, warnings = extract_assertion_references(text)
        self.assertEqual(warnings, [])
        self.assertEqual(len(references), 4)
        self.assertEqual(references[0]["source_line"], 67)
        self.assertEqual(references[0]["source"], "Io/Resource.cpp")
        self.assertEqual(references[0]["pseudocode_line"], 4)
        self.assertIsNone(references[1]["source_line"])
        self.assertEqual(references[1]["line_argument"], "uVar2")
        self.assertEqual(references[1]["source"], "Multi/NET_DPlay.cpp")
        self.assertEqual(references[2]["source_line"], 67)
        self.assertEqual(references[3]["source_line"], 67)

    def test_malformed_assertion_call_warns_without_raising(self) -> None:
        references, warnings = extract_assertion_references(
            "void f(void) { FUN_004317c0(s_E__MiniGolf_Broken,0x43,0); }"
        )
        self.assertEqual(references, [])
        self.assertEqual(len(warnings), 1)
        self.assertIn("unrecognized assertion symbol", warnings[0])

    def test_function_definition_is_not_a_reference(self) -> None:
        references, warnings = extract_assertion_references(
            "void FUN_004317c0(undefined4 *param_1,int param_2) {}"
        )
        self.assertEqual(references, [])
        self.assertEqual(warnings, [])


class SourceMapTests(unittest.TestCase):
    def setUp(self) -> None:
        self.temporary_directory = tempfile.TemporaryDirectory()
        self.root = Path(self.temporary_directory.name)
        (self.root / "functions").mkdir()

    def tearDown(self) -> None:
        self.temporary_directory.cleanup()

    def write_export(self, entries: list[dict[str, str]]) -> None:
        (self.root / "functions.json").write_text(
            json.dumps({"functions": entries}), encoding="utf-8"
        )

    def test_build_summary_counts_and_missing_file_warning(self) -> None:
        first = f'''void first(void) {{
  FUN_004317c0({IO_SYMBOL},0x43,&DAT_00457168);
  FUN_004317c0({IO_SYMBOL},uVar2,pcVar3);
}}
'''
        second = f'''void second(void) {{
  FUN_004317c0({DPLAY_SYMBOL},
               0x187,"failure");
}}
'''
        (self.root / "functions" / "first.c").write_text(first, encoding="utf-8")
        (self.root / "functions" / "second.c").write_text(second, encoding="utf-8")
        (self.root / "functions" / "none.c").write_text(
            "void none(void) {}\n", encoding="utf-8"
        )
        self.write_export(
            [
                {
                    "address": "00401000",
                    "name": "FUN_00401000",
                    "file": "functions/first.c",
                },
                {
                    "address": "00401010",
                    "name": "FUN_00401010",
                    "file": "functions/second.c",
                },
                {
                    "address": "00401020",
                    "name": "FUN_00401020",
                    "file": "functions/none.c",
                },
                {
                    "address": "00401030",
                    "name": "FUN_00401030",
                    "file": "functions/missing.c",
                },
            ]
        )

        report = build_source_map(self.root)

        self.assertEqual(report["summary"]["function_count"], 2)
        self.assertEqual(report["summary"]["reference_count"], 3)
        self.assertEqual(report["summary"]["literal_reference_count"], 2)
        self.assertEqual(report["summary"]["non_literal_reference_count"], 1)
        self.assertEqual(report["summary"]["source_count"], 2)
        self.assertEqual(report["functions"][0]["source_lines"], [67])
        self.assertEqual(report["functions"][0]["reference_count"], 2)
        self.assertEqual(report["functions"][1]["source_lines"], [391])
        dplay = next(
            source
            for source in report["summary"]["sources"]
            if source["source"] == "Multi/NET_DPlay.cpp"
        )
        self.assertEqual(dplay["function_count"], 1)
        self.assertEqual(dplay["reference_count"], 1)
        self.assertEqual(dplay["source_lines"], [391])
        self.assertEqual(len(report["warnings"]), 1)
        self.assertEqual(report["warnings"][0]["kind"], "missing_file")
        self.assertEqual((self.root / "functions" / "first.c").read_text(), first)
        self.assertEqual((self.root / "functions" / "second.c").read_text(), second)

    def test_cli_writes_json_and_refuses_to_overwrite_pseudocode(self) -> None:
        pseudocode = f"void f(void) {{ FUN_004317c0({IO_SYMBOL},0x43,0); }}\n"
        source_path = self.root / "functions" / "f.c"
        source_path.write_text(pseudocode, encoding="utf-8")
        self.write_export(
            [
                {
                    "address": "00401000",
                    "name": "FUN_00401000",
                    "file": "functions/f.c",
                }
            ]
        )
        output = self.root / "report.json"
        with redirect_stdout(io.StringIO()):
            result = main(
                [
                    "--decompilation",
                    str(self.root),
                    "--output",
                    str(output),
                ]
            )
        self.assertEqual(result, 0)
        self.assertEqual(
            json.loads(output.read_text(encoding="utf-8"))["summary"][
                "reference_count"
            ],
            1,
        )

        with redirect_stderr(io.StringIO()), self.assertRaises(SystemExit) as raised:
            main(
                [
                    "--decompilation",
                    str(self.root),
                    "--output",
                    str(source_path),
                ]
            )
        self.assertEqual(raised.exception.code, 1)
        self.assertEqual(source_path.read_text(encoding="utf-8"), pseudocode)


if __name__ == "__main__":
    unittest.main()
