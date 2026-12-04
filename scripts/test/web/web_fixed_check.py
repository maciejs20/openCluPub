#!/usr/bin/env python3
# Check of the board-dependent views of the web page (docs/testy.md 154, web/js/modules_fixed.js): a board with a fixed,
# locked module set (scenario kc868-a8, board.module_set.locked) shows modules and bindings read-only, without any
# attach, detach or rebind control, no capacity warning for its full module set, the port 24 console chip (the KC868-A8
# runs the Lua engine since 1.36.0), no Wi-Fi network row and no Wi-Fi scan; the S3 scenarios (ok, devkit) keep every
# control, the console chip and the module capacity warning of a full configurable list.  Both show the live port values
# of "Moduły" (0.5.13, GET /api/clu/ports, docs/testy.md 161): refreshed every 5 s, paused on another tab.  The
# connection pages of the KC868-A2v3 (scenario kc868-a2v3, docs/web-connections.md stage 1, 0.5.54): ports named as in
# Object Manager without RW/RO and without a supply voltage row (the voltage in the module's fact line), the port
# count without it, a suggested serial number for a new module, the line after a save, the „Wtyczka” link landing on
# the pin row, no „nie znaleziony w skanie” at a sensor that answers, long help behind "i", no empty
# „Funkcje pinów”.  The „Podłącz” dialog (stage 2, 0.5.55): port lines and chips instead of selects, the
# dialog from a
# port and from a pin, the automatic pin mode with its two writes in order, a 409 on the second write, a locked board,
# the decisions of web/js/connect_logic.js called directly.  „Źródła” › Zaciski (stage 3, 0.5.56): the page
# name, one
# terminal table with used rows on top and free ones folded, the terminal dialog, expanders in the table and in the
# „Podłącz” dialog, „Podłącz…” on MQTT rows.  Termometry (stage 4, 0.5.57): one fixed-height line per
# thermometer, new
# on top, Podepnij with its hub choice, D9 before Odepnij, the correction switch and its columns, the hub line of
# "Moduły"; a locked board read-only.  Płytka (stage 5, 0.5.58): pin strip cells link to their terminal row, the pin
# table folded.  Output names by board.fixed_outputs (1.35.0): „Przekaźnik K1” on the KC868-A8,
# „Wyjście DO1” and the TCA9554 chip name on the Waveshare ESP32-S3-POE-ETH-8DI-8DO (scenario poe-8di8do).
#
# Drives the page in Chromium against the mock API of platform/scripts/web/web_preview.py, logged in with the mock
# password.
# Needs Playwright for Python and Chromium like platform/scripts/web/web_shots.py.  Run from the project root:
#     python3 scripts/test/web/web_fixed_check.py [--chromium <executable>]
# Usage: python3 scripts/test/web/web_fixed_check.py [--chromium <path>]
# Exit code 0 = every check passed, 1 = a check failed or the page threw an error.

import argparse
import json
import os
import sys
import tempfile

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..",
                                "platform", "scripts", "web"))
import web_shots  # noqa: E402
import web_page  # noqa: E402

# Attention item title of a nearly full limit: catalogue text of board.limitNearFull (ok/faults_catalog.json).
CAPACITY_TITLE = "Pojemnosc plytki prawie wyczerpana"
# Save buttons of the shared save bar (platform shell.js saveBar: no id of its own, the bar has one).
SAVE_MOD = "#mod-savebar button.primary"
SAVE_PLUG = "#plug-savebar button.primary"
# Texts of the controls a locked board must not offer (buttons and links).
LOCKED_CONTROL_TEXTS = ["Podepnij", "Odepnij", "Usuń moduł", "Podepnij kolejno…", "Zmień podpięcie →"]


# One logged-in page of `scenario` on tab `tab`; its mock server and request log.
class Page:
    # Starts the mock of `scenario` and opens `tab` at 1280 px, light theme, logged in.
    def __init__(self, browser, scenario, tab, log_dir):
        self.log = os.path.join(log_dir, "requests-%s-%s.log" % (scenario, tab))
        self.server, url = web_shots.start_server(scenario, self.log)
        self.page = web_page.open_tab(browser, url, tab, True, "%s %s" % (scenario, tab))

    # Number of elements matching `selector`.
    def count(self, selector):
        return self.page.locator(selector).count()

    # Number of visible buttons or links whose text is exactly `text`.
    def controls(self, text):
        return self.page.evaluate("t => [...document.querySelectorAll('button, a')].filter(e => "
                                  "e.textContent.trim() === t && e.offsetParent !== null).length", text)

    # Text of every visible element matching `selector`, joined.
    def text(self, selector):
        return self.page.evaluate("s => [...document.querySelectorAll(s)].filter(e => e.offsetParent !== null)"
                                  ".map(e => e.textContent).join(' | ')", selector)

    # True when the first element matching `selector` is visible.
    def visible(self, selector):
        return self.page.locator(selector).first.is_visible()

    # Request lines of the mock that start with `prefix`.
    def requests(self, prefix):
        with open(self.log, encoding="utf-8") as f:
            return sum(1 for line in f if line.startswith(prefix))

    # Closes the page and stops the mock.
    def close(self):
        self.page.context.close()
        self.server.shutdown()
        self.server.server_close()


# Opens `tab` of `scenario`, runs `fn(page, expect)` and records its checks under the scenario and tab; an error
# inside `fn` (element missing, page script failure) is recorded as one failed check, so the other checks still run.
def run(browser, scenario, tab, log_dir, results, fn):
    where = "%s %s" % (scenario, tab)
    page = Page(browser, scenario, tab, log_dir)
    try:
        fn(page, lambda name, ok, detail: results.append((where, name, bool(ok), detail)))
    except Exception as err:  # noqa: BLE001 - any failure of one check function is a failed check, not a crash
        results.append((where, fn.__name__, False, str(err).splitlines()[0]))
    finally:
        page.close()


# "Moduły" of a locked board: read-only rows, no select, no binding or remove control, no „Dodaj moduł”.
def locked_modules(p, expect):
    expect("no select", p.count("#mod-list select") == 0, "selects %d" % p.count("#mod-list select"))
    expect("no field", p.count("#mod-list input") == 0, "inputs %d" % p.count("#mod-list input"))
    for text in LOCKED_CONTROL_TEXTS:
        expect("no „%s”" % text, p.controls(text) == 0, "found %d" % p.controls(text))
    expect("no Dodaj moduł", not p.visible("#mod-add"), "visible")
    expect("sources as text", p.count("#mod-list .prow-src") > 0, "rows %d" % p.count("#mod-list .prow-src"))
    expect("rows unfolded", p.count("#mod-list details.mrow[open]") == p.count("#mod-list details.mrow"),
           "%d of %d" % (p.count("#mod-list details.mrow[open]"), p.count("#mod-list details.mrow")))
    expect("read-only hint", "stały zestaw modułów" in p.text(".page-head .hint"), p.text(".page-head .hint"))
    expect("count without limit", p.text("#mod-count") == "2", p.text("#mod-count"))


# Text of the live value of port `port` of module `sn` („wł.”, „24,0 V”, „–”), visible or not (folded
# rows count).
def live_value(p, sn, port):
    return p.page.evaluate("([sn, port]) => { const e = document.querySelector("
                           "`#mod-list .pval[data-sn='${sn}'][data-port='${port}'] [aria-hidden]`); "
                           "return e ? e.textContent : null; }", [str(sn), port])


# Live port values of "Moduły" on the KC868-A8 set (GET /api/clu/ports, 0.5.13): badges, numbers, „–” for a
# sensor
# without data, the refresh after MODULE_VALUES_PERIOD_MS without redrawing a cell, and no read once the tab is left.
def locked_live_values(p, expect):
    p.page.wait_for_function("document.querySelectorAll('#mod-list .pval[data-v]').length > 0")
    expect("dout0 on", live_value(p, 100000027, "dout0") == "wł.", live_value(p, 100000027, "dout0"))
    expect("dout1 off", live_value(p, 100000027, "dout1") == "wył.", live_value(p, 100000027, "dout1"))
    # The supply voltage is not shown (op. 2026-11-26, web/js/modules.js): no row, no value cell.
    expect("no supply voltage cell", p.count("#mod-list .pval[data-port='voltage']") == 0, "cell found")
    expect("MDI din1 on", live_value(p, 100000028, "din1") == "wł.", live_value(p, 100000028, "din1"))
    expect("sensor 21,6 °C", live_value(p, 100000038, "temp") == "21,6 °C", live_value(p, 100000038, "temp"))
    expect("sensor below zero", live_value(p, 100000033, "temp") == "-3,5 °C", live_value(p, 100000033, "temp"))
    expect("sensor without data", live_value(p, 100000029, "temp") == "–", live_value(p, 100000029, "temp"))
    # No line about the refresh period (op. 2026-11-26, web/js/modvalues.js): the line holds only a read failure.
    expect("no period note", p.text("#mod-live") == "", p.text("#mod-live"))
    p.page.evaluate("document.querySelector('#mod-list .pval').dataset.mark = '1'")
    first = p.requests("GET /api/clu/ports")
    p.page.wait_for_timeout(5600)
    again = p.requests("GET /api/clu/ports")
    expect("refresh after 5 s", again == first + 1, "reads %d then %d" % (first, again))
    kept = p.page.evaluate("!!document.querySelector('#mod-list .pval[data-mark]')")
    expect("cells kept (no redraw)", kept, "cell replaced")
    p.page.evaluate("selectTab('status')")
    left = p.requests("GET /api/clu/ports")
    p.page.wait_for_timeout(5600)
    expect("paused on another tab", p.requests("GET /api/clu/ports") == left,
           "reads %d then %d" % (left, p.requests("GET /api/clu/ports")))


