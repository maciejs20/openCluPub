#!/usr/bin/env python3
# Self-test of scripts/build/build_assets.py: every image format number equals its asset_image::k... constant of
# lib/assets/asset_image/src/asset_image.h (constexpr lines parsed); the owner env of the assets partition table comes
# from the board files (scratch projects with one, no and two owners; an env extending the owner does not count) and a
# run without --out exits 2 when there is not exactly one.
# Run: python3 test/scripts/build_assets/test_build_assets.py (from the project root)

import io
import os
import re
import sys
import tempfile
import unittest
from contextlib import redirect_stderr
from unittest import mock

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
sys.path.insert(0, os.path.join(ROOT, "scripts", "build"))
import build_assets  # noqa: E402

HEADER = os.path.join(ROOT, "lib", "assets", "asset_image", "src", "asset_image.h")
TABLE = "platform/partitions/16mb_ota_assets.csv"
# Python constant -> asset_image constant it mirrors.
PAIRS = {"MAGIC": "kMagic", "VERSION": "kVersion", "HEADER_BYTES": "kHeaderBytes", "ENTRY_BYTES": "kEntryBytes",
         "NAME_BYTES": "kNameBytes", "MAX_ENTRIES": "kMaxEntries", "DATA_ALIGN": "kDataAlign"}


def header_constants():
    """{name: value} of every integer `inline constexpr` of asset_image.h."""
    with open(HEADER, encoding="utf-8") as f:
        text = f.read()
    return {m.group(1): int(m.group(2), 0)
            for m in re.finditer(r"inline constexpr std::\w+ (k\w+) = (0x[0-9A-Fa-f]+|\d+)u?;", text)}


class FormatFactsTest(unittest.TestCase):
    """The Python format numbers against the firmware header."""

    def test_every_number_equals_its_firmware_constant(self):
        """Each pair has the same value; the comment of each Python number names its constant."""
        consts = header_constants()
        with open(build_assets.__file__, encoding="utf-8") as f:
            source = f.read()
        for py_name, cpp_name in PAIRS.items():
            self.assertEqual(getattr(build_assets, py_name), consts[cpp_name], py_name)
            self.assertRegex(source, r"\n%s = [^\n]*# asset_image::%s\b" % (py_name, cpp_name))


class DefaultEnvTest(unittest.TestCase):
    """Scratch projects with board.ini files only."""

    def setUp(self):
        """Empty scratch project."""
        self.tmp = tempfile.TemporaryDirectory()
        self.root = self.tmp.name

    def tearDown(self):
        """Removes the scratch project."""
        self.tmp.cleanup()

    def board(self, name, text):
        """Writes src/bsp/boards/<name>/board.ini."""
        path = os.path.join(self.root, "src", "bsp", "boards", name)
        os.makedirs(path)
        with open(os.path.join(path, "board.ini"), "w", encoding="utf-8") as f:
            f.write(text)

    def owner(self, name):
        """board.ini of board `name` whose env owns the assets table, plus an -ota env extending it."""
        self.board(name, "[env:%s-n16r8]\nboard_build.partitions = %s\n\n[env:%s-n16r8-ota]\nextends = env:%s-n16r8\n"
                   % (name, TABLE, name, name))

    def test_one_owner(self):
        """One env sets the table (its -ota env inherits it): that env."""
        self.owner("lcd")
        self.board("plain", "[env:plain-n16r8]\nboard_build.partitions = platform/partitions/16mb_ota.csv\n")
        self.assertEqual(build_assets.default_env(self.root, TABLE), "lcd-n16r8")

    def test_no_owner(self):
        """No env sets the table: EnvError naming none."""
        self.board("plain", "[env:plain-n16r8]\nboard_build.partitions = platform/partitions/16mb_ota.csv\n")
        with self.assertRaisesRegex(build_assets.EnvError, r"^0 envs set board_build.partitions = "
                                    r"16mb_ota_assets.csv in their board.ini \(none\)"):
            build_assets.default_env(self.root, TABLE)

    def test_two_owners(self):
        """Two envs set the table: EnvError naming both."""
        self.owner("lcd")
        self.owner("other")
        with self.assertRaisesRegex(build_assets.EnvError, r"^2 envs set .*\(lcd-n16r8, other-n16r8\)"):
            build_assets.default_env(self.root, TABLE)

    def test_real_project_owner(self):
        """The project's own boards: the Waveshare 4.3" env owns the assets table."""
        self.assertEqual(build_assets.default_env(ROOT, TABLE), "waveshare-s3-lcd43-n16r8")

    def test_run_without_out_exits_2_without_one_owner(self):
        """main() without --out: exit 2 and the error line when the owner is not unique."""
        err = io.StringIO()
        with mock.patch.object(build_assets, "default_env", side_effect=build_assets.EnvError("0 envs")), \
                mock.patch.object(sys, "argv", ["build_assets.py"]), redirect_stderr(err):
            self.assertEqual(build_assets.main(), 2)
        self.assertEqual(err.getvalue(), "[assets] error: 0 envs\n")


if __name__ == "__main__":
    unittest.main()
