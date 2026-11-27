#!/usr/bin/env python3
# openClu's routes of the preview server (platform/scripts/web/web_preview.py, docs/testy.md "Podgląd strony WWW"):
# what this product's page asks for beyond the shared routes.  Read through project_config.preview_product().  GET
# /api/screen answers with a test pattern in the format of the firmware (16-byte header and run-length packed RGB565
# pixels, docs/api.md); a scenario whose status has no working display gets the firmware's error instead.
#
# Test control (not part of the panel API): POST /__mock/state with a JSON object changes the state the mock reports:
# {"frame": +1} moves the frame counter of /api/status and /api/screen on, {"power": "screen_off"} or {"power":
# "active"} sets the screen state, {"rate": <bytes/s>} sends /api/screen no faster than that (a slow Wi-Fi link; 0 =
# full speed).
#
# Every route function takes the request handler `h` of web_preview.Handler and returns True when it answered.

import json
import struct
import urllib.parse

# GET route -> fixture file name.  A route missing here answers 404 like the firmware.  The MQTT
# configuration is the same route with ?id=mqtt (QUERY_FIXTURES).
# Names of the two fields of GET /api/auth, as the shared login (platform web/auth.cpp) sends them (docs/api.md).
AUTH_FIELDS = ("passwordSet", "loggedIn")
GET_FIXTURES = {
    "/api/config": "config.json",
    "/api/clu/devices": "clu_devices.json",
    "/api/clu/ports": "clu_ports.json",
    "/api/plugins": "plugins.json",
    "/api/plugins/config": "plugins_config.json",
    "/api/plugins/state": "plugins_state.json",
    "/api/plugins/onewire/sensors": "plugins_onewire_sensors.json",
    "/api/plugins/onewire/calibration": "plugins_onewire_calibration.json",
    "/api/board/pins": "board_pins.json",
    "/api/wifi/scan": "wifi_scan.json",
    "/health/ready": "health_ready.json",
    "/api/faults/catalog": "faults_catalog.json",
    "/api/notify": "notify.json",
    "/api/notify/catalog": "notify_catalog.json",
}

# GET route with an "id" query -> fixture file name (checked before GET_FIXTURES).
QUERY_FIXTURES = {
    ("/api/plugins/config", "mqtt"): "plugins_config_mqtt.json",
}

# POST routes that need no login, like the firmware: the mock's own control and the Wi-Fi scan.
POST_OPEN = ("/__mock/state", "/api/wifi/scan")

# Screen image: the panel's LCD size and the header of lib/ui/screen_capture (magic, version, RGB565,
# encoding 1 = run-length code).
SCREEN_W = 800
SCREEN_H = 480
SCREEN_MAGIC = b"PSCR"
SCREEN_HEADER_VERSION = 1
SCREEN_FORMAT_RGB565 = 1
SCREEN_ENCODING_RLE = 1
# Rows packed per call, as the firmware does (cfg::kScreenEncodeLines): runs never cross a call.
SCREEN_PACK_LINES = 8
# Boot id part of the mock's ETag (the firmware uses a random one per run).
MOCK_BOOT_ID = 0x0000CAFE


# Packs an 8-bit RGB colour into an RGB565 word.
def rgb565(r, g, b):
    return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)


# Packs RGB565 words `px` with the run-length code of lib/ui/screen_capture.h (same greedy choice as
# rle_encode: every run of 2 or more equal pixels is a run token, the rest literal tokens of at most
# 128 pixels).  Returns bytes.
def rle_pack(px):
    out = bytearray()
    n = len(px)

    # Literal tokens for px[a:b].
    def literals(a, b):
        while a < b:
            k = min(128, b - a)
            out.append(k - 1)
            out.extend(struct.pack("<%dH" % k, *px[a:a + k]))
            a += k

    lit = 0
    i = 0
    while i < n:
        run = 1
        while i + run < n and run < 16449 and px[i + run] == px[i]:
            run += 1
        if run < 2:
            i += 1
            continue
        literals(lit, i)
        if run <= 65:
            out.append(0x80 | (run - 2))
        else:
            out.append(0xC0 | ((run - 66) >> 8))
            out.append((run - 66) & 0xFF)
        out.extend(struct.pack("<H", px[i]))
        i += run
        lit = i
    literals(lit, n)
    return bytes(out)