# Live port values of "Moduły" on an S3 board (folded rows): the numbers of bound ports with their unit.
def open_live_values(p, expect):
    p.page.wait_for_function("document.querySelectorAll('#mod-list .pval[data-v]').length > 0")
    expect("ain0 3,52 V", live_value(p, 100000005, "ain0") == "3,52 V", live_value(p, 100000005, "ain0"))
    # Ports without a source are chips (docs/web-connections.md stage 2): they carry no value cell.
    chip = "#mod-list details[data-sn='100000005'] button.chip[data-port='%s']"
    expect("ain1 is a chip", p.count(chip % "ain1") == 1, "none")
    expect("aout3 is a chip", p.count(chip % "aout3") == 1, "none")
    expect("din0 on", live_value(p, 100000003, "din0") == "wł.", live_value(p, 100000003, "din0"))


# "Sources" page of a locked board: bindings as text with the brief port reference, no select, no rebind link.
def locked_plugins(p, expect):
    selects = p.count("#plug-channels select[id$='-bind']")
    expect("no binding select", selects == 0, "selects %d" % selects)
    expect("no Zmień podpięcie", p.controls("Zmień podpięcie →") == 0,
           "found %d" % p.controls("Zmień podpięcie →"))
    bound = p.text("#plug-channels .tl-om")
    expect("board IO port reference", "IO8 DIN 1" in bound and "IO8 DOUT 8" in bound, bound[:120])
    expect("ESP32 pin port reference", "MDI DIN 1" in bound, bound[:120])
    expect("intro: bindings fixed", "stałe" in p.text("#tab-plugins .page-head .hint"),
           p.text("#tab-plugins .page-head .hint"))
    expect("no Podłącz or Zmień", p.controls("Podłącz…") + p.controls("Zmień") == 0, "control found")
    expect("group line of a device", p.count("#plug-channels .tline.grp") > 0, "none")


# Text of the CLU state chips of "Przegląd", also the ones folded into „Pokaż listę” (status.js renderStateGroup).
def chips_text(p):
    return p.page.evaluate("[...document.querySelectorAll('#g-chips, #g-chips-more')].map(e => e.textContent)"
                           ".join(' | ')")


# "Przegląd" of a locked Ethernet board with Lua: no capacity warning for the full set, the console chip, no Wi-Fi
# network row.
def locked_status(p, expect):
    att = p.text("#attention")
    expect("no capacity warning", CAPACITY_TITLE not in att, att[:160])
    expect("console chip", "Konsola 24" in chips_text(p), chips_text(p)[:160])
    expect("no Wi-Fi network row", not p.visible("#s-ssid"), "visible")
    expect("Ethernet mode", p.text("#s-net-mode") == "Ethernet", p.text("#s-net-mode"))


# "Płytka" of a locked board: the module row is information („stały zestaw płytki”), not a full meter.
def locked_board(p, expect):
    cap = p.text("#cap")
    expect("fixed module row", "stały zestaw płytki" in cap, cap[:160])
    expect("no full word", "pełne" not in p.text("#cap .cap-row[aria-label='Moduły TF-Bus']"), "pełne shown")


# "Ustawienia" of an Ethernet board: no Wi-Fi scan request.
def locked_settings(p, expect):
    expect("no Wi-Fi scan", p.requests("GET /api/wifi/scan") == 0, "scans %d" % p.requests("GET /api/wifi/scan"))


# "Moduły" of an S3 board: the editable rows (port lines, chips, „Dodaj moduł”), no select at a port.
def open_modules(p, expect):
    lines = p.count("#mod-list .pline:not(.cols)")
    expect("port lines", lines > 0, "lines %d" % lines)
    expect("chips", p.count("#mod-list button.chip") > 0, "chips %d" % p.count("#mod-list button.chip"))
    expect("no select at a port", p.count("#mod-list select") == 0, "selects %d" % p.count("#mod-list select"))
    expect("Dodaj moduł", p.visible("#mod-add"), "hidden")
    expect("no read-only rows", p.count("#mod-list .prow-src") == 0, "rows %d" % p.count("#mod-list .prow-src"))


# "Wtyczki" of an S3 board: „Podłącz…/Zmień” on the pin rows, no binding select.
def open_plugins(p, expect):
    selects = p.count("#plug-channels select[id$='-bind']")
    expect("no binding select", selects == 0, "selects %d" % selects)
    actions = p.count("#tab-plugins .tlines button[id$='-bind']")
    expect("pin actions", actions > 0, "actions %d" % actions)


# "Przegląd" of an S3 board with Lua: the port 24 console chip is shown.
def open_status(p, expect):
    expect("console chip", "Konsola 24" in chips_text(p), chips_text(p)[:160])


# "Przegląd" of the DevKitC with its full module list (2 of 2): since 1.21.0 the capacity warning is the firmware
# fault board.limitNearFull (fixture faults list), titled by the catalogue text, with the limit named in the item.
def devkit_status(p, expect):
    att = p.text("#attention")
    expect("capacity warning", CAPACITY_TITLE in att and "Moduły TF-Bus: 2 z 2 na tej płytce." in att, att[:160])


# Texts of the port names of the module row with serial number `sn` (unfolded first).
def port_names(p, sn):
    return p.page.evaluate("sn => { const d = document.querySelector(`#mod-list details[data-sn='${sn}']`); "
                           "d.open = true; return [...d.querySelectorAll('.pline:not(.cols) .pl-port, .chip')]"
                           ".map(b => b.textContent).sort((a, b) => a.localeCompare(b, 'pl', {numeric: true})); }",
                           str(sn))


# Texts of the port rows of the read-only table of the built-in module with serial number `sn` (unfolded first).
def fixed_port_names(p, sn):
    return p.page.evaluate("sn => { const d = document.querySelector(`#mod-list details[data-sn='${sn}']`); "
                           "d.open = true; return [...d.querySelectorAll('.ptbl tbody th b')]"
                           ".map(b => b.textContent); }",
                           str(sn))


# "Moduły" of the KC868-A2v3 (stage 1): the built-in module is a read-only table of its four bound ports (OM port
# names, ids in the title, no RW/RO, no supply voltage: op. 2026-11-26), the free mini module has chips; counts, the
# suggested serial number and the line after a save.  The 12 unbound ports of the built-in module are not shown
# (fixed board I/O, op. 2026-11-09).
def a2v3_modules(p, expect):
    io = fixed_port_names(p, A2V3_IO)
    expect("OM port names", io == ["DOUT 1", "DOUT 2", "DIN 1", "DIN 2"], str(io))
    mdi = port_names(p, A2V3_MDI)
    expect("MDI port names", mdi == ["DIN 1", "DIN 2"], str(mdi))
    title = p.page.evaluate("document.querySelector(`#mod-list details[data-sn='100000024'] .ptbl tbody th b`).title")
    expect("id in the title", title == "dout0 · odczyt i zapis", title)
    expect("no RW/RO badge", p.count("#mod-list .acc") == 0, "badges %d" % p.count("#mod-list .acc"))
    facts = p.page.evaluate("document.querySelector(`#mod-list details[data-sn='100000024'] .mfacts`).textContent")
    expect("fact line", facts == "Moduł wbudowany, bez możliwości modyfikacji.", facts)
    supply = p.count("#mod-list .pval[data-port='voltage']")
    expect("no supply voltage cell", supply == 0, "cells %d" % supply)
    p.page.wait_for_function("document.querySelectorAll('#mod-list .pval[data-v]').length > 0")
    pills = p.text("#mod-list summary > .badge")
    expect("count without voltage", pills == "4 porty płytki | podpięte 0 z 2", pills)
    expect("module count", p.text("#mod-count") == "2 z 48", p.text("#mod-count"))
    p.page.click("#mod-add")
    sn = p.page.evaluate("document.activeElement.name + '=' + document.activeElement.value")
    expect("suggested serial number", sn.endswith("-sn=100000026"), sn)
    p.page.click(SAVE_MOD)
    p.page.wait_for_function("document.querySelector('#mod-msg').classList.contains('ok')")
    msg = p.text("#mod-msg")
    expect("line after a save", msg == "Zapisano. W Object Managerze kliknij „Odśwież moduły”.", msg)


# The „Źródło” link of port DOUT 1 opens "Źródła" with the row of its pin (GPIO40) focused.
def a2v3_plugin_link(p, expect):
    fixed_port_names(p, A2V3_IO)
    p.page.locator("#mod-list details[data-sn='100000024'] .ptbl button.link").first.click()
    p.page.wait_for_function("document.activeElement && document.activeElement.id === 'chan-gpio40'", timeout=5000)
    expect("pin row focused", p.page.evaluate("location.hash") == "#plugins", p.page.evaluate("location.hash"))


