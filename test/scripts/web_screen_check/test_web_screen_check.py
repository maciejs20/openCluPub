#!/usr/bin/env python3
# Self-test of scripts/test/web/web_screen_check.py without a browser: the image count check of one run against a
# request log fixture (passing and failing count with the exact result), the file name rule of "Zapisz PNG" and the
# usage error (exit 2).  The full run in Chromium against the mock API is not part of this self-test.
# Run: python3 test/scripts/web_screen_check/test_web_screen_check.py (from the project root)

import os
import subprocess
import sys
import tempfile
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
SCRIPT = os.path.join(ROOT, "scripts", "test", "web", "web_screen_check.py")
sys.path.insert(0, os.path.dirname(SCRIPT))
import web_screen_check  # noqa: E402


class WebScreenCheckTest(unittest.TestCase):
    """A run object without a browser on a scratch request log."""

    def setUp(self):
        """Run of scenario "ok" whose mock log holds two image requests and one status request."""
        self.tmp = tempfile.TemporaryDirectory()
        self.run = web_screen_check.Run.__new__(web_screen_check.Run)
        self.run.results = []
        self.run.scenario = "ok"
        self.run.log = os.path.join(self.tmp.name, "requests-ok.log")
        with open(self.run.log, "w", encoding="utf-8") as f:
            f.write("GET /api/screen 200\nGET /api/status 200\nGET /api/screen 200\n")

    def tearDown(self):
        """Removes the scratch log."""
        self.tmp.cleanup()

    def test_expected_image_count_passes(self):
        """Two image requests expected and seen: the check passes."""
        self.run.expect("two images", 2)
        self.assertEqual(self.run.results, [("ok", "two images", True, "images 2, expected 2")])

    def test_wrong_image_count_fails(self):
        """One image expected, two seen: the check fails with both counts."""
        self.run.expect("one image", 1)
        self.assertEqual(self.run.results, [("ok", "one image", False, "images 2, expected 1")])

    def test_png_file_name_rule(self):
        """The saved file name: openclu-ekran-<date>-<time>.png only."""
        self.assertIsNotNone(web_screen_check.FILE_NAME.match("openclu-ekran-20261124-101500.png"))
        self.assertIsNone(web_screen_check.FILE_NAME.match("panel-ekran-20261124-101500.png"))

    def test_unknown_option_is_a_usage_error(self):
        """An unknown option: exit 2 (argparse) before any browser starts."""
        res = subprocess.run([sys.executable, SCRIPT, "--bogus"], capture_output=True, text=True, cwd=ROOT)
        self.assertEqual(res.returncode, 2)


if __name__ == "__main__":
    unittest.main()
