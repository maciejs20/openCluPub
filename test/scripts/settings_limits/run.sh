#!/bin/bash
# Self-test of scripts/test/settings_limits.py (the settings page limits against the firmware constants): the
# matching fixture set passes with exit 0, the mismatching set (SSID limit, CLU SN max, MQTT keepalive min changed)
# fails with exit 1 and exactly its three FAIL lines, an unknown option exits 2, and the real project files pass.
# Usage: test/scripts/settings_limits/run.sh (from the project root).  Exit 0 = all cases pass, 1 = a case failed,
# 2 = wrong directory.
set -u
readonly kScript=scripts/test/settings_limits.py
readonly kFixtures=test/scripts/settings_limits/fixtures

if [ ! -f platformio.ini ]; then
  echo "run from the project root" >&2
  exit 2
fi

fail=0
# Runs the checker with the given arguments and compares exit code and FAIL lines.
# $1 = case name, $2 = expected exit code, $3 = expected FAIL lines, rest = checker arguments.
expect()
{
  local name="$1" code="$2" lines="$3" out rc
  shift 3
  out="$(python3 "$kScript" "$@" 2>&1)"
  rc=$?
  if [ "$rc" != "$code" ] || [ "$(grep '^FAIL' <<<"$out")" != "$lines" ]; then
    echo "FAIL $name: exit $rc (expected $code)"
    echo "$out"
    fail=1
  else
    echo "OK $name"
  fi
}

expect match 0 "" --root "$kFixtures/match"
expect mismatch 1 "FAIL CLU_SN_MAX: firmware 2147483647, page 2147483646
FAIL wifi_ssid[maxlength]: firmware 31, page 32
FAIL mqtt_keepalive_s[min]: firmware 10, page 11" --root "$kFixtures/mismatch"
expect usage 2 "" --bogus
expect project 0 ""
exit "$fail"
