# Runs the node tests of the product's page scripts: test/web/request_auth/request_auth_test.js,
# test/web/page_names/page_names_test.js, test/web/retry_style/retry_style_test.js (stdlib unittest, Z-927) and
# test/web/status_push/status_push_test.js (the WebSocket status push of the page, operator 2026-11-02) and
# test/web/board_pins/board_pins_test.js (pin strip states of the board page, Z-887).
# Run from the project root: python3 -m unittest test/scripts/page_scripts/test_page_scripts.py
"""Runs the node tests of the page scripts."""

import os
import subprocess
import sys
import unittest

BUILD_SCRIPTS = os.path.normpath(
    os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "scripts", "build"))
sys.path.insert(0, BUILD_SCRIPTS)
import project_config  # noqa: E402 (names the shared scripts)
import project_paths  # noqa: E402

ROOT = project_paths.PROJECT_DIR


class PageRequests(unittest.TestCase):
    """The node test of the page requests."""

    def test_request_auth(self):
        """test/web/request_auth/request_auth_test.js passes."""
        run = subprocess.run(["node", "--test", "test/web/request_auth/request_auth_test.js"], cwd=ROOT,
                             stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=60)
        self.assertEqual(run.returncode, 0, run.stdout[-2000:])

    def test_page_names(self):
        """test/web/page_names/page_names_test.js passes."""
        run = subprocess.run(["node", "--test", "test/web/page_names/page_names_test.js"], cwd=ROOT,
                             stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=60)
        self.assertEqual(run.returncode, 0, run.stdout[-2000:])

    def test_retry_style(self):
        """test/web/retry_style/retry_style_test.js passes."""
        run = subprocess.run(["node", "test/web/retry_style/retry_style_test.js"], cwd=ROOT,
                             stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=60)
        self.assertEqual(run.returncode, 0, run.stderr[-2000:])

    def test_status_push(self):
        """test/web/status_push/status_push_test.js passes."""
        run = subprocess.run(["node", "--test", "test/web/status_push/status_push_test.js"], cwd=ROOT,
                             stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=60)
        self.assertEqual(run.returncode, 0, run.stdout[-2000:])

    def test_board_pins(self):
        """test/web/board_pins/board_pins_test.js passes."""
        run = subprocess.run(["node", "--test", "test/web/board_pins/board_pins_test.js"], cwd=ROOT,
                             stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=60)
        self.assertEqual(run.returncode, 0, run.stdout[-2000:])


if __name__ == "__main__":
    unittest.main()
