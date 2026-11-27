#!/usr/bin/env python3
# One-time provisioning of the 1-Wire thermometer correction (operator 2026-10-19, docs/api.md, docs/odstepstwa.md
# A-109) over the panel's web API: switches the setting ow_calibration on (POST /api/config), waits until the 1-Wire
# plugin has read its table, and writes the coefficients of a data file through PUT
# /api/plugins/onewire/calibration - only when the panel has no correction file yet, or always with --force.  The
# coefficients are never built into the firmware; the data file of the operator's KC868-A8 is
# scripts/dev/provision/kc868-a8/ow_calibration.json (the file format
# of /plugins/onewire-cal.json, its "items" are sent).
#
# Usage:
#     OPENCLU_ADMIN_PASSWORD=... python3 scripts/dev/provision/ow_calibration.py --host 192.0.2.10
#     python3 scripts/dev/provision/ow_calibration.py --host <ip> --file <data.json> --password <pass> [--force]
#
# Exit codes: 0 = done (written, or an existing file kept), 1 = connection or HTTP error, 2 = bad arguments or data
# file, 3 = the firmware has no correction route (older than 0.5.7) or the plugin did not take the switch in time.

import argparse
import base64
import json
import os
import sys
import time
import urllib.error
import urllib.request

ROUTE = "/api/plugins/onewire/calibration"
DEFAULT_FILE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "kc868-a8", "ow_calibration.json")
# The plugin takes a settings change or a save in its next loop (tens of ms); this bounds the wait for it.
WAIT_S = 10.0
POLL_S = 0.3
HTTP_TIMEOUT_S = 10


class Panel:
    """HTTP client of one panel with the admin Basic credentials."""

    def __init__(self, host, password):
        """Keeps the base URL and the Authorization header."""
        self.base = "http://" + host
        token = base64.b64encode(("admin:" + password).encode()).decode()
        self.auth = "Basic " + token

    def call(self, method, path, body=None):
        """Sends one request; returns (status, parsed JSON or None).  Raises OSError on a connection error."""
        data = None if body is None else json.dumps(body).encode()
        req = urllib.request.Request(self.base + path, data=data, method=method)
        req.add_header("Authorization", self.auth)
        if data is not None:
            req.add_header("Content-Type", "application/json")
        try:
            with urllib.request.urlopen(req, timeout=HTTP_TIMEOUT_S) as resp:
                return resp.status, json.loads(resp.read() or b"null")
        except urllib.error.HTTPError as e:
            try:
                return e.code, json.loads(e.read() or b"null")
            except ValueError:
                return e.code, None


def load_items(path):
    """Reads the "items" of the data file; raises ValueError with the reason when the file is not usable."""
    with open(path, encoding="utf-8") as f:
        doc = json.load(f)
    if doc.get("type") != "onewire-cal" or doc.get("schema") != 1 or not isinstance(doc.get("items"), list):
        raise ValueError("not a onewire-cal schema 1 file with an items list")
    for i, it in enumerate(doc["items"]):
        if not isinstance(it, dict) or not all(k in it for k in ("id", "a", "b", "enabled")):
            raise ValueError("items[%d]: needs id, a, b and enabled" % i)
    return doc["items"]


def wait_active(panel):
    """Polls the correction until the plugin applies the switch; returns the last reply, or None on a timeout."""
    deadline = time.monotonic() + WAIT_S
    while time.monotonic() < deadline:
        status, cal = panel.call("GET", ROUTE)
        if status == 200 and cal and cal.get("enabled") and cal.get("active") and not cal.get("pending"):
            return cal
        time.sleep(POLL_S)
    return None


def error_text(status, reply):
    """Panel error of a reply as one line ("400 współczynnik a ... (items[2].a)")."""
    if isinstance(reply, dict) and "error" in reply:
        field = " (%s)" % reply["field"] if reply.get("field") else ""
        return "%d %s%s" % (status, reply["error"], field)
    return "HTTP %d" % status


def provision(panel, items, force):
    """The steps of the header; returns the exit code."""
    status, cal = panel.call("GET", ROUTE)
    if status == 404:
        print("the firmware has no %s (needs 0.5.7 or later)" % ROUTE)
        return 3
    if status != 200:
        print("GET %s: %s" % (ROUTE, error_text(status, cal)))
        return 1
    if len(items) > cal.get("max", 0):
        print("the data file has %d entries, the board holds %d" % (len(items), cal.get("max", 0)))
        return 2
    status, reply = panel.call("POST", "/api/config", {"ow_calibration": True})
    if status != 200:
        print("POST /api/config: %s" % error_text(status, reply))
        return 1
    cal = wait_active(panel)
    if cal is None:
        print("the 1-Wire plugin did not take the switch within %.0f s" % WAIT_S)
        return 3
    if cal.get("file") != "missing" and not force:
        print("correction on; the panel already has a correction file (%s, %d entries) - kept (--force replaces it)"
              % (cal.get("file"), cal.get("count", 0)))
        return 0
    status, reply = panel.call("PUT", ROUTE, {"items": items})
    if status != 200:
        print("PUT %s: %s" % (ROUTE, error_text(status, reply)))
        return 1
    cal = wait_active(panel)
    if cal is None or cal.get("count") != len(items):
        print("written, but the plugin shows %s entries" % (cal.get("count") if cal else "no"))
        return 1
    print("correction on; %d entries written, %d applied" % (cal["count"], cal.get("applied", 0)))
    return 0


def main(argv):
    """Parses the options and runs provision(); returns the exit code."""
    p = argparse.ArgumentParser(description="One-time 1-Wire thermometer correction of a panel")
    p.add_argument("--host", required=True, help="panel IP address or host name")
    p.add_argument("--file", default=DEFAULT_FILE, help="data file (default: the KC868-A8 file)")
    p.add_argument("--password", default=os.environ.get("OPENCLU_ADMIN_PASSWORD"),
                   help="admin password (default OPENCLU_ADMIN_PASSWORD)")
    p.add_argument("--force", action="store_true", help="write the table even when the panel has one")
    a = p.parse_args(argv)
    if not a.password and os.environ.get("PANEL_ADMIN_PASSWORD"):
        # Renamed in 0.12.0 (Z-934); the old name alone would look like a missing password.
        print("PANEL_ADMIN_PASSWORD was renamed to OPENCLU_ADMIN_PASSWORD")
        return 2
    if not a.password:
        print("no admin password (--password or OPENCLU_ADMIN_PASSWORD)")
        return 2
    try:
        items = load_items(a.file)
    except (OSError, ValueError) as e:
        print("%s: %s" % (a.file, e))
        return 2
    try:
        return provision(Panel(a.host, a.password), items, a.force)
    except OSError as e:
        print("%s: %s" % (a.host, e))
        return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
