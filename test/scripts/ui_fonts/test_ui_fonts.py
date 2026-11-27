#!/usr/bin/env python3
# Self-test of scripts/gen/ui_fonts.py without the font converter (lv_font_conv runs through npx and downloads the
# package, so the generation itself is not run here): the converter options of every font match the "Opts:" line of
# its committed src/ui/fonts/<name>.c (the line scripts/build/check_glyphs.py reads), the screen text ranges hold the
# Polish letters, a font differing from its options fails, and any argument exits 2.
# Run: python3 test/scripts/ui_fonts/test_ui_fonts.py (from the project root)

import os
import re
import subprocess
import sys
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
SCRIPT = os.path.join(ROOT, "scripts", "gen", "ui_fonts.py")
sys.path.insert(0, os.path.dirname(SCRIPT))
import ui_fonts  # noqa: E402

# Polish letters of the screen texts (ą ć ę ł ń ó ś ź ż and their capitals).
POLISH = "ąćęłńóśźżĄĆĘŁŃÓŚŹŻ"


def opts_line(name):
    """The converter options written into the committed font `name` ("Opts:" line), or None."""
    with open(os.path.join(ROOT, ui_fonts.OUT, name + ".c"), encoding="utf-8") as f:
        m = re.search(r"Opts: (.*)", f.read(4096))
    return m.group(1).strip() if m else None


def in_ranges(code, spec):
    """True when character code `code` is inside the converter range list `spec` ("0x20-0x7E,0xB0")."""
    for part in spec.split(","):
        low, _, high = part.partition("-")
        if int(low, 0) <= code <= int(high or low, 0):
            return True
    return False


class UiFontsTest(unittest.TestCase):
    """Pure parts of the generator; no state between tests."""

    def test_options_match_the_committed_fonts(self):
        """Every FONTS entry: its options are the Opts line of the committed file."""
        for entry in ui_fonts.FONTS:
            self.assertEqual(opts_line(entry[0]), " ".join(ui_fonts.converter_options(*entry)), entry[0])

    def test_changed_size_differs_from_the_committed_font(self):
        """A font generated with another size would not match its committed file (the comparison can fail)."""
        name, face, size, ranges, symbols = ui_fonts.FONTS[0]
        self.assertNotEqual(opts_line(name), " ".join(ui_fonts.converter_options(name, face, size + 1, ranges,
                                                                                 symbols)))

    def test_text_ranges_hold_the_polish_letters(self):
        """Every Polish letter and the ASCII printable range are inside TEXT_RANGES."""
        for ch in POLISH + "".join(chr(c) for c in range(0x20, 0x7F)):
            self.assertTrue(in_ranges(ord(ch), ui_fonts.TEXT_RANGES), "U+%04X" % ord(ch))

    def test_any_argument_is_a_usage_error(self):
        """An argument: exit 2 with the usage line, before the converter runs."""
        res = subprocess.run([sys.executable, SCRIPT, "--size"], capture_output=True, text=True, cwd=ROOT)
        self.assertEqual((res.returncode, res.stderr), (2, "usage: python3 scripts/gen/ui_fonts.py (no options)\n"))


if __name__ == "__main__":
    unittest.main()