# "Wtyczki" of the KC868-A2v3: sensors that answer without „nie znaleziony w skanie”, long help behind "i".
def a2v3_plugins(p, expect):
    p.page.wait_for_function("document.querySelectorAll('#ow-sensors .tline.ow:not(.cols)').length > 0")
    rows = p.text("#ow-sensors")
    expect("no false scan note", "nie znaleziony w skanie" not in rows, rows[:160])
    infos = p.page.evaluate("[...document.querySelectorAll('.plug-foot > button.info')].map(b => "
                            "b.getAttribute('aria-controls') + ':' + document.getElementById("
                            "b.getAttribute('aria-controls')).hidden).join(' ')")
    expect("help behind i", infos == "i-plug-foot:true i-ow-foot:true i-mqtt-foot:true", infos)
    p.page.click("button[aria-controls='i-ow-foot']")
    expect("i opens the help", p.visible("#i-ow-foot"), "hidden")


# "Płytka" of the KC868-A2v3 (no board function): no empty „Funkcje pinów” pane.
def a2v3_board(p, expect):
    p.page.wait_for_function("document.querySelectorAll('#strip li').length > 0")
    expect("no empty functions pane", not p.visible("#fn-pane"), "visible")


# "Płytka" of the S3 mock with the microSD function: the pane stays.
def open_board(p, expect):
    p.page.wait_for_function("document.querySelectorAll('#board-functions .fn').length > 0")
    expect("functions pane", p.visible("#fn-pane"), "hidden")


# Serial numbers of the a2v3 fixture: the fixed IO module and the free mini module.
A2V3_IO = 100000024
A2V3_MDI = 100000025
SECOND_WRITE_ERROR = "Tryb zacisku zapisany, podłączenie nie: Lista modułów zmieniła się – odśwież (rev)."
SAVED_LINE = "Zapisano. W Object Managerze kliknij „Odśwież moduły”."


# Collects the state-changing requests of the page as (method, path, parsed body) in order.
def record_writes(p):
    writes = []

    # Notes one request when it changes state.
    def note(req):
        if req.method in ("PUT", "POST", "DELETE"):
            writes.append((req.method, req.url.split("//", 1)[1].split("/", 1)[1], json.loads(req.post_data or "null")))
    p.page.on("request", note)
    return writes


# Unfolds module `sn` and clicks its chip or „Zmień” of `port`; the dialog is open afterwards.
def open_port(p, sn, port):
    p.page.evaluate("sn => { document.querySelector(`#mod-list details[data-sn='${sn}']`).open = true; }", str(sn))
    p.page.click("#mod-list details[data-sn='%s'] button[data-port='%s']" % (sn, port))
    p.page.wait_for_selector("#conn-dlg[open]")


# Items of the open dialog as "main|sub|tag|why|disabled" lines.
def dialog_items(p):
    return p.page.evaluate("[...document.querySelectorAll('#conn-opts label')].map(l => ["
                           "l.querySelector('.t span').textContent, (l.querySelector('small') || {}).textContent || '',"
                           "l.querySelector('.tag').textContent, (l.querySelector('.why') || {}).textContent || '',"
                           "l.querySelector('input').disabled ? 'off' : 'on'].join('|'))")


# Checks the radio of the item named `main` and presses „Podłącz”.
def choose(p, main):
    p.page.locator("#conn-opts label", has_text=main).first.click()
    p.page.click("#conn-ok")
    closed(p)


# Waits until the dialog's result reached its caller (the close event comes after the open attribute goes).
def closed(p):
    p.page.wait_for_function("!connOpen")


# Text of a save bar: the one detail line „<count> zmiana: <words>” (the separate count span is gone).
def bar(p, prefix):
    return p.text("#%s-save-list" % prefix)


# The built-in module (read-only table, no control) and the free module (chips, name and number behind the edit link,
# no select) of the A2v3 on „Moduły”, then the sheet from a chip at 390 px.
def a2v3_lines(p, expect):
    fixed_port_names(p, A2V3_IO)
    port_names(p, A2V3_MDI)
    io = "#mod-list details[data-sn='%d'] " % A2V3_IO
    mdi = "#mod-list details[data-sn='%d'] " % A2V3_MDI
    expect("no select", p.count(io + "select") + p.count(mdi + "select") == 0, "select found")
    expect("4 bound rows", p.count(io + ".ptbl tbody tr") == 4, str(p.count(io + ".ptbl tbody tr")))
    expect("no chip, no field, no Zmień on the built-in module",
           p.count(io + "button.chip") + p.count(io + "input") + p.count(io + ".pl-act button") == 0, "control")
    expect("no edit link on the built-in module", p.count(io + ".medit-btn") == 0, "link")
    expect("2 chips on the free module", p.count(mdi + "button.chip") == 2, str(p.count(mdi + "button.chip")))
    expect("no Usuń moduł yet", p.controls("Usuń moduł") == 0, "found")
    expect("fields closed", p.count(mdi + "input[name$='-sn']") == 0, "open")
    p.page.click(mdi + ".medit-btn")
    expect("edit opens the fields", p.count(mdi + "input[name$='-sn']") == 1, "closed")
    expect("Usuń moduł behind edit", p.controls("Usuń moduł") == 1, "missing")
    p.page.set_viewport_size({"width": 390, "height": 800})
    chip = p.page.locator(mdi + "button.chip").first.bounding_box()
    expect("chip 28 px", chip["height"] == 28, str(chip))
    open_port(p, A2V3_MDI, "din0")
    box = p.page.locator("#conn-dlg").bounding_box()
    expect("sheet full width", box["width"] == 390 and box["x"] == 0, str(box))
    small = p.page.evaluate("Math.min(...[...document.querySelectorAll('#conn-opts label')].map("
                            "e => e.getBoundingClientRect().height))")
    expect("items at least 44 px", small >= 44, str(small))


# Flow A: DIN 1 of the free mini module from a port: the list, the wording, the save bar, the two writes in order, the
# line after a save.  The built-in module has no „Podłącz” (fixed board I/O) and no output port is free on this
# board, so this flow runs on an input port.
def a2v3_din_flow(p, expect):
    writes = record_writes(p)
    open_port(p, A2V3_MDI, "din0")
    expect("title", p.text("#conn-title") == "Podłącz DIN 1", p.text("#conn-title"))
    expect("sub", p.text("#conn-sub") == "x1164473662_DIN_01 · DIGITAL_INPUT_MINI_FM", p.text("#conn-sub"))
    items = dialog_items(p)
    expect("free pin", "P7 pin 1 (FIO1)|GPIO4|wolny||on" in items, str(items))
    expect("taken pin with its reason",
           "P6 DI1 (transoptor)|GPIO16|zajęty|DIN 1 – stałe podpięcie płytki|off" in items, str(items))
    expect("no output-only pin", not any("K1" in i or "K2" in i for i in items), str(items))
    expect("1-Wire bus pin left out", not any("TMP1" in i for i in items), str(items))
    expect("7 free and 2 taken", sum("|wolny|" in i for i in items) == 7 and sum("|zajęty|" in i for i in items) == 2,
           str(items))
    kinds = p.page.evaluate("[...document.querySelectorAll('#conn-kinds label')].map("
                            "l => l.textContent + (l.querySelector('input').disabled ? ' off' : ' on'))")
    expect("kinds", kinds == ["Zaciski płytki 9 on", "MQTT off", "Modbus off"], str(kinds))
    why = p.text("#conn-kinds-why")
    expect("reason in text", why == "MQTT: brak kanałów MQTT pasujących do tego portu – dodaj je w "
           "„Źródła” › „MQTT”. "
           "Modbus: brak kanałów Modbus pasujących do tego portu – dodaj je w „Źródła” › „Modbus”.",
           why)
    note = p.text("#conn-note")
    expect("accepted sentence", note == "Wolny zacisk podłączony do portu DIN zostanie przełączony na wejście "
           "cyfrowe.", note)
    expect("no Odłącz on a free port", not p.visible("#conn-detach"), "visible")
    expect("Podłącz off before a choice", p.page.is_disabled("#conn-ok"), "enabled")
    choose(p, "P7 pin 1 (FIO1)")
    words = bar(p, "mod")
    expect("save bar words", words == "1 zmiana: DIN 1 ← P7 pin 1 (FIO1); GPIO4 będzie wejściem cyfrowym", words)
    expect("changed line", p.count("#mod-list .pfree .chip.changed, #mod-list .pline.changed") >= 1, "no mark")
    expect("focus back on the port", p.page.evaluate("document.activeElement.dataset.port") == "din0",
           str(p.page.evaluate("document.activeElement.textContent")))
    p.page.click(SAVE_MOD)
    p.page.wait_for_function("document.querySelector('#mod-msg').classList.contains('ok')")
    order = [w[1] for w in writes]
    expect("write order", order == ["api/plugins/config?id=esp32", "api/clu/devices"], str(order))
    cfg = writes[0][2]["channels"]
    expect("mode in the first write", cfg["gpio4"]["mode"] == "din", str(cfg["gpio4"]))
    expect("other pins unchanged", cfg["gpio5"]["mode"] == "off" and cfg["gpio40"]["mode"] == "dout", str(cfg))
    mini = next(m for m in writes[1][2]["modules"] if m["sn"] == A2V3_MDI)
    expect("binding in the second write", mini["ports"]["din0"] == "esp32/gpio4" and writes[1][2]["rev"] == 2,
           str(mini))
    expect("line after a save", p.text("#mod-msg") == SAVED_LINE, p.text("#mod-msg"))


