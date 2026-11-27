#!/usr/bin/env python3
# Tests of openClu's routes of the preview server (scripts/dev/preview_routes.py) through the shared server,
# scenario ok.
# Run: python3 test/scripts/preview_routes/test_preview_routes.py

import json
import os
import sys
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
sys.path.insert(0, os.path.join(ROOT, "platform", "scripts", "web"))
import web_preview  # noqa: E402
# The platform's server test case is imported for its server setup only.  Its module sets PLATFORM_FIXTURE=1 at import;
# web_preview (above) already chose the openClu product, and the variable is restored so nothing later sees it.
_FIXTURE_ENV = os.environ.get("PLATFORM_FIXTURE")
import test_web_preview  # noqa: E402
if _FIXTURE_ENV is None:
    os.environ.pop("PLATFORM_FIXTURE", None)
else:
    os.environ["PLATFORM_FIXTURE"] = _FIXTURE_ENV


# CSRF header of a page request: every state change, also one without login, passes the CSRF check
# (docs/coding-rules/rules/web-auth.md §Session and requests; the shared preview checks it before the session gate).
FETCH = {"X-Requested-With": "fetch"}


class PreviewRoutesTest(test_web_preview.ServerCase):
    """openClu's preview routes; one server per test on a free port of the loopback (setup of the platform case)."""

    def test_fixture_routes_of_the_product(self):
        for path in ("/api/config", "/api/clu/devices", "/api/plugins", "/api/memory", "/health/ready"):
            self.assertEqual(self.get(path)[0], 200, path)

    def test_mqtt_query_fixture(self):
        self.assertEqual(self.get("/api/plugins/config?id=mqtt")[0], 200)

    def test_unknown_expander_answers_404(self):
        self.assertEqual(self.get("/api/plugins/config?id=none")[0], 404)

    def test_screen_pattern_header(self):
        status, body = self.get("/api/screen")
        self.assertEqual((status, body[:4]), (200, b"PSCR"))

    def test_onewire_check_serial_and_refusal(self):
        status, body = self.get("/api/plugins/onewire/check?id=12")
        self.assertEqual((status, json.loads(body)["sn"]), (200, 12))
        self.assertEqual(self.get("/api/plugins/onewire/check?id=x")[0], 400)

    def test_mock_state_moves_the_frame_without_login(self):
        before = json.loads(self.get("/api/status")[1])["display"]["frame"]
        status, body, _ = self.request("/__mock/state", "POST", {"frame": 2}, FETCH)
        self.assertEqual((status, json.loads(body)["display"]["frame"]), (200, before + 2))

    def test_wifi_scan_post_needs_no_login(self):
        self.assertEqual(self.request("/api/wifi/scan", "POST", None, FETCH)[0], 200)

    def test_open_post_without_csrf_header_refused(self):
        for path in ("/__mock/state", "/api/wifi/scan"):
            self.assertEqual(self.request(path, "POST", {})[0], 403, path)

    def test_state_changes_refused_without_login(self):
        for path, method in (("/api/config", "POST"), ("/api/clu/devices", "PUT"), ("/api/reboot", "POST"),
                             ("/api/coredump", "DELETE")):
            self.assertIn(self.request(path, method, {} if method != "DELETE" else None)[0], (401, 403), path)


if __name__ == "__main__":
    unittest.main()
