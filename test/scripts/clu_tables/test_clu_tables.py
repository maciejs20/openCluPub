#!/usr/bin/env python3
# Self-test of scripts/gen/clu_tables.py: a small OM project fixture (fixtures/project, zipped by the test) in,
# the three headers of fixtures/expected out byte for byte; a second run leaves every header and its mtime alone; a
# project without one of the reference modules fails with its exact line; a wrong argument count exits 2.
# Run: python3 test/scripts/clu_tables/test_clu_tables.py (from the project root)

import os
import subprocess
import sys
import tempfile
import unittest
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
SCRIPT = os.path.join(ROOT, "scripts", "gen", "clu_tables.py")
HERE = os.path.dirname(os.path.abspath(__file__))
PROJECT = os.path.join(HERE, "fixtures", "project")
EXPECTED = os.path.join(HERE, "fixtures", "expected")
HEADERS = ["module_2_0_ANALOG_DIN_fv01_02.h", "module_2_0_DIGITAL_INPUT_MINI_FM_fv01_02.h", "module_one_wire_fv03_28.h"]


class CluTablesTest(unittest.TestCase):
    """One scratch directory per test: the zipped fixture project and the output directory."""

    def setUp(self):
        """Zips the fixture project into project.omp; makes an empty output directory."""
        self.tmp = tempfile.TemporaryDirectory()
        self.omp = os.path.join(self.tmp.name, "project.omp")
        self.out = os.path.join(self.tmp.name, "out")
        os.makedirs(self.out)
        self.zip_project()

    def tearDown(self):
        """Removes the scratch directory."""
        self.tmp.cleanup()

    def zip_project(self, replace=None):
        """Writes project.omp from the fixture files; `replace` = (file name, old text, new text) edits one file."""
        with zipfile.ZipFile(self.omp, "w") as archive:
            for name in ("system.xml", "system-gm.json", "properties.xml"):
                with open(os.path.join(PROJECT, name), encoding="utf-8") as f:
                    text = f.read()
                if replace and replace[0] == name:
                    text = text.replace(replace[1], replace[2])
                archive.writestr(name, text)

    def run_script(self, *args):
        """(exit code, stdout, stderr) of the generator run from the project root."""
        res = subprocess.run([sys.executable, "-I", SCRIPT, *args], capture_output=True, text=True, cwd=ROOT)
        return res.returncode, res.stdout, res.stderr

    def test_headers_match_the_expected_files(self):
        """Exit 0, every header path printed, every header byte-identical to its expected file."""
        code, out, _ = self.run_script(self.omp, self.out)
        self.assertEqual((code, out), (0, "".join(os.path.join(self.out, h) + "\n" for h in HEADERS)))
        for name in HEADERS:
            with open(os.path.join(self.out, name), encoding="utf-8") as got, \
                    open(os.path.join(EXPECTED, name + ".expected"), encoding="utf-8") as want:
                self.assertEqual(got.read(), want.read(), name)

    def test_second_run_writes_nothing(self):
        """The same project again: every header keeps its mtime."""
        self.run_script(self.omp, self.out)
        for name in HEADERS:
            os.utime(os.path.join(self.out, name), (1000000000, 1000000000))
        self.assertEqual(self.run_script(self.omp, self.out)[0], 0)
        for name in HEADERS:
            self.assertEqual(os.stat(os.path.join(self.out, name)).st_mtime, 1000000000, name)

    def test_missing_module_fails(self):
        """A project without the DIGITAL_INPUT_MINI_FM reference module: exit 1 with its line."""
        self.zip_project(("system.xml", 'reference="16212"', 'reference="99999"'))
        code, _, err = self.run_script(self.omp, self.out)
        self.assertEqual((code, err), (1, "module DIGITAL_INPUT_MINI_FM (16212) not found\n"))

    def test_wrong_argument_count_is_a_usage_error(self):
        """One argument only: exit 2 with the usage line."""
        self.assertEqual(self.run_script(self.omp),
                         (2, "", "usage: clu_tables.py <project.omp> <output directory>\n"))


if __name__ == "__main__":
    unittest.main()