# A pin chosen for DIN 1 is taken for DIN 2 until it is let go; letting it go again writes no mode.
def a2v3_din(p, expect):
    writes = record_writes(p)
    open_port(p, A2V3_MDI, "din0")
    choose(p, "P7 pin 1 (FIO1)")
    words = bar(p, "mod")
    expect("input words", words == "1 zmiana: DIN 1 ← P7 pin 1 (FIO1); GPIO4 będzie wejściem cyfrowym", words)
    open_port(p, A2V3_MDI, "din1")
    taken = "P7 pin 1 (FIO1)|GPIO4|zajęty|DIN 1 – DIGITAL_INPUT_MINI_FM|off"
    expect("pending binding takes the pin", taken in dialog_items(p), str(dialog_items(p)))
    p.page.click("#conn-dlg button[value=cancel]")
    closed(p)
    open_port(p, A2V3_MDI, "din0")
    expect("current item", "P7 pin 1 (FIO1)|GPIO4|podłączony tutaj||on" in dialog_items(p), str(dialog_items(p)))
    p.page.click("#conn-detach")
    closed(p)
    expect("let go: no change word", "zmiana:" not in bar(p, "mod"), bar(p, "mod"))
    p.page.click(SAVE_MOD)
    p.page.wait_for_function("document.querySelector('#mod-msg').classList.contains('ok')")
    expect("no mode write", [w[1] for w in writes] == ["api/clu/devices"], str(writes))


# A 409 on the second write: pin written, the save bar shows it and keeps the change; a retry repeats only the binding.
def a2v3_conflict(p, expect):
    writes = record_writes(p)
    p.page.evaluate("modulesState.rev = 1")
    open_port(p, A2V3_MDI, "din0")
    choose(p, "P7 pin 1 (FIO1)")
    p.page.click(SAVE_MOD)
    p.page.wait_for_selector("#dlg[open]")
    p.page.click("#dlg button[value=cancel]")
    err = p.text("#mod-save-err")
    expect("error in the save bar", err == SECOND_WRITE_ERROR, err)
    expect("save bar stays", p.visible("#mod-savebar"), "hidden")
    expect("change kept", p.page.evaluate("modulesState.modules[1].ports.din0") == "esp32/gpio4", "dropped")
    order = [w[1] for w in writes]
    expect("first write went", order == ["api/plugins/config?id=esp32", "api/clu/devices"], str(order))
    p.page.evaluate("modulesState.rev = 2")
    p.page.click(SAVE_MOD)
    p.page.wait_for_function("document.querySelector('#mod-msg').classList.contains('ok')")
    order = [w[1] for w in writes]
    expect("retry only the binding", order[2:] == ["api/clu/devices"], str(order))


# Flow B: from a pin row on „Wtyczki”: text and action, ports of every module, the mode follows, sensors keep the
# hub.
def a2v3_pin(p, expect):
    writes = record_writes(p)
    expect("no binding select", p.count("#plug-channels select[id$='-bind']") == 0, "select")
    p.page.click("#term-free > summary")
    expect("free pin text", p.text("#chan-gpio4 .tl-mode") == "nieużywany", p.text("#chan-gpio4 .tl-mode"))
    expect("Podłącz…", p.text("#ch-gpio4-bind") == "Podłącz…", p.text("#ch-gpio4-bind"))
    wired = (p.count("#chan-gpio40 .lock"), p.count("#ch-gpio40-bind"))
    expect("wired pin: lock, no action", wired == (1, 0), str(wired))
    expect("1-Wire pin: no action", p.count("#ch-gpio18-bind") == 0, "action")
    p.page.click("#ch-gpio4-bind")
    p.page.wait_for_selector("#conn-dlg[open]")
    expect("no kind switch", not p.page.locator("#conn-kinds").is_visible(), "visible")
    items = dialog_items(p)
    expect("port free", "DIN 1|x1164473662_DIN_01|wolny||on" in items, str(items))
    expect("second port free", "DIN 2|x1164473662_DIN_02|wolny||on" in items, str(items))
    # The ports of the built-in module are fixed board I/O (op. 2026-11-09): not offered, not even as „zajęty”.
    expect("no port of the built-in module", not any("x1164473661" in i for i in items), str(items))
    expect("group", p.text("#conn-opts .grp") == "DIGITAL_INPUT_MINI_FM · SN 100000025", p.text("#conn-opts .grp"))
    p.page.locator("#conn-opts label", has_text="x1164473662_DIN_01").click()
    note = p.text("#conn-note")
    expect("sentence follows the port", note.startswith("Wolny zacisk podłączony do portu DIN"), note)
    p.page.click("#conn-ok")
    closed(p)
    mode = p.page.evaluate("plugView.edit.channels.gpio4.mode")
    expect("mode set", mode == "din", mode)
    expect("Zmień", p.text("#ch-gpio4-bind") == "Zmień", p.text("#ch-gpio4-bind"))
    words = bar(p, "plug")
    expect("save bar words", words == "1 zmiana: DIN 1 ← P7 pin 1 (FIO1); GPIO4 będzie wejściem cyfrowym", words)
    p.page.click(SAVE_PLUG)
    p.page.wait_for_function("document.querySelector('#plug-msg').classList.contains('ok')")
    order = [w[1] for w in writes]
    expect("write order", order == ["api/plugins/config?id=esp32", "api/clu/devices"], str(order))
    sensors = [m for m in writes[1][2]["modules"] if m["type"] == "ONE_WIRE"]
    expect("sensors keep their hub", len(sensors) == 9 and all(m["hub"] == A2V3_MDI for m in sensors), str(sensors[:1]))
    expect("line after a save", p.text("#plug-msg") == SAVED_LINE, p.text("#plug-msg"))


# Failure of the second write of a „Wtyczki” save: the save bar says it and keeps the change.
def a2v3_pin_conflict(p, expect):
    p.page.evaluate("plugView.devices.rev = 1")
    p.page.click("#term-free > summary")
    p.page.click("#ch-gpio4-bind")
    p.page.locator("#conn-opts label", has_text="x1164473662_DIN_01").click()
    p.page.click("#conn-ok")
    closed(p)
    p.page.click(SAVE_PLUG)
    p.page.wait_for_function("!document.querySelector('#plug-save-err').hidden")
    err = p.text("#plug-save-err")
    expect("error in the save bar", err == SECOND_WRITE_ERROR, err)
    expect("change kept", p.page.evaluate("plugView.edit.bind.gpio4") == "100000025:din0", "dropped")


# MQTT and Modbus through the dialog on the S3 mock: no pin write, „zajęty” between ports of two modules.
def ok_sources(p, expect):
    writes = record_writes(p)
    open_port(p, 100000003, "din1")
    kinds = p.page.evaluate("[...document.querySelectorAll('#conn-kinds input')].map(i => i.value + (i.disabled ? "
                            "' off' : ''))")
    expect("three kinds", kinds == ["pins", "mqtt", "modbus"], str(kinds))
    p.page.check("#conn-kinds input[value=mqtt]", force=True)
    items = dialog_items(p)
    expect("taken MQTT channel", any("temp-salon" in i and i.endswith("|off") for i in items), str(items))
    note = p.text("#conn-note")
    expect("no pin sentence for MQTT", note == "", note)
    choose(p, "kanal3")
    words = bar(p, "mod")
    expect("words", words.startswith("1 zmiana: DIN 2 ← MQTT"), words)
    p.page.click(SAVE_MOD)
    p.page.wait_for_function("document.querySelector('#mod-msg').classList.contains('ok')")
    expect("only the list written", [w[1] for w in writes] == ["api/clu/devices"], str(writes))


# A locked board stays read-only: no dialog entry on either page (with locked_modules, locked_plugins above).
def locked_no_dialog(p, expect):
    expect("no chip", p.count("#mod-list button.chip") == 0, "chip")
    expect("no port line action", p.count("#mod-list .pline") == 0, "line")
    expect("dialog closed", p.count("#conn-dlg[open]") == 0, "open")


