#!/usr/bin/env python3
# Self-test of scripts/test/web/web_page.py (start of the browser checks on the espPlatform web_shots interface) and
# of the start of the two checks without a browser: opening a tab through web_shots.new_page/load, exit 2 without
# Playwright, exit 2 of both checks when no Chromium starts, and web_fixed_check recording an error of one check
# function as a failed check.
# Run: python3 test/scripts/web_page/test_web_page.py (from the project root)

import builtins
import io
import os
import subprocess
import sys
import tempfile
import unittest
from contextlib import redirect_stdout
from unittest import mock

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
WEB_DIR = os.path.join(ROOT, "scripts", "test", "web")
sys.path.insert(0, WEB_DIR)
import web_fixed_check  # noqa: E402
import web_page  # noqa: E402


class WebPageTest(unittest.TestCase):
    """Helpers with the platform calls replaced by mocks; the checks as subprocesses without a browser."""

    def setUp(self):
        """Scratch directory for an empty Playwright browser store."""
        self.tmp = tempfile.TemporaryDirectory()

    def tearDown(self):
        """Removes the scratch directory."""
        self.tmp.cleanup()

    def test_open_tab_uses_new_page_and_loads_the_tab(self):
        """open_tab opens a 1280 px light page through new_page and loads the URL with the tab hash."""
        page = object()
        with mock.patch.object(web_page.web_shots, "new_page", return_value=page) as new_page, \
                mock.patch.object(web_page.web_shots, "load") as load:
            self.assertIs(web_page.open_tab("B", "http://h/", "modules", True, "ok modules"), page)
        new_page.assert_called_once_with("B", "http://h/", 1280, "light", True, "ok modules")
        load.assert_called_once_with(page, "http://h/#modules")

    def test_missing_playwright_exits_2(self):
        """Without Playwright for Python the start prints the reason and exits 2."""
        real_import = builtins.__import__

        def no_playwright(name, *args, **kwargs):
            """Import that fails for the playwright package only."""
            if name.startswith("playwright"):
                raise ImportError("No module named 'playwright'")
            return real_import(name, *args, **kwargs)
        out = io.StringIO()
        with mock.patch.object(builtins, "__import__", no_playwright), redirect_stdout(out), \
                self.assertRaises(SystemExit) as ctx:
            web_page.sync_playwright_or_exit("t")
        self.assertEqual((ctx.exception.code, out.getvalue()),
                         (2, "[t] Playwright for Python missing: No module named 'playwright'\n"))

    def _run_without_browser(self, script):
        """Exit code and output of `script` with an empty browser store and a missing Chromium path."""
        env = dict(os.environ, PLAYWRIGHT_BROWSERS_PATH=self.tmp.name)
        env.pop("PLAYWRIGHT_CHROMIUM", None)
        proc = subprocess.run([sys.executable, os.path.join(WEB_DIR, script), "--chromium",
                               os.path.join(self.tmp.name, "none")], cwd=ROOT, env=env, capture_output=True,
                              text=True, timeout=60)
        return proc.returncode, proc.stdout

    def test_fixed_check_without_browser_exits_2(self):
        """web_fixed_check.py starts and stops with exit 2 and the reason when no Chromium starts."""
        code, out = self._run_without_browser("web_fixed_check.py")
        self.assertEqual((code, out.startswith("[web-shots] no browser: ")), (2, True), out)

    def test_screen_check_without_browser_exits_2(self):
        """web_screen_check.py starts and stops with exit 2 and the reason when no Chromium starts."""
        code, out = self._run_without_browser("web_screen_check.py")
        self.assertEqual((code, out.startswith("[web-shots] no browser: ")), (2, True), out)

    def test_fixed_check_records_a_check_error(self):
        """An error inside one check function becomes one failed check named after the function."""
        def broken_check(page, expect):
            """Check function that fails like a missing element."""
            raise IndexError("list index out of range\nmore")
        page = mock.Mock()
        results = []
        with mock.patch.object(web_fixed_check, "Page", return_value=page):
            web_fixed_check.run("B", "ok", "modules", self.tmp.name, results, broken_check)
        self.assertEqual(results, [("ok modules", "broken_check", False, "list index out of range")])
        page.close.assert_called_once_with()


if __name__ == "__main__":
    unittest.main()
