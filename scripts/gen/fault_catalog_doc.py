#!/usr/bin/env python3
# Generator of the fault catalogue table in docs/architektura.md (Python stdlib, run from the project root).
#
# Usage: python3 scripts/gen/fault_catalog_doc.py           rewrites the table between the marker comments
#        python3 scripts/gen/fault_catalog_doc.py --check   writes nothing; exit 1 when the table is stale
#        python3 scripts/gen/fault_catalog_doc.py --header <file> --doc <file> [--check]   other files (self-test)
# Log: none (output is one line).
# Exit codes: 0 table current or written (the document is rewritten only when the table changes), 1 stale table
# (--check), missing markers or an unreadable catalogue, 2 usage error or missing file.
#
# Source: the row arrays and the kGroups table of lib/diag/diag_faults/src/fault_catalog.h (the one catalogue
# constant, sms-alerts-impl.md §Faults and severities). Rows are listed in kGroups order (the catalogue order) with
# the board need of their group. The table sits between "<!-- fault-catalog begin -->" and
# "<!-- fault-catalog end -->".

import argparse
import os
import re
import sys

HEADER = os.path.join("lib", "diag", "diag_faults", "src", "fault_catalog.h")
DOC = os.path.join("docs", "architektura.md")
BEGIN = "<!-- fault-catalog begin -->"
END = "<!-- fault-catalog end -->"

# Names of the Need values in the table (fault_catalog.cpp need_name(), the same words).
NEED_NAMES = {
    "Always": "always", "Psram": "psram", "Ethernet": "ethernet", "Portal": "portal", "Display": "display",
    "Touch": "touch", "Assets": "assets", "AssetsDisplay": "assets+display",
    "DisplaySmartpanel": "display+smartpanel", "Rtc": "rtc", "OledService": "oled_service", "Clu": "clu",
    "Lua": "lua", "Lite": "lite", "AdcValue": "adc_value", "I2cExpander": "i2c_expander", "Mqtt": "mqtt",
    "MqttTls": "mqtt_tls", "MqttChannels": "mqtt+clu", "Onewire": "onewire", "Rs485": "rs485", "Modbus": "modbus",
    "Tfbus": "tfbus",
    "TfbusSmartpanel": "tfbus+smartpanel", "CluRs485": "clu+rs485", "GateAlarm": "gate_alarm",
}

_ARRAY_RE = re.compile(r"inline constexpr notify::CatalogEntry (k\w+)\[\] = \{(.*?)\n\};", re.S)
_ROW_RE = re.compile(r'\{\s*"([^"]+)",\s*Severity::(\w+),\s*"([^"]*)",\s*"([^"]*)",'
                     r'\s*(true|false),\s*(true|false)\s*\}')
_GROUPS_RE = re.compile(r"inline constexpr Group kGroups\[\] = \{(.*?)\n\};", re.S)
_GROUP_RE = re.compile(r"\{\s*Need::(\w+),\s*(k\w+),")


class CatalogError(Exception):
    """The catalogue header or the document cannot be read in the expected format."""


def catalog_rows(text):
    """List of (code, text, severity, source, selectable, default sent, need) in kGroups order from the header text."""
    arrays = {name: _ROW_RE.findall(body) for name, body in _ARRAY_RE.findall(text)}
    groups = _GROUPS_RE.search(text)
    if not arrays or groups is None:
        raise CatalogError("no row arrays or no kGroups table")
    rows = []
    for need, name in _GROUP_RE.findall(groups.group(1)):
        if name not in arrays or need not in NEED_NAMES:
            raise CatalogError(f"group {name} ({need}) unknown")
        for code, sev, txt, src, sel, default in arrays[name]:
            rows.append((code, txt, sev.lower(), src, sel == "true", default == "true",
                         NEED_NAMES[need]))
    if not rows:
        raise CatalogError("empty catalogue")
    return rows


def table(rows):
    """The Markdown table of the rows (with the count line), ending with a newline."""
    lines = [f"{len(rows)} codes.", "",
             "| code | text | severity | source | selectable | domyślnie wysyłany | needs |",
             "|---|---|---|---|---|---|---|"]
    for code, txt, sev, src, sel, default, need in rows:
        yes_no = ('yes' if sel else 'no', 'yes' if default else 'no')
        lines.append(f"| `{code}` | {txt} | {sev} | {src} | {yes_no[0]} | {yes_no[1]} | {need} |")
    return "\n".join(lines) + "\n"


def replace_table(doc, new_table):
    """The document text with the table between the markers replaced by `new_table`."""
    start = doc.find(BEGIN)
    end = doc.find(END)
    if start < 0 or end < start:
        raise CatalogError(f"markers {BEGIN} / {END} missing")
    head = doc[:start + len(BEGIN)] + "\n"
    return head + new_table + doc[end:]


def run(header, doc_path, check):
    """Checks or rewrites the table; returns the exit code and prints one line."""
    try:
        with open(header, encoding="utf-8") as f:
            rows = catalog_rows(f.read())
        with open(doc_path, encoding="utf-8") as f:
            doc = f.read()
        new_doc = replace_table(doc, table(rows))
    except CatalogError as e:
        print(f"FAIL fault catalogue: {e}")
        return 1
    if new_doc == doc:
        print(f"OK fault catalogue table current ({len(rows)} codes)")
        return 0
    if check:
        print(f"FAIL fault catalogue table in {doc_path} is stale: run python3 scripts/gen/fault_catalog_doc.py")
        return 1
    tmp = doc_path + ".tmp"
    with open(tmp, "w", encoding="utf-8") as f:
        f.write(new_doc)
    os.replace(tmp, doc_path)
    print(f"OK fault catalogue table written ({len(rows)} codes)")
    return 0


def main(argv):
    """Entry point: parses the options and runs; exit code 2 on a usage error or a missing file."""
    ap = argparse.ArgumentParser(add_help=True)
    ap.add_argument("--check", action="store_true")
    ap.add_argument("--header", default=HEADER)
    ap.add_argument("--doc", default=DOC)
    try:
        args = ap.parse_args(argv)
    except SystemExit:
        return 2
    for path in (args.header, args.doc):
        if not os.path.isfile(path):
            print(f"missing file {path} (run from the project root)", file=sys.stderr)
            return 2
    return run(args.header, args.doc, args.check)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
