"""Exercise Windows hidapi deployment rules with compiler-free CMake fixtures."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest


CMAKE = os.environ.get("CMAKE_COMMAND", "cmake")
RULES = Path(__file__).resolve().parents[1] / "cmake/install_hidapi.cmake"


class HidapiInstallTests(unittest.TestCase):
    def check_install(self, target, kind, *, vcpkg):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            package = root / ("share/hidapi" if vcpkg else "lib/cmake/hidapi")
            package.mkdir(parents=True)
            if vcpkg:
                (package / "copyright").write_bytes(b"license")
            (root / "hidapi.dll").write_bytes(b"runtime")
            (root / "CMakeLists.txt").write_text(f"""
cmake_minimum_required(VERSION 3.30)
project(HidapiInstall NONE)
set(CMAKE_INSTALL_BINDIR bin)
set(hidapi_DIR "{package.as_posix()}")
add_library(hidapi::{target} {kind} IMPORTED)
if(TARGET hidapi::winapi)
    add_library(hidapi::hidapi INTERFACE IMPORTED)
    target_link_libraries(hidapi::hidapi INTERFACE hidapi::winapi)
endif()
if("{kind}" STREQUAL "SHARED")
    set_target_properties(hidapi::{target} PROPERTIES
        IMPORTED_CONFIGURATIONS RELEASE
        IMPORTED_LOCATION_RELEASE "{root.as_posix()}/hidapi.dll")
endif()
include("{RULES.as_posix()}")
""", encoding="utf-8")
            config = subprocess.run(
                [CMAKE, "-S", ".", "-B", "build", "-DCMAKE_SYSTEM_NAME=Windows",
                 "-DCMAKE_BUILD_TYPE=Release"], cwd=root, text=True, capture_output=True)
            self.assertEqual(config.returncode, 0, config.stdout + config.stderr)
            subprocess.run([CMAKE, "--install", "build", "--config", "Release",
                            "--prefix", str(root / "install")], cwd=root, check=True)

            files = {f.relative_to(root / "install").as_posix(): f.read_bytes()
                     for f in (root / "install").rglob("*") if f.is_file()}
            expected = {}
            if kind == "SHARED":
                expected["bin/hidapi.dll"] = b"runtime"
            if vcpkg:
                expected["licenses/hidapi/copyright"] = b"license"
            else:
                self.assertIn("copyright", config.stderr)
            if kind == "INTERFACE":
                self.assertIn("hidapi.dll", config.stderr)
            self.assertEqual(files, expected)

    def test_vcpkg_backends(self):
        for kind in ("STATIC", "SHARED"):
            with self.subTest(kind=kind):
                self.check_install("winapi", kind, vcpkg=True)

    def test_upstream_without_copyright(self):
        self.check_install("winapi", "SHARED", vcpkg=False)

    def test_generic_target_only(self):
        for kind in ("STATIC", "SHARED", "INTERFACE"):
            with self.subTest(kind=kind):
                self.check_install("hidapi", kind, vcpkg=False)


if __name__ == "__main__":
    unittest.main()