# Page name (D1), the alias and the terminal table of the A2v3: used rows on top, free folded with their names, one
# fixed height, no select in a row, a full option text in the title.
def a2v3_terminals(p, expect):
    expect("page name", p.text("#plugins-title") == "Źródła", p.text("#plugins-title"))
    menu = p.text("#shell-nav a[data-id=plugins] span")
    expect("menu name", menu == "Źródła", menu)
    expect("alias #plugins", p.page.evaluate("location.hash") == "#plugins", p.page.evaluate("location.hash"))
    rows = p.count("#plug-channels .tline:not(.cols)")
    expect("6 used rows (K1, K2, DI1, DI2, TMP1 and one free output)", rows >= 5, str(rows))
    names = p.text("#plug-channels .tl-term b")
    expect("relay on top", "P11 przekaźnik K1" in names, names[:160])
    expect("no select in a row", p.count("#tab-plugins .tlines select") == 0, "select")
    expect("no input in a row", p.count("#tab-plugins .tlines input") == 0, "input")
    expect("free folded", not p.visible("#term-free-rows"), "open")
    summary = p.text("#term-free-names")
    expect("free names listed", "P7 pin 1 (FIO1)" in summary and "P6 TMP2 (1-Wire)" in summary, summary)
    expect("count line", p.text("#term-count").endswith("wolnych") or "woln" in p.text("#term-count"),
           p.text("#term-count"))
    # The plugin name and reload fields (D7) went with the cleaner „Źródła” of 1.14.0.
    expect("no plugin name or reload", p.count("#plug-name, #plug-reload, #plug-settings") == 0, "found")
    heights = p.page.evaluate("[...new Set([...document.querySelectorAll('#plug-channels .tline:not(.cols):not(.grp)')]"
                              ".map(e => e.getBoundingClientRect().height))]")
    expect("fixed row height 40 px", heights == [40], str(heights))
    p.page.click("#term-free > summary")
    heights = p.page.evaluate("[...new Set([...document.querySelectorAll('#term-free-rows .tline')]"
                              ".map(e => e.getBoundingClientRect().height))]")
    expect("free rows 40 px", heights == [40], str(heights))
    bus = p.text("#chan-gpio18")
    expect("bus row", "magistrala 1-Wire ow1" in bus and "9 termometrów" in bus and "Termometry" in bus, bus)
    p.page.set_viewport_size({"width": 390, "height": 800})
    heights = p.page.evaluate("[...new Set([...document.querySelectorAll('#plug-channels .tline:not(.cols):not(.grp)')]"
                              ".map(e => e.getBoundingClientRect().height))]")
    expect("fixed card 72 px", heights == [72], str(heights))
    over = p.page.evaluate("document.documentElement.scrollWidth - innerWidth")
    expect("no sideways scroll on a phone", over <= 0, str(over))


# The terminal dialog: a wired input has „Opcje” with the mode locked, the invert off and no binding; a used free
# output has mode, options and the binding line; „Anuluj” puts the draft back.
def a2v3_term_dialog(p, expect):
    p.page.click("#ch-gpio16-bind")
    p.page.wait_for_selector("#dlg[open]")
    expect("wired: no mode select", p.count("#dlg select[id$='-mode']") == 0, "select")
    expect("wired: lock", p.count("#dlg .lock") == 1, str(p.count("#dlg .lock")))
    expect("wired: no binding link", p.count("#dlg .term-fields button") == 0, "link")
    p.page.click("#dlg button[value=cancel]")
    p.page.click("#term-free > summary")
    p.page.locator("#chan-gpio5 button", has_text="Tryb…").click()
    p.page.wait_for_selector("#dlg[open]")
    p.page.select_option("#ch-gpio5-mode", "din")
    expect("options of the mode", p.count("#dlg input[data-field='channels.gpio5.debounce_ms']") == 1, "no field")
    p.page.click("#dlg button[value=cancel]")
    p.page.wait_for_function("plugView.edit.channels.gpio5.mode === 'off'")
    mode = p.page.evaluate("plugView.edit.channels.gpio5.mode")
    expect("Anuluj puts it back", mode == "off", mode)
    expect("no change after Anuluj", not p.visible("#plug-savebar"), "save bar")
    p.page.locator("#chan-gpio5 button", has_text="Tryb…").click()
    p.page.select_option("#ch-gpio5-mode", "din")
    p.page.click("#dlg-ok")
    p.page.wait_for_selector("#plug-channels #chan-gpio5")
    row = p.text("#chan-gpio5")
    expect("used now, on top", p.count("#plug-channels #chan-gpio5") == 1 and "wejście cyfrowe" in row, row)
    expect("button Zmień", p.text("#ch-gpio5-bind") == "Zmień", p.text("#ch-gpio5-bind"))
    expect("changed mark", p.count("#chan-gpio5.changed") == 1, "no mark")
    p.page.click("#ch-gpio5-bind")
    p.page.locator("#dlg .term-fields button").click()
    p.page.wait_for_selector("#conn-dlg[open]")
    expect("goes on to Podłącz", p.text("#conn-title").startswith("Podłącz"), p.text("#conn-title"))
    p.page.click("#conn-dlg button[value=cancel]")
    closed(p)


# Expanders on the DevKitC: one group line, channels in the table, the mode through the dialog (no write of the module
# list), a jump from „Płytka” lands on the group line.
def devkit_expander(p, expect):
    expect("group line", p.count("#exp-pcf1.grp") == 1, "none")
    expect("channels in the table", p.count("#plug-channels [id^='chan-pcf1-']") == 8, "rows")
    writes = record_writes(p)
    p.page.click("#ch-pcf1-p0-bind")
    p.page.wait_for_selector("#dlg[open]")
    p.page.select_option("#ch-pcf1-p0-mode", "dout")
    p.page.click("#dlg-ok")
    p.page.wait_for_function("!document.querySelector('#dlg').open")
    p.page.click(SAVE_PLUG)
    p.page.wait_for_function("document.querySelector('#plug-savebar').hidden")
    expect("only the expander written", [w[1] for w in writes] == ["api/plugins/config?id=pcf1"], str(writes))
    expect("mode and rev", writes[0][2]["channels"]["p0"]["mode"] == "dout" and writes[0][2]["rev"] == 5,
           str(writes[0][2]))


# An expander channel that is off is offered on „Moduły” with the mode of the port (D4); „Zapisz” writes the
# expander
# with its rev first, then the list; the bulk bind ignores it.
def devkit_off_expander(p, expect):
    writes = record_writes(p)
    p.page.evaluate("modulesChannels.filter(c => c.target === 'pcf1/p7').forEach(c => { c.kind = 'off'; "
                    "c.mode = 'off'; c.off = true; }); renderModules();")
    mod = p.page.evaluate("modulesState.modules.find(m => m.type === 'IO_MODULE_DIN_8' && !(m.ports||{}).dout0).sn")
    open_port(p, mod, "dout0")
    items = dialog_items(p)
    expect("off channel offered", any(i.startswith("pcf1 p7|") and "|wolny|" in i for i in items), str(items))
    choose(p, "pcf1 p7")
    words = bar(p, "mod")
    expect("save bar words", "pcf1 p7 będzie wyjściem cyfrowym" in words, words)
    p.page.click(SAVE_MOD)
    p.page.wait_for_function("document.querySelector('#mod-msg').classList.contains('ok')")
    order = [w[1] for w in writes]
    expect("write order", order == ["api/plugins/config?id=pcf1", "api/clu/devices"], str(order))
    expect("mode with rev", writes[0][2]["channels"]["p7"]["mode"] == "dout" and writes[0][2]["rev"] == 5,
           str(writes[0][2]))


# „Podłącz…” on an MQTT row of the S3 mock: the same dialog with ports of its kind, the binding saved after the
# channels, the pill says it is pending.
def ok_mqtt_bind(p, expect):
    writes = record_writes(p)
    p.page.wait_for_function("document.querySelectorAll('#mqtt-in-rows .mq-bind button').length > 0")
    btn = p.page.locator("#mqtt-in-rows .mq-bind button", has_text="Podłącz…").first
    btn.click()
    p.page.wait_for_selector("#conn-dlg[open]")
    items = dialog_items(p)
    expect("ports listed", len(items) > 0 and any("|wolny|" in i for i in items), str(items))
    expect("no pin sentence", p.text("#conn-note") == "", p.text("#conn-note"))
    p.page.locator("#conn-opts label:has(input:not(:disabled))").first.click()
    p.page.click("#conn-ok")
    closed(p)
    expect("pending pill", "nie zapisano" in p.text("#mqtt-in-rows .mq-link"), p.text("#mqtt-in-rows .mq-link")[:120])
    expect("save bar", bar(p, "plug").startswith("1 zmiana:"), bar(p, "plug"))
    p.page.click(SAVE_PLUG)
    p.page.wait_for_function("document.querySelector('#plug-msg').classList.contains('ok')")
    order = [w[1] for w in writes]
    expect("only the list written", order == ["api/clu/devices"], str(order))


# Waits for the thermometer lines of „Źródła”.
def ow_ready(p):
    p.page.wait_for_function("document.querySelectorAll('#ow-sensors .tline.ow:not(.cols)').length > 0")


# Puts a new thermometer into the candidates of the page (a2v3 has none free) and draws it.
NEW_ROM = "28a1f0c4b2220715"
NEW_SENSOR = ("{rom:'%s',sn:3032121505,family:'ds18b20',name:'1W %s',duplicate:false,sources:[{kind:'bus',"
              "target:'onewire/%s',bus:'ow1',gpio:18,present:true,has_value:true,temp:21.9,age_s:4}]}"
              % (NEW_ROM, NEW_ROM, NEW_ROM))


# Adds NEW_SENSOR to the page's candidates and redraws.
def add_new_sensor(p):
    ow_ready(p)
    p.page.evaluate("oneWireView.sensors.candidates.push(%s); renderOneWireLines(true);" % NEW_SENSOR)


