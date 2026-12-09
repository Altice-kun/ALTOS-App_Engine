"""Check the source subset shared by the ALTOS scripting frontends."""

from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from tools.alang_scripts import translate


class ScriptCompatibilityTests(unittest.TestCase):
    def test_same_loop_and_output_from_three_source_languages(self):
        programs = {
            ".py": 'n = 3\nwhile n > 0:\n    print(n)\n    n = n - 1\nprint("完了")\n',
            ".rb": 'n = 3\nwhile n > 0\n  puts n\n  n = n - 1\nend\nputs "完了"\n',
            ".js": 'let n = 3; while (n > 0) { console.log(n); n = n - 1; } console.log("完了");',
        }
        translated = {translate(source, suffix) for suffix, source in programs.items()}
        self.assertEqual(len(translated), 1)
        program = translated.pop()
        self.assertIn('let script_n = 3;', program)
        self.assertIn('print("完了");', program)

    def test_ruby_preserves_print_and_puts_newline_rules(self):
        source = r'''print "a"; puts "b\n"; puts "c"; puts 'd\n' '''
        program = translate(source, "rb")
        self.assertIn('write("a");', program)
        self.assertIn(r'write("b\n");', program)
        self.assertIn('print("c");', program)
        self.assertIn(r'print("d\\n");', program)

    def test_nonportable_features_have_source_diagnostics(self):
        programs = {
            ".py": 'n = 2\nprint(n // 2)',
            ".rb": 'n = 2\nputs "#{n}"',
            ".js": 'let n = 2;\nconsole.log(n ** 2);',
        }
        for suffix, source in programs.items():
            with self.subTest(suffix=suffix), self.assertRaisesRegex(ValueError, rf"example\{suffix}:2:"):
                translate(source, suffix, "example" + suffix)

    def test_python_conditions_preserve_boolean_operand_semantics(self):
        program = translate('n = 2\nif n > 0 and not (n == 1):\n    print()\nelse:\n    sleep(n)\n', "python")
        self.assertIn('&&', program)
        self.assertIn('print("");', program)
        self.assertIn('sleep(script_n);', program)
        with self.assertRaisesRegex(ValueError, "requires boolean operands"):
            translate('if 2 and True:\n    print("ambiguous")\n', "python")

    def test_signed_64_bit_minimum_is_accepted_for_python_and_ruby(self):
        expected = "print((-9223372036854775807 - 1));"
        self.assertIn(expected, translate('print(-9223372036854775808)', "py"))
        self.assertIn(expected, translate('puts -9223372036854775808', "rb"))


if __name__ == "__main__":
    unittest.main()
