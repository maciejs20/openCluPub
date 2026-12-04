#!/usr/bin/env python3
# Self-test of scripts/test/web/web_fixed_check.py without a browser: check functions against a fake page (passing
# and failing values with their exact result) and the usage error (exit 2).  The full run in Chromium against the
# mock API is not part of this self-test (docs/testy.md lists it with the page checks).
# Run: python3 test/scripts/web_fixed_check/test_web_fixed_check.py (from the project root)

import os
import subprocess
import sys
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
SCRIPT = os.path.join(ROOT, "scripts", "test", "web", "web_fixed_check.py")
sys.path.insert(0, os.path.dirname(SCRIPT))
import web_fixed_check  # noqa: E402


class FakePage:
    """Answers of the page helpers the checks call: request counts and element texts by key."""

    def __init__(self, requests=None, texts=None):
        self._requests = requests or {}
        self._texts = texts or {}

    def requests(self, prefix):
        """Mock request count of `prefix`."""
        return self._requests.get(prefix, 0)

    def text(self, selector):
        """Joined visible text of `selector`."""
        return self._texts.get(selector, "")


def results_of(check, page):
    """[(name, ok, detail)] recorded by `check` on `page`."""
    out = []
    check(page, lambda name, ok, detail: out.append((name, bool(ok), detail)))
    return out


class WebFixedCheckTest(unittest.TestCase):
    """Check functions and command line; no state between tests."""

    def test_locked_settings_passes_without_scan(self):
        """No Wi-Fi scan request on an Ethernet board: the check passes."""
        self.assertEqual(results_of(web_fixed_check.locked_settings, FakePage()), [("no Wi-Fi scan", True, "scans 0")])

    def test_locked_settings_fails_on_a_scan(self):
        """One Wi-Fi scan request: the check fails with the count."""
        page = FakePage(requests={"GET /api/wifi/scan": 1})
        self.assertEqual(results_of(web_fixed_check.locked_settings, page), [("no Wi-Fi scan", False, "scans 1")])

    def test_devkit_status_capacity_warning(self):
        """The capacity warning title in the attention list passes; without it the check fails with the text."""
        page = FakePage(texts={"#attention": "Pojemnosc plytki prawie wyczerpana Moduły TF-Bus: 2 z 2 na tej płytce."})
        self.assertEqual(results_of(web_fixed_check.devkit_status, page)[0][:2], ("capacity warning", True))
        self.assertEqual(results_of(web_fixed_check.devkit_status, FakePage(texts={"#attention": "Brak uwag"})),
                         [("capacity warning", False, "Brak uwag")])

    def test_unknown_option_is_a_usage_error(self):
        """An unknown option: exit 2 (argparse) before any browser starts."""
        res = subprocess.run([sys.executable, SCRIPT, "--bogus"], capture_output=True, text=True, cwd=ROOT)
        self.assertEqual(res.returncode, 2)


if __name__ == "__main__":
    unittest.main()