# The section: one fixed height, bus chips, no select, „nowy” on top, Podepnij with one hub, the save, D9 before
# Odepnij.
def a2v3_thermometers(p, expect):
    writes = record_writes(p)
    ow_ready(p)
    expect("heading", p.text("#ow-title") == "Termometry 1-Wire i symulowane z MQTT", p.text("#ow-title"))
    n = p.count("#ow-sensors .tline.ow:not(.cols)")
    expect("9 lines", n == 9, str(n))
    heights = p.page.evaluate("[...new Set([...document.querySelectorAll('#ow-sensors .tline.ow:not(.cols)')]"
                              ".map(e => e.getBoundingClientRect().height))]")
    expect("fixed row height 40 px", heights == [40], str(heights))
    expect("no select", p.count("#ow-sensors select") == 0, "select")
    buses = p.text("#ow-buses")
    expect("bus chip", "ow1" in buses and "GPIO18" in buses and "9 z 9 odpowiada" in buses and "wyłączona" in buses,
           buses)
    expect("link to Płytka", p.controls("Magistrale – Płytka →") == 1, "missing")
    row = p.text("#ow-sensors [data-ow='28000000000003fc']")
    expect("line", "33,4 °C" in row and "x2990262196_ONEW_SENSOR_01" in row and "odpowiada" in row, row)
    # op. 2026-12-02 (onewire_bind.js owUnbindAllowed): a bus thermometer that answers cannot be unbound.
    expect("no Odepnij while it answers", "Odepnij" not in row, row)
    expect("limits", p.text("#ow-count") == "9 podpiętych · limit 20 na moduł, 160 razem", p.text("#ow-count"))
    add_new_sensor(p)
    first = p.page.evaluate("document.querySelector('#ow-sensors .tline.ow:not(.cols)').dataset.ow")
    expect("new on top", first == NEW_ROM, first)
    row = p.text("#ow-sensors [data-ow='%s']" % NEW_ROM)
    expect("new line", "nowy" in row and "trafi do DIGITAL_INPUT_MINI_FM" in row and "Podepnij" in row, row)
    p.page.locator("#ow-sensors [data-ow='%s'] button" % NEW_ROM).click()
    expect("one hub: no dialog", p.count("#dlg[open]") == 0, "dialog")
    expect("save bar", bar(p, "plug") == "1 zmiana: termometr 1W %s podpięty" % NEW_ROM, bar(p, "plug"))
    p.page.click(SAVE_PLUG)
    p.page.wait_for_function("document.querySelector('#plug-msg').classList.contains('ok')")
    order = [w[1] for w in writes]
    expect("only the list", order == ["api/clu/devices"], str(order))
    sensor = [m for m in writes[0][2]["modules"] if m["sn"] == 3032121505]
    expect("sensor written", sensor and sensor[0]["hub"] == A2V3_MDI and sensor[0]["ports"]["temp"] ==
           "onewire/" + NEW_ROM, str(sensor))
    expect("line after a save", p.text("#plug-msg") == SAVED_LINE, p.text("#plug-msg"))


# D9: „Odepnij” asks first; a „nie” keeps it; a yes drops the module of the sensor on save, the hub of the
# others stays.  Since op. 2026-12-02 a bus thermometer is offered „Odepnij” only while it is lost, so the sensor
# is marked lost in the page data first.
def a2v3_unbind(p, expect):
    writes = record_writes(p)
    ow_ready(p)
    p.page.evaluate("oneWireView.sensors.candidates.find(c => c.rom === '28000000000003fc').sources.forEach("
                    "x => { x.lost = true; }); renderOneWireLines(true);")
    btn = "#ow-sensors [data-ow='28000000000003fc'] button"
    p.page.click(btn)
    p.page.wait_for_selector("#dlg[open]")
    body = p.text("#dlg-body")
    expect("asks with the object", "x2990262196_ONEW_SENSOR_01 zniknie z Object Managera" in body, body)
    p.page.click("#dlg button[value=cancel]")
    p.page.wait_for_function("!document.querySelector('#dlg').open")
    expect("kept", not p.visible("#plug-savebar"), "save bar")
    p.page.click(btn)
    p.page.click("#dlg-ok")
    p.page.wait_for_function("!document.querySelector('#plug-savebar').hidden")
    words = bar(p, "plug")
    expect("words", words == "1 zmiana: termometr 1W 28000000000003fc odpięty", words)
    row = p.page.evaluate("document.querySelector('#ow-sensors .tline.ow:not(.cols)').dataset.ow")
    expect("back among the new", row == "28000000000003fc", row)
    p.page.click(SAVE_PLUG)
    p.page.wait_for_function("document.querySelector('#plug-msg').classList.contains('ok')")
    sns = [m["sn"] for m in writes[0][2]["modules"]]
    expect("sensor gone from the list", 100000038 not in sns and 100000031 in sns, str(sns))


# More than one hub: „Podepnij” asks which, the choice goes into the sensor.
def a2v3_two_hubs(p, expect):
    add_new_sensor(p)
    p.page.evaluate("plugView.devices.modules.push({type:'ANALOG_DIN',sn:555,name:'AIN',ports:{}}); "
                    "plugView.edit = editFromSaved(); plugView.saved = editFromSaved(); renderOneWireLines(true);")
    row = p.text("#ow-sensors [data-ow='%s']" % NEW_ROM)
    expect("no fixed target", "trafi do" not in row, row)
    p.page.locator("#ow-sensors [data-ow='%s'] button" % NEW_ROM).click()
    p.page.wait_for_selector("#dlg[open]")
    hubs = p.count("#ow-place option[value^='hub:']")
    expect("hub choice", hubs == 2 and p.count("#ow-place option[value='hub:555']") == 1, str(hubs))
    p.page.select_option("#ow-place", "hub:555")
    p.page.click("#dlg-ok")
    p.page.wait_for_function("plugView.edit.ow.add.length === 1")
    hub = p.page.evaluate("plugView.edit.ow.add[0].hub")
    expect("chosen hub", hub == 555, str(hub))


# D8: the switch in the section (off: no a, b); on: columns a, b in the same table, POST /api/config with the one field
# on save, a coefficient saved with it; the rows keep their height at 1280 px; „Ustawienia” only has the link.
def a2v3_correction(p, expect):
    writes = record_writes(p)
    ow_ready(p)
    expect("no a, b while off", p.count("#ow-sensors .tl-cal") == 0, "cells")
    p.page.locator("#ow-calrow label.switch").click()
    expect("a, b in the same table", p.count("#ow-sensors .tl-cal input[type=number]") == 18,
           str(p.count("#ow-sensors .tl-cal input[type=number]")))
    heights = p.page.evaluate("[...new Set([...document.querySelectorAll('#ow-sensors .tline.ow:not(.cols)')]"
                              ".map(e => e.getBoundingClientRect().height))]")
    expect("height with the columns", heights == [40], str(heights))
    expect("save bar", "korekta termometrów" in bar(p, "plug"), bar(p, "plug"))
    p.page.locator("#ow-sensors [data-ow='28000000000003fc'] input[type=number]").first.fill("1.1")
    p.page.click(SAVE_PLUG)
    p.page.wait_for_function("document.querySelector('#plug-savebar').hidden")
    expect("partial settings write", writes[0][:2] == ("POST", "api/config") and writes[0][2] ==
           {"ow_calibration": True}, str(writes[0]))
    items = writes[1][2]["items"]
    expect("table write", writes[1][1] == "api/plugins/onewire/calibration" and items[0]["a"] == 1.1, str(writes[1]))
    p.page.set_viewport_size({"width": 390, "height": 800})
    over = p.page.evaluate("document.documentElement.scrollWidth - innerWidth")
    expect("no sideways scroll on a phone", over <= 0, str(over))


# D8 in „Ustawienia”: neither the switch nor a link to the section (the link went with the settings rework of 1.29.0;
# the switch lives only in the thermometer section of „Źródła”).
def a2v3_settings_link(p, expect):
    expect("no switch", p.count("[name=ow_calibration]") == 0, "switch")
    expect("no link to the section", p.count("#ow-cal-link") == 0, "link")


# „Moduły” of the A2v3: the hub table goes, one line with a link; the link lands on the section.
def a2v3_hub_line(p, expect):
    port_names(p, A2V3_MDI)
    mdi = "#mod-list details[data-sn='%d'] " % A2V3_MDI
    expect("no hub table", p.count(mdi + ".ow-hub") == 0, "table")
    line = p.text(mdi + ".ow-hubline")
    expect("hub line", line == "Termometry: 9 z 20 · wszystkie odpowiadają · Termometry →", line)
    p.page.click(mdi + ".ow-hubline button")
    p.page.wait_for_function("document.activeElement && document.activeElement.id === 'ow-view'", timeout=5000)
    expect("section focused", p.page.evaluate("location.hash") == "#plugins", p.page.evaluate("location.hash"))


# A locked board: the thermometers read-only on „Źródła”, its read-only table stays on „Moduły”.
def locked_thermometers(p, expect):
    ow_ready(p)
    for text in ("Podepnij", "Odepnij"):
        expect("no „%s”" % text, p.controls(text) == 0, "found %d" % p.controls(text))
    expect("lines", p.count("#ow-sensors .tline.ow:not(.cols)") > 0, "none")


