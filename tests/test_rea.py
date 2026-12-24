from pathlib import Path
import io
import sys
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))

import minigolf.rea as rea
from minigolf.rea import ghidra_supported, java_acceptable, node_supported


class ReaPrerequisiteTests(unittest.TestCase):
    def _doctor_report(self, architecture: str = "AMD64", javac_available: bool = True) -> dict[str, object]:
        properties = {
            "application.version": "12.2",
            "application.java.min": "25",
            "application.java.max": "25",
        }

        def fake_command_version(command: list[str]) -> str:
            return "24.22.1" if command[0] == "node" else "25.0.1"

        def fake_find_java_tool(tool: str) -> str | None:
            if tool == "java":
                return r"C:\jdk\bin\java.exe"
            if tool == "javac" and javac_available:
                return r"C:\jdk\bin\javac.exe"
            return None

        with patch.object(rea, "host_architecture", return_value=architecture), \
                patch.object(rea, "command_version", side_effect=fake_command_version), \
                patch.object(rea, "find_ghidra", return_value=Path("C:/ghidra")), \
                patch.object(rea, "read_ghidra_properties", return_value=properties), \
                patch.object(rea, "find_java_tool", side_effect=fake_find_java_tool):
            return rea.doctor(None)

    def test_node_versions(self) -> None:
        self.assertFalse(node_supported("v24.14.0"))
        self.assertTrue(node_supported("v24.22.1"))
        self.assertTrue(node_supported("v22.23.4"))
        self.assertFalse(node_supported("v22.23.3"))
        self.assertTrue(node_supported("v26.12.1"))
        self.assertFalse(node_supported("v25.0.0"))

    def test_ghidra_versions(self) -> None:
        self.assertFalse(ghidra_supported("12.1.4"))
        self.assertTrue(ghidra_supported("12.2"))
        self.assertFalse(ghidra_supported("11.4.2"))

    def test_java_range_from_ghidra_properties(self) -> None:
        properties = {"application.java.min": "25", "application.java.max": ""}
        self.assertFalse(java_acceptable("21.0.11", properties))
        self.assertTrue(java_acceptable("25.0.1", properties))
        properties["application.java.max"] = "25"
        self.assertTrue(java_acceptable("25.0.1", properties))
        self.assertFalse(java_acceptable("24.0.9", properties))
        self.assertFalse(java_acceptable("26.0.0", properties))

    def test_doctor_blocks_non_64_bit_architecture(self) -> None:
        for architecture in ("x86", "unknown"):
            with self.subTest(architecture=architecture):
                report = self._doctor_report(architecture=architecture)
                checks = {check["name"]: check for check in report["checks"]}  # type: ignore[index]
                self.assertFalse(checks["architecture"]["ok"])
                self.assertEqual(report["status"], "blocked")

    def test_doctor_blocks_missing_javac_even_when_java_works(self) -> None:
        report = self._doctor_report(javac_available=False)
        checks = {check["name"]: check for check in report["checks"]}  # type: ignore[index]
        self.assertTrue(checks["java"]["ok"])
        self.assertFalse(checks["jdk"]["ok"])
        self.assertIn("javac", checks["jdk"]["error"])
        self.assertEqual(report["status"], "blocked")

    def test_run_cli_is_refused_when_doctor_is_blocked(self) -> None:
        report = {
            "status": "blocked",
            "checks": [{"name": "jdk", "ok": False, "error": "javac not found"}],
        }
        stderr = io.StringIO()
        with patch.object(rea, "doctor", return_value=report) as doctor_mock, \
                patch.object(rea.shutil, "which") as which_mock, \
                patch.object(rea.subprocess, "run") as subprocess_mock, \
                patch.object(rea.sys, "stderr", stderr):
            result = rea.main(["run", "decompile"])
        self.assertEqual(result, 1)
        self.assertIn("jdk", stderr.getvalue())
        doctor_mock.assert_called_once_with(None)
        which_mock.assert_not_called()
        subprocess_mock.assert_not_called()


if __name__ == "__main__":
    unittest.main()
