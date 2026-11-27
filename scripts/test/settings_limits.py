#!/usr/bin/env python3
# Contract check of the settings page limits against the firmware constants (usage and exit codes below).
"""Contract check: the settings limits of the web page equal the firmware constants.

Reads the named constants of the settings model (lib/core/settings_model/src/settings_model.h, namespace settings)
and of the portal registration (platform/lib/net/net_portal_reg/src/portal_reg.h, namespace portal_reg), then checks
- every UPPER_CASE constant of web/js/settings.js whose comment names a firmware constant (`// settings::kX`,
  optionally `- 1`/`+ 1`), and
- the min / max / maxlength attributes of the settings form inputs in web/index.html (by input name, table kChecks).

Usage:
  scripts/test/settings_limits.py [--root DIR]
    --root DIR   project root holding the four files at their project paths (default: the current directory;
                 the self-test test/scripts/settings_limits/run.sh points it at fixtures)
Output: one line `FAIL <name>: firmware X, page Y` per mismatch, then a summary line.  No log file (short output).
Exit codes: 0 every limit matches, 1 a mismatch or a missing constant/element, 2 usage error or missing file.
"""

import argparse
import os
import re
import sys

kHeaders = (
    ('settings', 'lib/core/settings_model/src/settings_model.h'),
    ('portal_reg', 'platform/lib/net/net_portal_reg/src/portal_reg.h'),
)
kJs = 'web/js/settings.js'
kHtml = 'web/index.html'

# Input attribute checks: (input name, attribute, firmware expression).  "digits(x)" = number of decimal digits of x
# (a numeric text field holds the largest value), "tenths(x)" = length of x / 10 written with one decimal.
kChecks = (
    ('hostname', 'maxlength', 'settings::kHostnameMax'),
    ('wifi_ssid', 'maxlength', 'settings::kSsidMax'),
    ('wifi_pass', 'maxlength', 'settings::kWifiPassMax'),
    ('ip_addr', 'maxlength', 'settings::kIpv4Max'),
    ('ip_mask', 'maxlength', 'settings::kIpv4Max'),
    ('ip_gw', 'maxlength', 'settings::kIpv4Max'),
    ('ip_dns1', 'maxlength', 'settings::kIpv4Max'),
    ('ip_dns2', 'maxlength', 'settings::kIpv4Max'),
    ('screen_off_s', 'max', 'settings::kScreenOffMaxS'),
    ('deep_sleep_s', 'max', 'settings::kDeepSleepMaxS'),
    ('wake_interval_s', 'max', 'settings::kWakeIntervalMaxS'),
    ('clu_sn', 'maxlength', 'digits(settings::kCluSnMax)'),
    ('tfbus_sn', 'maxlength', 'digits(settings::kTfbusSnBroadcast - 1)'),
    ('tfbus_baud', 'maxlength', 'digits(settings::kTfbusBaudMax)'),
    ('tfbus_temp_c', 'maxlength', 'tenths(settings::kTfbusTempMin)'),
    ('tfbus_light', 'maxlength', 'tenths(settings::kTfbusLightMax)'),
    ('mqtt_url', 'maxlength', 'settings::kMqttUrlMax'),
    ('mqtt_user', 'maxlength', 'settings::kMqttUserMax'),
    ('mqtt_pass', 'maxlength', 'settings::kMqttPassMax'),
    ('mqtt_prefix', 'maxlength', 'settings::kMqttPrefixMax'),
    ('mqtt_client_id', 'maxlength', 'settings::kMqttClientIdMax'),
    ('mqtt_keepalive_s', 'min', 'settings::kMqttKeepaliveMinS'),
    ('mqtt_keepalive_s', 'max', 'settings::kMqttKeepaliveMaxS'),
    ('mqtt_timeout_s', 'max', 'settings::kMqttTimeoutMaxS'),
    ('mqtt_temps_period_s', 'min', 'settings::kMqttTempsPeriodMinS'),
    ('mqtt_temps_period_s', 'max', 'settings::kMqttTempsPeriodMaxS'),
    ('gate_alarm_pub_prefix', 'maxlength', 'settings::kGateAlarmPrefixMax'),
    ('gate_alarm_sub_prefix', 'maxlength', 'settings::kGateAlarmPrefixMax'),
    ('gate_alarm_code', 'maxlength', 'settings::kGateAlarmCodeMax'),
    ('portal_url', 'maxlength', 'portal_reg::kUrlMax'),
    ('portal_token', 'maxlength', 'portal_reg::kTokenMax'),
)

