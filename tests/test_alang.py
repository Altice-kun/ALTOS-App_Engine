"""Alang diagnostics and the standalone source-to-package entry point."""

from pathlib import Path
import struct
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))

from tools.alang import compile_source
from tools.build_alt_app import build_application


class AlangTests(unittest.TestCase):
    def test_reports_source_locations_for_invalid_programs(self):
        cases = (
            ('fn main() {\n  let n = value;\n}', r'2:11: undeclared variable'),
            ('fn main() {\n  unknown();\n}', r'2:3: unknown function'),
            ('fn main() { f(1, 2); }\nfn f(n) { return n; }', r'expects 1 arguments'),
            ('fn main() { return 9223372036854775808; }', r'outside the signed 64-bit range'),
            ('fn main() { write("\\u0000"); }', r'NUL is not allowed'),
            ('fn main() { /* unfinished', r'invalid token'),
            ('extern fn _start(); fn main() {}', r'reserved native symbol'),
            ('fn main(n) {}', r'fn main\(\) with no parameters'),
        )
        for source, message in cases:
            with self.subTest(source=source):
                with self.assertRaisesRegex(ValueError, rf'APP\.alang:.*{message}'):
                    compile_source(source, 'APP.alang')

    def test_only_entry_module_may_define_main(self):
        helper = 'export fn twice(n) { return n * 2; }'
        generated = compile_source(helper, 'helper.alang', entry=False)
        self.assertIn('__asm__("twice")', generated)
        self.assertNotIn('ALTOS_APP_MAIN', generated)
        with self.assertRaisesRegex(ValueError, 'cannot define fn main'):
            compile_source('fn main() {}', entry=False)

    def test_build_failure_preserves_existing_package(self):
        with tempfile.TemporaryDirectory(dir=ROOT / 'build') as directory:
            work = Path(directory)
            source = work / 'app.alang'
            output = work / 'app.ALT'
            source.write_text('fn main() { print(42); return 3; }', encoding='utf-8')
            build_application(source, output, 'Alang test')
            image = output.read_bytes()
            self.assertEqual(struct.unpack_from('<8sHHI32s', image),
                             (b'ALTOSAPP', 1, 0, len(image) - 48, b'Alang test'.ljust(32, b'\0')))
            self.assertEqual(image[48:52], b'\x7fELF')
            source.write_text('fn main() { print(unknown); }', encoding='utf-8')
            with self.assertRaisesRegex(ValueError, 'undeclared variable'):
                build_application(source, output, 'Invalid')
            self.assertEqual(output.read_bytes(), image)
            legacy = work / 'legacy.bin'
            legacy.write_bytes(image[48:])
            build_application(legacy, output, 'Alang test')
            self.assertEqual(output.read_bytes(), image)

    def test_direct_elf_matches_package_payload_and_survives_failed_rebuild(self):
        with tempfile.TemporaryDirectory(dir=ROOT / 'build') as directory:
            work = Path(directory)
            source = work / 'app.alang'
            packaged = work / 'app.ALT'
            direct = work / 'app.ELF'
            explicit = work / 'app.bin'
            source.write_text('fn main() { print(42); return 3; }', encoding='utf-8')
            build_application(source, packaged)
            build_application(source, direct)
            elf = direct.read_bytes()
            self.assertTrue(elf.startswith(b'\x7fELF'))
            self.assertEqual(elf, packaged.read_bytes()[48:])

            build_application(direct, explicit, elf_output=True)
            self.assertEqual(explicit.read_bytes(), elf)
            corrupt = work / 'corrupt.elf'
            corrupt.write_bytes(elf[:16] + b'\0\0' + elf[18:])
            with self.assertRaisesRegex(ValueError, 'static x86-64 ELF'):
                build_application(corrupt, direct)
            self.assertEqual(direct.read_bytes(), elf)


if __name__ == '__main__':
    unittest.main()
