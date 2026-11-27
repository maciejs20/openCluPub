#!/bin/bash
# Runs every script self-test test/scripts/<tool>/run.sh (scripts.md §Self-tests) from the project root, one after
# the other, and prints one line per self-test and the totals; the full output of every run goes to the log file.
# Usage: scripts/test/script_selftests.sh [<tool> ...]     run all self-tests, or only those of the named tools
#        scripts/test/script_selftests.sh --parse [<log>]  summarise an existing log again without running
# Log: /tmp/openclu-script-selftests.log (fixed; kept after the run).
# Exit codes: 0 every self-test passed, 1 a self-test failed, 2 usage error, wrong directory, unknown tool or another
# run of this script holds the lock.
# Does not check: the full browser runs of the web page checks and the font generation with the converter (their
# self-tests cover the parts that run without Chromium or npx).
set -u

readonly kLogFile=/tmp/openclu-script-selftests.log
readonly kLockDir=/tmp/openclu-script-selftests.lock
readonly kTestDir=test/scripts

# Prints the usage lines of the header and exits 2.
usage()
{
  sed -n '4,5p' "$0" | sed 's/^# //' >&2
  exit 2
}

# Prints the per-tool result lines and the totals of log $1; returns 0 when no self-test failed, else 1.
summarise()
{
  local log="$1" failed total
  if [ ! -f "$log" ]; then
    echo "no log $log" >&2
    return 2
  fi
  grep -E '^(OK|FAIL) selftest ' "$log"
  total="$(grep -cE '^(OK|FAIL) selftest ' "$log")"
  failed="$(grep -cE '^FAIL selftest ' "$log")"
  echo "$total self-tests, $failed failed (log $log)"
  [ "$failed" = 0 ]
}

if [ ! -f platformio.ini ] || [ ! -d "$kTestDir" ]; then
  echo "run from the project root" >&2
  exit 2
fi
if [ "${1:-}" = "--parse" ]; then
  [ $# -le 2 ] || usage
  summarise "${2:-$kLogFile}"
  exit $?
fi
case "${1:-}" in -*) usage ;; esac

tools=()
if [ $# -eq 0 ]; then
  for run in "$kTestDir"/*/run.sh; do
    tools+=("$(basename "$(dirname "$run")")")
  done
else
  for tool in "$@"; do
    if [ ! -f "$kTestDir/$tool/run.sh" ]; then
      echo "no self-test $kTestDir/$tool/run.sh" >&2
      exit 2
    fi
    tools+=("$tool")
  done
fi

if ! mkdir "$kLockDir" 2> /dev/null; then
  echo "another run holds $kLockDir" >&2
  exit 2
fi
trap 'rmdir "$kLockDir"' EXIT

: > "$kLogFile.tmp"
for tool in "${tools[@]}"; do
  echo "=== $tool" >> "$kLogFile.tmp"
  if bash "$kTestDir/$tool/run.sh" >> "$kLogFile.tmp" 2>&1 < /dev/null; then
    echo "OK selftest $tool" >> "$kLogFile.tmp"
  else
    echo "FAIL selftest $tool (exit $?)" >> "$kLogFile.tmp"
  fi
done
mv "$kLogFile.tmp" "$kLogFile"
summarise "$kLogFile"