kConstRe = re.compile(r'constexpr\s+[\w:]+\s+(k\w+)\s*=\s*([^;]+);')
kJsRe = re.compile(r'^const ([A-Z][A-Z0-9_]*) = (-?\d+);\s*//\s*(\w+::k\w+(?:\s*[-+]\s*\d+)?)', re.M)
kInputRe = re.compile(r'<input\b([^>]*)>', re.S)
kAttrRe = re.compile(r'([\w-]+)="([^"]*)"')


def read(root, rel):
    """Returns the text of `rel` under `root`; exits 2 when the file is missing."""
    path = os.path.join(root, rel)
    if not os.path.isfile(path):
        print(f'missing file: {path}', file=sys.stderr)
        sys.exit(2)
    with open(path, encoding='utf-8') as f:
        return f.read()


def evaluate(expr, values, ns):
    """Value of a C++ constant expression made of numbers, + - * and constants; None when a name is unknown."""
    text = re.sub(r'\b(0x[0-9A-Fa-f]+|\d+)[uU]?[lL]*\b', r'\1', expr)
    names = {}
    for name in re.findall(r'(?:\w+::)?k\w+', text):
        key = name if '::' in name else f'{ns}::{name}'
        if key not in values:
            return None
        names[name] = values[key]
    for name in sorted(names, key=len, reverse=True):
        text = re.sub(r'(?<![\w:])' + re.escape(name) + r'\b', str(names[name]), text)
    if not re.fullmatch(r'[0-9xA-Fa-f\s+\-*()]+', text):
        return None
    return eval(text)  # only digits and operators remain (checked above)


def firmware_values(root):
    """Map `ns::kName` -> int of every evaluable constant of the headers in kHeaders."""
    values = {}
    for ns, rel in kHeaders:
        for name, expr in kConstRe.findall(read(root, rel)):
            value = evaluate(expr, values, ns)
            if value is not None:
                values[f'{ns}::{name}'] = value
    return values


def expected(expr, values):
    """Value of a kChecks / settings.js expression (with digits()/tenths()); None when a constant is missing."""
    m = re.fullmatch(r'(digits|tenths)\((.+)\)', expr)
    value = evaluate(m.group(2) if m else expr, values, 'settings')
    if value is None or not m:
        return value
    return len(str(value)) if m.group(1) == 'digits' else len(f'{value / 10:.1f}')


def check_js(text, values, fail):
    """Checks the settings.js constants named after a firmware constant; returns how many were checked."""
    count = 0
    for name, page, expr in kJsRe.findall(text):
        count += 1
        fw = expected(expr.replace(' ', ''), values)
        if fw != int(page):
            fail(name, expr if fw is None else fw, page)
    return count


def check_html(text, values, fail):
    """Checks the kChecks attributes of the form inputs; returns how many were checked."""
    inputs = {}
    for body in kInputRe.findall(text):
        attrs = dict(kAttrRe.findall(body))
        if 'name' in attrs:
            inputs.setdefault(attrs['name'], attrs)
    for name, attr, expr in kChecks:
        fw = expected(expr, values)
        page = inputs.get(name, {}).get(attr)
        if fw is None or page is None or not page.lstrip('-').isdigit() or int(page) != fw:
            fail(f'{name}[{attr}]', expr if fw is None else fw, page if page is not None else 'missing')
    return len(kChecks)


def main():
    """Runs both checks and prints the summary; returns the exit code."""
    parser = argparse.ArgumentParser(add_help=True)
    parser.add_argument('--root', default='.')
    try:
        args = parser.parse_args()
    except SystemExit:
        return 2
    failures = []

    def fail(name, fw, page):
        failures.append(name)
        print(f'FAIL {name}: firmware {fw}, page {page}')

    values = firmware_values(args.root)
    count = check_js(read(args.root, kJs), values, fail) + check_html(read(args.root, kHtml), values, fail)
    print(f'{count} limits, {len(failures)} failed')
    print('Not checked: hint texts and messages of the page (test/web/settings_messages), other pages.')
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main())
