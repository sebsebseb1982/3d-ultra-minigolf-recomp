from __future__ import annotations

import importlib.util
from pathlib import Path
import tempfile
import unittest

MODULE_PATH = Path(__file__).resolve().parents[1] / "tools" / "portmaster" / "package.py"
SPEC = importlib.util.spec_from_file_location("minigolf_package", MODULE_PATH)
assert SPEC and SPEC.loader
package = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(package)


class PackagePathTests(unittest.TestCase):
    def test_accepts_binary_without_build_paths(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            binary = Path(temporary) / "binary"
            binary.write_bytes(b"\x7fELF+clean")
            package.validate_no_build_paths(binary, (Path(temporary),))

    def test_rejects_project_path(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary).resolve()
            binary = root / "binary"
            binary.write_bytes(b"prefix" + str(root).encode() + b"/src/main.cpp")
            with self.assertRaisesRegex(RuntimeError, "Build/source path"):
                package.validate_no_build_paths(binary, (root,))

    def test_rejects_foreign_cache_marker(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            binary = Path(temporary) / "binary"
            binary.write_bytes(b"C:/other/project/build-portmaster/_work/object")
            with self.assertRaisesRegex(RuntimeError, "build-portmaster"):
                package.validate_no_build_paths(binary, ())


class BuildInfoTests(unittest.TestCase):
    def make_info(self, root: Path) -> dict[str, Path]:
        binaries = {"minigolf": root / "minigolf", "minigolf-data": root / "minigolf-data"}
        for name, binary in binaries.items():
            binary.write_bytes(name.encode())
        info = {
            "runtime_linkage": "static libc++/libc++abi/libunwind/compiler_rt; system SDL2 and glibc",
            "license_files": [
                "ZIG-LICENSE.txt",
                "LIBCXX-LICENSE.txt",
                "LIBCXXABI-LICENSE.txt",
                "LIBUNWIND-LICENSE.txt",
                "RUNTIME-NOTICE.txt",
            ],
            "binaries": {
                name: {"sha256": package.sha256(binary)} for name, binary in binaries.items()
            },
        }
        (root / "build-info.json").write_text(package.json.dumps(info), encoding="utf-8")
        return binaries

    def test_valid_build_info(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            binaries = self.make_info(root)
            package.validate_build_info(root, binaries)

    def test_missing_build_info_is_rejected(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            with self.assertRaisesRegex(RuntimeError, "Missing"):
                package.validate_build_info(root, {})

    def test_stale_binary_hash_is_rejected(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            binaries = self.make_info(root)
            binaries["minigolf"].write_bytes(b"changed")
            with self.assertRaisesRegex(RuntimeError, "hash mismatch"):
                package.validate_build_info(root, binaries)

    def test_non_object_build_info_is_rejected_cleanly(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            (root / "build-info.json").write_text("[]", encoding="utf-8")
            with self.assertRaisesRegex(RuntimeError, "JSON object"):
                package.validate_build_info(root, {})


class LauncherTests(unittest.TestCase):
    def test_exit_hotkey(self) -> None:
        # Started before the game. With -c, gptokeyb would type keys too.
        launcher = (MODULE_PATH.parent / "port" / package.LAUNCHER).read_text(encoding="utf-8")
        hotkey = '$GPTOKEYB "minigolf.aarch64" &\n'
        self.assertIn(hotkey, launcher)
        self.assertLess(launcher.index(hotkey), launcher.index("./minigolf.aarch64 --play"))


if __name__ == "__main__":
    unittest.main()
