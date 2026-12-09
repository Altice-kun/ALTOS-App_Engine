"""Exercise ALTOS application packaging and the kernel's package parser."""

import ctypes as C
from pathlib import Path
import struct
import shutil
import subprocess
import sys
import unittest


ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from tools.build_alt_app import build, package


BUILD = ROOT / "build" / "tests" / "alt-package"
BUILD.mkdir(parents=True, exist_ok=True)
obj, dll = BUILD / "package_bridge.obj", BUILD / "altos_app_package_tests.dll"
subprocess.run([
    "clang", "-target", "x86_64-pc-windows-msvc", "-O2", "-ffreestanding",
    "-fno-stack-protector", "-ffunction-sections", "-fdata-sections",
    "-c", str(ROOT / "tests/alt_app_package_bridge.c"), "-o", str(obj),
], check=True)
linker = [shutil.which("lld-link")] if shutil.which("lld-link") else [shutil.which("ld.lld"), "-flavor", "link"]
subprocess.run([
    *linker, "/dll", "/noentry", "/nodefaultlib", "/opt:ref", "/out:" + str(dll), str(obj),
], check=True)


class Package(C.Structure):
    _fields_ = [("title", C.c_char * 32), ("elf", C.c_void_p), ("elf_size", C.c_uint)]


L = C.CDLL(str(dll))
L.test_altos_app_parse.argtypes = [C.c_void_p, C.c_uint, C.POINTER(Package)]
L.test_altos_app_parse.restype = C.c_int


class AltAppPackageTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.image = build(BUILD).read_bytes()
        cls.elf = (BUILD / "hello.elf").read_bytes()

    def test_actual_sample_package_and_payload_location(self):
        self.assertEqual(self.image, package(self.elf, "Hello ALTOS"))
        self.assertEqual(len(self.image), len(self.elf) + 48)
        self.assertEqual(struct.unpack_from("<8sHHI", self.image), (b"ALTOSAPP", 1, 0, len(self.elf)))
        data, parsed = C.create_string_buffer(self.image), Package()
        self.assertEqual(L.test_altos_app_parse(data, len(self.image), C.byref(parsed)), 0)
        self.assertEqual(parsed.title, b"Hello ALTOS")
        self.assertEqual(parsed.elf, C.addressof(data) + 48)
        self.assertEqual(C.string_at(parsed.elf, parsed.elf_size), self.elf)

    def test_invalid_titles_versions_sizes_and_padding(self):
        changes = {
            "wrong signature": (0, b"X"),
            "unknown version": (8, b"\x02"),
            "nonzero flags": (10, b"\x01"),
            "invalid length": (12, b"\xff\xff\xff\xff"),
            "empty title": (16, bytes(32)),
            "control character": (16, b"\n"),
            "non-ASCII title": (16, b"\xcc"),
            "unterminated title": (16, b"A" * 32),
            "nonzero bytes after terminator": (47, b"X"),
        }
        for name, (at, patch) in changes.items():
            with self.subTest(name=name):
                data = self.image[:at] + patch + self.image[at + len(patch):]
                parsed = Package(b"unchanged", None, 0)
                self.assertEqual(L.test_altos_app_parse(data, len(data), C.byref(parsed)), -1)
                self.assertEqual(parsed.title, b"unchanged")
        for length in (0, 47, 111, len(self.image) - 1, 48 + 512 * 1024 + 1):
            with self.subTest(length=length):
                self.assertEqual(L.test_altos_app_parse(self.image, length, C.byref(Package())), -1)

    def test_null_arguments_are_rejected(self):
        self.assertEqual(L.test_altos_app_parse(None, len(self.image), C.byref(Package())), -1)
        self.assertEqual(L.test_altos_app_parse(self.image, len(self.image), None), -1)

    def test_packer_rejects_bad_title_and_wrong_elf_machine(self):
        for title in ("", "A" * 32, "text\n", "資料"):
            with self.subTest(title=title), self.assertRaises(ValueError):
                package(self.elf, title)
        wrong_machine = bytearray(self.elf)
        struct.pack_into("<H", wrong_machine, 18, 183)
        with self.assertRaises(ValueError):
            package(wrong_machine, "Wrong machine")


if __name__ == "__main__":
    unittest.main()
