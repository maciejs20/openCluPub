#!/usr/bin/env python3
# Self-test of scripts/build/check_glyphs.py (PlatformIO pre script, run through test/scripts/support/pio_pre_script.py)
# on scratch projects: texts inside the font ranges pass, a character outside them fails with its exact line, a project
# without fonts stops, and the real project passes.  The script has no command line, so there is no usage case.
# Run: python3 test/scripts/check_glyphs/test_check_glyphs.py (from the project root)

import os
import subprocess
import sys
import tempfile
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
SCRIPT = os.path.join(ROOT, "scripts", "build", "check_glyphs.py")
RUNNER = os.path.join(ROOT, "test", "scripts", "support", "pio_pre_script.py")
# "Opts:" line of a generated font: ASCII and ą/ć (0x104-0x107), like the converter writes it.
FONT_TEXT = "/* Opts: --size 14 --font assets/fonts/x.ttf -r 0x20-0x7E,0x104-0x107 -o x.c */\n"


def run(project):
    """(exit code, stdout + stderr) of the pre script on project directory `project`."""
    res = subprocess.run([sys.executable, RUNNER, SCRIPT, "PROJECT_DIR=" + project], capture_output=True, text=True)
    return res.returncode, res.stdout + res.stderr


class CheckGlyphsTest(unittest.TestCase):
    """One scratch project per test."""

    def setUp(self):
        """Fresh project with one font file."""
        self.tmp = tempfile.TemporaryDirectory()
        self.project = self.tmp.name
        self.write("src/ui/fonts/font_pl_14.c", FONT_TEXT)

    def tearDown(self):
        """Removes the scratch project."""
        self.tmp.cleanup()

    def write(self, rel, text):
        """Writes `text` to `rel` under the project."""
        path = os.path.join(self.project, rel)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w", encoding="utf-8") as f:
            f.write(text)

    def test_text_inside_the_ranges_passes(self):
        """A screen text with ą and a comment with ż (comments are not shown) pass."""
        self.write("src/ui/a.cpp", '// ż in a comment\nconst char *k = "ąć";\n')
        self.assertEqual(run(self.project), (0, "[check-glyphs] OK (1 czcionek)\n"))

    def test_character_outside_the_ranges_fails(self):
        """ż (U+017C) in a src/diag text stops the build with its exact line and the hint."""
        self.write("src/diag/b.h", 'const char *k = "żaba";\n')
        code, out = run(self.project)
        self.assertEqual(code, 1)
        self.assertEqual(out.splitlines()[0],
                         "[check-glyphs] BŁĄD: znak U+017C nie ma glifu w czcionkach (src/diag/b.h)")

    def test_project_without_fonts_stops(self):
        """No font_pl_*.c: exit 1 with the missing-fonts line."""
        os.remove(os.path.join(self.project, "src/ui/fonts/font_pl_14.c"))
        self.assertEqual(run(self.project), (1, "[check-glyphs] BŁĄD: brak czcionek src/ui/fonts/font_pl_*.c\n"))

    def test_real_project_passes(self):
        """The texts of the project fit its committed fonts."""
        self.assertEqual(run(ROOT)[0], 0)


if __name__ == "__main__":
    unittest.main()
