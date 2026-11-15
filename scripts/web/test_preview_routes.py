#!/usr/bin/env python3
# Tests of openClu's routes of the preview server (scripts/web/preview_routes.py) through the shared server,
# scenario ok.
# Run: python3 scripts/web/test_preview_routes.py

import json
import os
import sys
import tempfile
import threading
import unittest
import urllib.error
import urllib.request

sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))),
                                "platform", "scripts", "web"))
import web_preview  # noqa: E402


class PreviewRoutesTest(unittest.TestCase):
    """One server per test on a free port of the loopback."""

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.server = web_preview.make_server("ok", 0, os.path.join(self.tmp.name, "req.log"))
        self.base = "http://127.0.0.1:%d" % self.server.server_address[1]
        self.thread = threading.Thread(target=self.server.serve_forever)
        self.thread.start()

    def tearDown(self):
        self.server.shutdown()
        self.thread.join()
        self.server.server_close()
        self.tmp.cleanup()

    def request(self, path, method="GET", body=None):
        """(status, body bytes) of a request without login."""
        req = urllib.request.Request(self.base + path, method=method, data=body)
        try:
            with urllib.request.urlopen(req, timeout=10) as resp:
                return resp.status, resp.read()
        except urllib.error.HTTPError as err:
            with err:
                return err.code, err.read()

    def test_fixture_routes_of_the_product(self):
        for path in ("/api/config", "/api/clu/devices", "/api/plugins", "/api/memory", "/health/ready"):
            self.assertEqual(self.request(path)[0], 200, path)

    def test_mqtt_query_fixture(self):
        self.assertEqual(self.request("/api/plugins/config?id=mqtt")[0], 200)

    def test_unknown_expander_answers_404(self):
        self.assertEqual(self.request("/api/plugins/config?id=none")[0], 404)

    def test_screen_pattern_header(self):
        status, body = self.request("/api/screen")
        self.assertEqual((status, body[:4]), (200, b"PSCR"))

    def test_onewire_check_serial_and_refusal(self):
        status, body = self.request("/api/plugins/onewire/check?id=12")
        self.assertEqual((status, json.loads(body)["sn"]), (200, 12))
        self.assertEqual(self.request("/api/plugins/onewire/check?id=x")[0], 400)

    def test_mock_state_moves_the_frame_without_login(self):
        before = json.loads(self.request("/api/status")[1])["display"]["frame"]
        status, body = self.request("/__mock/state", "POST", b'{"frame": 2}')
        self.assertEqual((status, json.loads(body)["display"]["frame"]), (200, before + 2))

    def test_wifi_scan_post_needs_no_login(self):
        self.assertEqual(self.request("/api/wifi/scan", "POST", b"")[0], 200)

    def test_state_changes_refused_without_login(self):
        for path, method in (("/api/config", "POST"), ("/api/clu/devices", "PUT"), ("/api/reboot", "POST"),
                             ("/api/coredump", "DELETE")):
            self.assertIn(self.request(path, method, b"{}" if method != "DELETE" else None)[0], (401, 403), path)


if __name__ == "__main__":
    unittest.main()