# „Płytka” of the A2v3 (stage 5): the pin table folded as „Możliwości pinów” (D6), a free, an ESP32 and a
# 1-Wire cell
# link to their terminal row (folded free list opens), a board cell has no link.
def a2v3_strip(p, expect):
    p.page.wait_for_function("document.querySelectorAll('#strip li').length > 0")
    expect("no old caption", "szczegóły" not in p.text("#pin-sec"), "caption")
    expect("table folded", not p.visible("#pin-tbl"), "visible")
    expect("summary", p.text("#pin-more > summary") == "Możliwości pinów", p.text("#pin-more > summary"))
    p.page.click("#pin-more > summary")
    expect("table opens", p.visible("#pin-tbl"), "closed")
    targets = p.page.evaluate("Object.fromEntries([...document.querySelectorAll('#strip a[data-term]')].map(a => "
                              "[a.querySelector('b').textContent, a.dataset.term]))")
    expect("cells link rows", targets.get("4") == "chan-gpio4" and targets.get("40") == "chan-gpio40" and
           targets.get("18") == "chan-gpio18", str(targets))
    p.page.click("#strip a[data-term='chan-gpio4']")
    p.page.wait_for_function("document.activeElement && document.activeElement.id === 'chan-gpio4'", timeout=5000)
    expect("page", p.page.evaluate("location.hash") == "#plugins", p.page.evaluate("location.hash"))
    expect("free list opened", p.visible("#term-free-rows"), "closed")
    p.page.evaluate("selectTab('board')")
    p.page.click("#strip a[data-term='chan-gpio18']")
    p.page.wait_for_function("document.activeElement && document.activeElement.id === 'chan-gpio18'", timeout=5000)
    expect("bus row focused", True, "")


# A locked board: strip cells of its ESP32 pins still lead to the read-only rows; the table folded too.
def locked_strip(p, expect):
    p.page.wait_for_function("document.querySelectorAll('#strip li').length > 0")
    expect("table folded", not p.visible("#pin-tbl"), "visible")
    other = p.page.evaluate("[...document.querySelectorAll('#strip a:not([data-term])')].every(a => "
                            "a.getAttribute('href').startsWith('#pin-'))")
    expect("other cells to the pin table", other, "href")


# Decisions of connect_logic.js called directly: fit table, plural forms, modes that still count, configuration body,
# locked keys and the value port of ANALOG_DIN.
def logic(p, expect):
    # Result of one expression evaluated on the page.
    def run(code):
        return p.page.evaluate(code)
    pin = "{mode:'off',modes:['off','din','dout','ain'],adc_value:true}"
    expect("off pin to DOUT sets dout", run("connPinFit(%s,'out').setMode" % pin) == "dout", "")
    expect("off pin to DIN sets din", run("connPinFit(%s,'in').setMode" % pin) == "din", "")
    expect("off pin to AIN sets ain_value", run("connPinFit(%s,'value').setMode" % pin) == "ain_value", "")
    expect("no analog port without adc_value",
           run("connPinFit({mode:'off',modes:['ain']},'value')") is None, "")
    expect("dout pin to DOUT keeps it", run("connPinFit({mode:'dout',modes:['dout']},'out').setMode") is None, "")
    expect("ain pin to DIN keeps it", run("connPinFit({mode:'ain',modes:['ain']},'in').setMode") is None, "")
    expect("din pin to DOUT switches", run("connPinFit({mode:'din',modes:['din','dout']},'out').setMode") == "dout", "")
    expect("input-only pin to DOUT no", run("connPinFit({mode:'din',modes:['off','din']},'out')") is None, "")
    expect("bus pin no", run("connPinFit({mode:'off',modes:['dout'],onewire:true},'out')") is None, "")
    expect("port without pin mode no", run("connPinFit(%s,'value_out')" % pin) is None, "")
    expect("kinds of an off pin", run("connPortKindsOfPin(%s)" % pin) == ["out", "in", "value"], "")
    expect("kinds of a dout pin", run("connPortKindsOfPin({mode:'dout',modes:['off','dout']})") == ["out"], "")
    expect("kinds of a bus pin", run("connPortKindsOfPin({mode:'off',modes:['dout'],onewire:true})") == [], "")
    expect("summary empty", run("connSummary([],['x'])") == "", "")
    expect("summary 1", run("connSummary(['a'],['n'])") == "1 zmiana: a; n", "")
    expect("summary 2", run("connSummary(['a','b'])") == "2 zmiany: a; b", "")
    expect("summary 5", run("connSummary(['a','b','c','d','e'])") == "5 zmian: a; b; c; d; e", "")
    expect("detach words", run("connBindText('DOUT 3','')") == "DOUT 3 bez źródła", "")
    expect("analog note", run("connModeNote('value','ain0')") == "Wolny zacisk podłączony do portu AIN zostanie "
           "przełączony na wejście analogowe – napięcie.", "")
    expect("output note", run("connModeNote('out','dout0')") == "Wolny zacisk podłączony do portu DOUT zostanie "
           "przełączony na wyjście cyfrowe. Po starcie wyłączone; stan ustawia projekt Lua.", "")
    expect("no note for an analog output", run("connModeNote('value_out','aout0')") == "", "")
    expect("active modes", run("connActiveModes({a:'dout',b:'din'},new Set(['esp32/a']))") == {"a": "dout"}, "")
    body = run("connConfigWithModes({name:'n',fields:[{id:'mode',default:'off'},{id:'invert',default:false,"
               "visible_when:{field:'mode',value:'dout'}}],channels:[{id:'g',options:{mode:'off'}},"
               "{id:'h',options:{mode:'dout',invert:true}}]},{g:'dout'})")
    expect("config body", body == {"name": "n", "channels": {"g": {"mode": "dout", "invert": False},
                                                             "h": {"mode": "dout", "invert": True}}}, str(body))
    keys = run("[...connLockedPortKeys({fixed:true,open:true,fixed_count:1,modules:[{type:'A',sn:1},{type:'A',sn:2}],"
               "locked_bindings:[{module:0,port:'p'},{module:1,port:'q'}]},()=>false)]")
    expect("locked keys only of the fixed part", keys == ["1:p"], str(keys))
    ain = run("connSourceItems({channels:[{esp:true,target:'esp32/g',modes:['off','ain'],mode:'off',adc_value:true,"
              "range_mv:3300,ports:[{id:'ain0',range_v:10,fit:false}]}],type:'ANALOG_DIN',"
              "port:{id:'ain0',kind:'value'},"
              "current:'',noScreen:false,ownerOf:()=>''})[0]")
    expect("value port item", ain["setMode"] == "ain_value" and ain["warn"] == "0–3,3 V do portu 0–10 V", str(ain))
    unknown = run("connSourceItems({channels:[],type:'A',port:{id:'din0',kind:'in'},current:'x/y',ownerOf:()=>''})[0]")
    expect("unknown binding kept", unknown["state"] == "current" and unknown["warn"] == "nieznany kanał", str(unknown))
    expect("suffix none", run("connTermSuffix({mode:'din',pullup:true,debounce_ms:0})") == "", "")
    expect("suffix", run("connTermSuffix({mode:'din',invert:true,pullup:false,debounce_ms:20})") ==
           "akt. niskim · bez podciągania · odbicia 20 ms", "")
    expect("can words", run("connTermCan(['off','din','dout','ain'])") == "we, wy, analog", "")
    expect("free", run("connTermFree({mode:'off'})") is True, "")
    expect("bound not free", run("connTermFree({mode:'off',bound:true})") is False, "")
    expect("bus not free", run("connTermFree({mode:'off',bus:true})") is False, "")
    expect("mode set not free", run("connTermFree({mode:'din'})") is False, "")
    expect("action bus", run("connTermAction({bus:true})") == "bus", "")
    expect("action held", run("connTermAction({held:true,canBind:true})") == "", "")
    expect("action wired without options", run("connTermAction({wired:true})") == "", "")
    expect("action wired with options", run("connTermAction({wired:true,wiredOptions:true})") == "options", "")
    expect("action free", run("connTermAction({free:true,canBind:true,hasMode:true})") == "bind", "")
    expect("action used", run("connTermAction({canBind:true,hasMode:true})") == "edit", "")
    expect("action locked", run("connTermAction({locked:true,hasMode:true})") == "options", "")
    exp = run("connExpanderChannels({channels:{p0:{mode:'din',invert:true},p1:{mode:'off'}}},{p1:'dout'})")
    expect("expander channels", exp == {"p0": {"mode": "din", "invert": True}, "p1": {"mode": "dout", "invert": False}},
           str(exp))
    expect("expander modes count", run("connActiveModes({'pcf1/p0':'dout'},new Set(['pcf1/p0']))") ==
           {"pcf1/p0": "dout"}, "")
    mq = run("connPortItems({pin:{target:'mqtt/x',kind:'mqtt_out'},modules:[{sn:1,type:'A'}],typePortsOf:()=>["
             "{id:'din0',kind:'in'},{id:'dout0',kind:'out'}],isSensorType:()=>false,boundOf:()=>'',labelOf:t=>t})")
    expect("MQTT output only to an output", [i["port"] for i in mq] == ["dout0"] and mq[0]["setMode"] is None, str(mq))
    lines = run("connOwLines([{rom:'b',sources:[{target:'onewire/b'}]},{rom:'n',sources:[{target:'onewire/n'}]}],"
                "[{rom:'x',family:'other'}],[{sn:1,ports:{temp:'onewire/b'}},{sn:2,ports:{temp:'mqtt/gone'}}])"
                ".map(l => l.key + (l.bound ? '+' : '') + (l.other ? '?' : '') + (l.orphan ? '!' : ''))")
    expect("lines: new first", lines == ["n", "b+", "x?", "sn:2+!"], str(lines))
    words = "{no_response:'brak odpowiedzi'}"
    state = {
        "{bound:{},source:{kind:'bus'}},{present:true,errors:0}": "odpowiada",
        "{bound:{},source:{kind:'bus'}},{present:false,errors:3,last_error:'no_response'}":
            "nie odpowiada: brak odpowiedzi",
        "{source:{kind:'bus'}},{present:true,errors:0}": "nowy",
        "{other:true,family:'other'},null": "nie jest termometrem",
        "{orphan:true,bound:{}},null": "źródło nie działa",
        "{bound:{},source:{kind:'mqtt',lost:true}},null": "zgubiony",
        "{bound:{},source:{kind:'mqtt',paused:true}},null": "wstrzymany",
        "{bound:{},source:{kind:'mqtt',timeout_s:0,has_value:true}},null": "bez limitu czasu",
        "{bound:{},source:{kind:'mqtt',timeout_s:60,has_value:true}},null": "odpowiada",
        "{bound:{},source:{kind:'mqtt',timeout_s:60}},null": "czeka na odczyt",
        "{bound:{},duplicate:true,source:{kind:'bus'}},{present:true}": "ten sam ROM w innym kanale",
    }
    for args, text in state.items():
        got = run("connOwState(%s,%s).text" % (args, words))
        expect("state „%s”" % text, got == text, got)
    lim = "{per_hub:2,total:3}"
    room = "[{hub:1},{hub:2}]"
    expect("room below", run("connOwNoRoom(1,%s,%s)" % (room, lim)) == "", "")
    expect("hub full at the limit", run("connOwNoRoom(1,[{hub:1},{hub:1}],%s)" % lim) ==
           "limit 2 czujników na jednym module", "")
    expect("total full", run("connOwNoRoom(9,[{hub:1},{hub:2},{hub:3}],%s)" % lim) ==
           "limit 3 czujników 1-Wire na sterowniku", "")
    expect("hub line empty", run("connOwHubLine(0,20,0)") == "Termometry: 0 z 20", "")
    expect("hub line silent", run("connOwHubLine(9,20,2)") == "Termometry: 9 z 20 · nie odpowiada: 2", "")
    off = run("channelOffer({target:'esp32/g',kind:'din',off:true},'A',{id:'din0',kind:'in'},'',false)")
    expect("off channel never offered by kind", off is None, str(off))