# Builds the test pattern of frame `seq` as header + pixels: colour bars on top, a grey ramp, a
# chequered field and a white marker whose position follows the frame number (so a new frame looks
# different), packed in 8-row calls like the firmware.  Returns bytes.
def screen_pattern(seq):
    bars = [(235, 235, 235), (235, 235, 16), (16, 235, 235), (16, 235, 16),
            (235, 16, 235), (235, 16, 16), (16, 16, 235), (16, 16, 16)]
    bar_row = []
    for x in range(SCREEN_W):
        bar_row.append(rgb565(*bars[x * len(bars) // SCREEN_W]))
    ramp_row = [rgb565(v, v, v) for v in (x * 255 // (SCREEN_W - 1) for x in range(SCREEN_W))]
    dark, light = rgb565(30, 34, 40), rgb565(52, 58, 66)
    check_rows = [[light if ((x // 40) + (y // 40)) % 2 else dark for x in range(SCREEN_W)] for y in range(80)]
    marker_x = (seq * 37) % (SCREEN_W - 80)
    white = rgb565(255, 255, 255)
    rows = []
    packed = []
    for y in range(SCREEN_H):
        if y < 200:
            row = bar_row
        elif y < 240:
            row = ramp_row
        else:
            row = check_rows[(y - 240) % 80]
            if 320 <= y < 400:
                row = row[:marker_x] + [white] * 80 + row[marker_x + 80:]
        rows.extend(row)
        if len(rows) == SCREEN_W * SCREEN_PACK_LINES or y == SCREEN_H - 1:
            packed.append(rle_pack(rows))
            rows = []
    header = SCREEN_MAGIC + struct.pack("<BBHHBBI", SCREEN_HEADER_VERSION, SCREEN_FORMAT_RGB565,
                                        SCREEN_W, SCREEN_H, SCREEN_ENCODING_RLE, 0, seq)
    return header + b"".join(packed)


# Extra state of the mock server `server` (frame counter step, screen state and speed, status calls).
def init_state(server):
    server.frame_step = 0
    server.power_state = None
    server.screen_rate = 0
    server.status_calls = 0


# /api/status of the scenario with the test changes applied (frame counter, screen state); an RS485 bus whose last
# error is a timeout gets one more timeout per status, like a device that stopped answering.  Under the state lock.
def adjust_status(server, data):
    server.status_calls += 1
    for bus in data.get("rs485") or []:
        if bus.get("last_error") == "timeout":
            bus["timeouts"] += server.status_calls - 1
            bus["tx_frames"] += server.status_calls - 1
    display = data.get("display")
    if display and "frame" in display:
        display["frame"] += server.frame_step
    if server.power_state is not None:
        data.setdefault("power", {})["state"] = server.power_state


# GET routes of openClu beyond the fixture tables.
def get_route(h, path, query):
    if path == "/api/screen":
        get_screen(h)
        return True
    if path == "/api/plugins/onewire/check":
        get_onewire_check(h, query.get("id", [""])[0])
        return True
    plugin_id = query.get("id", [""])[0]
    if path == "/api/board/i2c":
        get_i2c(h, query.get("bus", ["board"])[0])
        return True
    if path == "/api/plugins/config" and plugin_id not in ("", "esp32", "mqtt"):
        # An expander's configuration (docs/api.md, 0.2.43): plugins_config_<id>.json of the scenario.
        data = h.fixture("plugins_config_%s.json" % plugin_id)
        if data is None:
            h.reply_error(404, "nie ma takiej wtyczki")
        else:
            h.reply_json(200, data)
        return True
    if (path, plugin_id) in QUERY_FIXTURES:
        data = h.fixture(QUERY_FIXTURES[(path, plugin_id)])
        if data is None:
            h.reply_error(404, "nie ma takiej wtyczki")
        else:
            h.reply_json(200, data)
        return True
    return False


# GET /api/board/i2c[?bus=<id>]: the board bus from board_i2c.json, an own bus from board_i2c_<id>.json; an
# unknown bus answers the firmware's 404 (docs/api.md).
def get_i2c(h, bus):
    name = "board_i2c.json" if bus in ("", "board") else "board_i2c_%s.json" % bus
    data = h.fixture(name)
    if data is None:
        return h.reply_error(404, "nie ma takiej magistrali I2C", "bus")
    return h.reply_json(200, data)

# Mock of GET /api/plugins/onewire/check: digits are an SN (the firmware also checks a ROM's CRC and the
# panel SN); anything else answers the firmware's 400 text.
def get_onewire_check(h, text):
    text = text.strip()
    if text.isdigit() and 0 < int(text) <= 0xFFFFFFFF:
        return h.reply_json(200, {"ok": True, "kind": "sn", "sn": int(text), "name": "1W " + str(int(text))})
    return h.reply_error(400, "to nie jest ROM (16 znaków szesnastkowych) ani numer seryjny (same cyfry)", "id")


# GET /api/screen like the firmware: 404 without a screen, 503 with a failed one, 304 when
# If-None-Match names the current frame, otherwise the test pattern of the current frame.
def get_screen(h):
    display = h.server.status().get("display", {})
    state = display.get("state", "none")
    if state == "none":
        return h.reply_error(404, "openClu nie ma ekranu")
    if state != "ok":
        return h.reply_error(503, "ekran nie działa")
    seq = display.get("frame", 0)
    etag = '"%08x-%d"' % (MOCK_BOOT_ID, seq)
    headers = {"ETag": etag, "Cache-Control": "no-cache"}
    tags = [t.strip() for t in (h.headers.get("If-None-Match") or "").split(",")]
    if etag in tags or "*" in tags:
        return h.reply(304, b"", "application/octet-stream", headers)
    with h.server.state_lock:
        rate = h.server.screen_rate
    h.reply(200, screen_pattern(seq), "application/octet-stream", headers, rate)


# POST routes of openClu (after the login check, except POST_OPEN).
def post_route(h, path, body):
    if path == "/__mock/state":
        post_mock_state(h, body)
    elif path == "/api/config":
        post_config(h, body)
    elif path == "/api/power":
        h.reply_json(200, {"result": "accepted"})
    elif path in ("/api/config/reset", "/api/clu/restart", "/api/clu/forget"):
        h.reply_json(200, {"ok": True})
    elif path == "/api/selftest":
        h.reply_json(200, h.fixture("selftest.json"))
    elif path == "/api/plugins/mqtt/listen":
        # The listen session of the MQTT field picker: accepted, nothing stored (the fixture shows a session).
        h.reply_json(200, {"ok": True})
    elif path == "/api/wifi/scan":
        h.reply_json(200, h.fixture("wifi_scan.json"))
    elif path == "/api/board/i2c/scan":
        bus = urllib.parse.parse_qs(urllib.parse.urlsplit(h.path).query).get("bus", ["board"])[0]
        name = "board_i2c.json" if bus in ("", "board") else "board_i2c_%s.json" % bus
        i2c = h.fixture(name)
        if i2c is None:
            h.reply_error(404, "nie ma takiej magistrali I2C", "bus")
        else:
            h.reply_json(200, {"queued": True, "seq": i2c.get("seq", 0)})
    else:
        return False
    return True


# POST /api/config like the firmware (docs/api.md): net_uplink / ap_mode are checked against the scenario's
# board.net lists (400 „niedostępne na tej płytce” with `field`); a valid change answers the network bit (1)
# with network_restart, the firmware then restarts (restart: net_uplink).  Nothing is stored.
def post_config(h, raw):
    try:
        body = json.loads(raw or b"{}")
    except ValueError:
        return h.reply_error(400, "błędny JSON")
    net = (h.server.status().get("board") or {}).get("net") or {}
    for field, allowed in (("net_uplink", "uplinks"), ("ap_mode", "ap_modes")):
        if field in body and body[field] not in net.get(allowed, []):
            return h.reply_error(400, "niedostępne na tej płytce", field)
    network = any(k in body for k in ("hostname", "wifi_ssid", "wifi_pass", "net_uplink", "ap_mode"))
    out = {"ok": True, "changed": 1 if network else 0, "network_restart": network}
    if "plugins" in body:
        out.update({"plugins_changed": False, "restart_required": False})
    return h.reply_json(200, out)

# POST /__mock/state: {"frame": <step>} moves the frame counter, {"power": <state>} sets the
# screen state, {"rate": <bytes/s>} limits the speed of /api/screen; answers the new display and
# power sections.
def post_mock_state(h, body):
    try:
        change = json.loads(body or b"{}")
    except ValueError:
        return h.reply_error(400, "niepoprawny JSON")
    with h.server.state_lock:
        if "frame" in change:
            h.server.frame_step += int(change["frame"])
        if "power" in change:
            h.server.power_state = str(change["power"])
        if "rate" in change:
            h.server.screen_rate = max(0, int(change["rate"]))
    st = h.server.status()
    h.reply_json(200, {"display": st.get("display"), "power": st.get("power")})


# PUT routes of openClu: module list, plugin configuration (ESP32 and expanders), the MQTT CA, board functions and
# buses; nothing is stored.
def put_route(h, path, body):
    if path == "/api/clu/devices":
        put_devices(h, body)
    elif path == "/api/plugins/config":
        # An expander answers with the board revision like the firmware (docs/api.md, 0.2.43).
        h.reply_json(200, {"ok": True, "changed": False, "rev": 1})
    elif path == "/api/plugins/mqtt/ca":
        h.reply_json(200, {"ok": True, "ca_present": len(body) > 0})
    elif path == "/api/board/pins":
        h.reply_json(200, {"ok": True, "restart_required": False})
    elif path == "/api/board/buses":
        put_buses(h, body)
    elif path == "/api/plugins/onewire/calibration":
        # Nothing is stored; the answer of the firmware with the number of entries sent.
        try:
            items = json.loads(body or b"{}").get("items", [])
        except ValueError:
            h.reply_error(400, "niepoprawny JSON")
            return True
        h.reply_json(200, {"ok": True, "count": len(items), "enabled": True})
    else:
        return False
    return True


# PUT /api/clu/devices like the firmware's rev check (docs/api.md): 409 for a rev other than the fixture's;
# nothing is stored.
def put_devices(h, raw):
    current = h.fixture("clu_devices.json") or {}
    try:
        body = json.loads(raw or b"{}")
    except ValueError:
        return h.reply_error(400, "błędny JSON")
    if "rev" in body and body["rev"] != current.get("rev"):
        return h.reply_error(409, "Lista modułów zmieniła się – odśwież", "rev")
    return h.reply_json(200, {"ok": True})

# PUT /api/board/buses against the scenario's pin table, with the firmware's answers (docs/api.md): 409 for an
# old rev or a pin an ESP32 channel owns, 400 with `field` for a pin without the 1-Wire capability or a wrong
# RS485 entry; nothing is stored, a valid body answers changed with the next rev.
def put_buses(h, raw):
    pins = h.fixture("board_pins.json") or {}
    try:
        body = json.loads(raw or b"{}")
    except ValueError:
        return h.reply_error(400, "błędny JSON")
    if "rev" in body and body["rev"] != pins.get("rev"):
        return h.reply_error(409, "Konfiguracja płytki zmieniła się – odśwież", "rev")
    by_gpio = {p["gpio"]: p for p in pins.get("pins", [])}
    for i, bus in enumerate(body.get("onewire", [])):
        gpio = bus.get("gpio")
        pin = by_gpio.get(gpio)
        if gpio is None or not bus.get("enabled"):
            continue
        if pin is None or not pin["caps"] & 8:
            return h.reply_error(400, "błędny numer GPIO", "onewire[%d].gpio" % i)
        if (pin.get("owner") or {}).get("plugin") == "esp32":
            return h.reply_error(409, "GPIO%d jest kanałem wtyczki ESP32 – najpierw ustaw ten kanał na "
                                    "„wyłączony”" % gpio, "onewire[%d].gpio" % i)
    for i, bus in enumerate(body.get("rs485", [])):
        bad = rs485_error(bus, body.get("rs485", [])[:i])
        if bad:
            return h.reply_error(400, bad[1], "rs485[%d].%s" % (i, bad[0]))
    return h.reply_json(200, {"ok": True, "changed": True, "rev": pins.get("rev", 1) + 1})


# First rule an RS485 entry of a PUT body breaks, as (field, text of docs/api.md), or None; `before` are the entries
# ahead of it in the list (a UART unit is used once).
def rs485_error(bus, before):
    if not 1 <= len(str(bus.get("name", "")).strip()) <= 32:
        return "name", "nazwa: 1–32 znaki"
    if not 1200 <= int(bus.get("baud") or 0) <= 115200:
        return "baud", "prędkość: 1200–115200 b/s"
    if bus.get("parity") not in ("none", "odd", "even"):
        return "parity", "nieznana parzystość"
    if bus.get("stop") not in (1, 1.5, 2):
        return "stop", "nieznana liczba bitów stopu"
    if bus.get("uart") != "board" and bus.get("tx") is not None and bus.get("tx") == bus.get("rx"):
        return "rx", "TX i RX muszą być różnymi pinami"
    other = next((b for b in before if b.get("uart") == bus.get("uart")), None)
    if other:
        return "uart", "UART%s jest już używany: RS485 %s" % (bus.get("uart"), other.get("id"))
    return None
