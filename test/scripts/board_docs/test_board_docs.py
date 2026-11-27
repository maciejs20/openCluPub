#!/usr/bin/env python3
# Self-test of scripts/gen/board_docs.py on a scratch project: the real KC868-A2v3 board spec and the shared pin types
# in, a stale docs/targets.md table out as the committed table; a second run leaves the file and its mtime alone;
# --check on a stale table and a document without markers fail with their exact lines; an unknown option exits 2.
# Run: python3 test/scripts/board_docs/test_board_docs.py (from the project root)

import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
SCRIPT = os.path.join(ROOT, "scripts", "gen", "board_docs.py")
BOARD = "kc868_a2v3"
TYPES = os.path.join("platform", "lib", "core", "board_base", "src", "board_base.h")
SPEC = os.path.join("src", "bsp", "boards", BOARD, "board_spec.h")
DOC = os.path.join("docs", "targets.md")
BEGIN = "<!-- board-pins:%s begin -->" % BOARD
END = "<!-- board-pins:%s end -->" % BOARD
STALE_LINE = "board_docs: docs/targets.md: pin tables are stale (run python3 scripts/gen/board_docs.py)\n"


def committed_block():
    """The KC868-A2v3 table block of the real docs/targets.md (markers included)."""
    with open(os.path.join(ROOT, DOC), encoding="utf-8") as f:
        return re.search(re.escape(BEGIN) + r".*?" + re.escape(END), f.read(), re.S).group(0)


class BoardDocsTest(unittest.TestCase):
    """One scratch project per test with one board and a stale table."""

    def setUp(self):
        """Copies the pin types and the board spec; writes a document with an empty table between the markers."""
        self.tmp = tempfile.TemporaryDirectory()
        self.root = self.tmp.name
        for rel in (TYPES, SPEC):
            os.makedirs(os.path.dirname(os.path.join(self.root, rel)), exist_ok=True)
            shutil.copy(os.path.join(ROOT, rel), os.path.join(self.root, rel))
        self.doc = os.path.join(self.root, DOC)
        self.write_doc("# Targets\n\n%s\nold\n%s\n" % (BEGIN, END))

    def tearDown(self):
        """Removes the scratch project."""
        self.tmp.cleanup()

    def write_doc(self, text):
        """Writes the scratch docs/targets.md."""
        os.makedirs(os.path.dirname(self.doc), exist_ok=True)
        with open(self.doc, "w", encoding="utf-8") as f:
            f.write(text)

    def run_script(self, *args):
        """(exit code, stdout + stderr) of the generator in the scratch project."""
        res = subprocess.run([sys.executable, SCRIPT, *args], capture_output=True, text=True, cwd=self.root)
        return res.returncode, res.stdout + res.stderr

    def test_stale_table_is_rewritten_to_the_committed_one(self):
        """The generated table equals the committed table of the board."""
        self.assertEqual(self.run_script(), (0, "board_docs: docs/targets.md updated\n"))
        with open(self.doc, encoding="utf-8") as f:
            self.assertEqual(f.read(), "# Targets\n\n%s\n" % committed_block())

    def test_second_run_writes_nothing(self):
        """A current document: "unchanged" and the same mtime."""
        self.run_script()
        os.utime(self.doc, (1000000000, 1000000000))
        self.assertEqual(self.run_script(), (0, "board_docs: docs/targets.md unchanged\n"))
        self.assertEqual(os.stat(self.doc).st_mtime, 1000000000)
        self.assertEqual(self.run_script("--check"), (0, ""))

    def test_check_fails_on_a_stale_table(self):
        """--check on the stale table: exit 1 with the stale line, the file unchanged."""
        self.assertEqual(self.run_script("--check"), (1, STALE_LINE))
        with open(self.doc, encoding="utf-8") as f:
            self.assertIn("\nold\n", f.read())

    def test_missing_markers_fail(self):
        """A document without the board's markers: exit 1 naming the board."""
        self.write_doc("# Targets\n")
        self.assertEqual(self.run_script(), (1, "board_docs: docs/targets.md: no markers for %s\n" % BOARD))

    def test_unknown_option_is_a_usage_error(self):
        """An unknown option: exit 2 with the usage line, nothing written."""
        self.assertEqual(self.run_script("--bogus"), (2, "usage: python3 scripts/gen/board_docs.py [--check]\n"))


if __name__ == "__main__":
    unittest.main()