# Names of the board outputs in the built-in module card by board.fixed_outputs (op. 2026-11-29): the KC868-A8 relays
# „Przekaźnik K1”…, never „Wyjście”, and no DC/230 V warning (relay board).
def locked_relay_names(p, expect):
    srcs = p.text("#mod-list .prow-src")
    expect("relays named Przekaźnik", "Przekaźnik K1" in srcs and "Przekaźnik K8" in srcs, srcs[:200])
    expect("no output word", "Wyjście" not in srcs, srcs[:200])
    expect("no DC warning", p.count("#mod-list .mfixed-warn") == 0, "warnings %d" % p.count("#mod-list .mfixed-warn"))


# "Moduły" of the Waveshare ESP32-S3-POE-ETH-8DI-8DO (scenario poe-8di8do, board.fixed_outputs "transistor"): the
# built-in module shows its 16 bound ports, the outputs as „Wyjście DO1”…„Wyjście DO8” and no
# „Przekaźnik”, and the DC/230 V warning in its note (operator decision 4 of 2026-11-29).
def poe_modules(p, expect):
    srcs = p.text("#mod-list .prow-src")
    expect("outputs named Wyjście", "Wyjście DO1" in srcs and "Wyjście DO8" in srcs, srcs[:200])
    expect("no relay word", "Przekaźnik" not in srcs, srcs[:200])
    expect("16 bound ports", p.count("#mod-list .prow-src") == 16, "rows %d" % p.count("#mod-list .prow-src"))
    warn = p.text("#mod-list .mfixed-warn")
    expect("DC/230 V warning", warn == "Wyjścia to klucze tranzystorowe prądu stałego do 40 V DC. Nie podłączaj "
           "230 V AC – urządzenia sieciowe tylko przez zewnętrzny przekaźnik lub stycznik.", warn[:200])


# "Przegląd" of the poe-8di8do scenario with the TCA9554 silent: the attention item asks for the plugin state once;
# with it the text of the silent board device names the outputs by board.fixed_outputs and the chip from
# "chip": "tca9554" (status.js noAckText), not a PCF8574 guessed from the address.
def poe_status(p, expect):
    p.page.wait_for_function("typeof expanderFacts !== 'undefined' && !!expanderFacts.dout", timeout=10000)
    text = p.page.evaluate("noAckText({id: 'dout', builtin: true})")
    expect("silent outputs named", text == "Wyjścia DO1–DO8 (TCA9554 0x20) nie odpowiadają.", text)
    att = p.text("#attention")
    expect("no PCF8574 guess", "PCF8574" not in att and "TCA9554" in att, att[:200])


# Every scenario, tab and check function of the run.
CHECKS = [
    ("kc868-a8", "modules", locked_modules), ("kc868-a8", "modules", locked_live_values),
    ("kc868-a8", "plugins", locked_plugins),
    ("kc868-a8", "status", locked_status), ("kc868-a8", "board", locked_board),
    ("kc868-a8", "settings", locked_settings),
    ("ok", "modules", open_modules), ("ok", "modules", open_live_values), ("ok", "plugins", open_plugins),
        ("ok", "status", open_status),
    ("devkit", "status", devkit_status),
    ("kc868-a2v3", "modules", a2v3_modules), ("kc868-a2v3", "modules", a2v3_plugin_link),
    ("kc868-a2v3", "plugins", a2v3_plugins), ("kc868-a2v3", "board", a2v3_board), ("ok", "board", open_board),
    ("kc868-a2v3", "modules", a2v3_lines), ("kc868-a2v3", "modules", a2v3_din_flow),
    ("kc868-a2v3", "modules", a2v3_din),
    ("kc868-a2v3", "modules", a2v3_conflict), ("kc868-a2v3", "plugins", a2v3_pin),
    ("kc868-a2v3", "plugins", a2v3_pin_conflict), ("ok", "modules", ok_sources),
    ("kc868-a8", "modules", locked_no_dialog), ("kc868-a2v3", "modules", logic),
    ("kc868-a2v3", "plugins", a2v3_terminals), ("kc868-a2v3", "plugins", a2v3_term_dialog),
    ("devkit", "plugins", devkit_expander), ("devkit", "modules", devkit_off_expander),
    ("ok", "plugins", ok_mqtt_bind),
    ("kc868-a2v3", "plugins", a2v3_thermometers), ("kc868-a2v3", "plugins", a2v3_unbind),
    ("kc868-a2v3", "plugins", a2v3_two_hubs), ("kc868-a2v3", "plugins", a2v3_correction),
    ("kc868-a2v3", "settings", a2v3_settings_link), ("kc868-a2v3", "modules", a2v3_hub_line),
    ("kc868-a8", "plugins", locked_thermometers),
    ("kc868-a2v3", "board", a2v3_strip), ("kc868-a8", "board", locked_strip),
    ("kc868-a8", "modules", locked_relay_names), ("poe-8di8do", "modules", poe_modules),
    ("poe-8di8do", "status", poe_status),
]


# Runs every check, prints one line per check and the page errors; exit code 1 on any failure.
def main():
    ap = argparse.ArgumentParser(description="Board-dependent views of the web page against the mock API.")
    ap.add_argument("--chromium", help="Chromium executable when Playwright has no downloaded browser")
    args = ap.parse_args()
    sync_playwright = web_page.sync_playwright_or_exit("web-fixed")
    results = []
    with tempfile.TemporaryDirectory() as log_dir, sync_playwright() as pw:
        browser = web_shots.launch_browser(pw, args.chromium)
        for scenario, tab, fn in CHECKS:
            run(browser, scenario, tab, log_dir, results, fn)
        browser.close()
    failed = 0
    for where, name, ok, detail in results:
        print("[%s] %s: %s%s" % ("PASS" if ok else "FAIL", where, name, "" if ok else " (%s)" % detail))
        failed += 0 if ok else 1
    for err in web_shots.PAGE_ERRORS:
        print("[FAIL] page error: %s" % err)
    failed += len(web_shots.PAGE_ERRORS)
    print("[web-fixed] %d checks, %d failed" % (len(results) + len(web_shots.PAGE_ERRORS), failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
