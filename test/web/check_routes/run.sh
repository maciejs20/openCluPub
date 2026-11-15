#!/usr/bin/env bash
# Self-test of test/web/check_routes/check_routes.py (A2-10, Z-861): runs it on the fixtures (one route per finding
# kind) and compares the output with expected.txt, its --list-guarded output with expected_list.txt, then runs it
# on the real src/web and docs/api.md.
# Usage: bash test/web/check_routes/run.sh   (from the repository root)
# Log: none (output is short).  Exit codes: 0 both pass, 1 a difference or a finding, 2 wrong directory.
set -u

readonly kDir="test/web/check_routes"

# Checks the working directory (repository root).
check_root()
{
  if [ ! -f platformio.ini ] || [ ! -d "$kDir" ]; then
    echo "run from the repository root" >&2
    exit 2
  fi
}

check_root
status=0
actual=$(python3 "$kDir/check_routes.py" --src "$kDir/fixtures/src" --api "$kDir/fixtures/api.md")
if [ "$?" -ne 1 ] || [ "$actual" != "$(cat "$kDir/expected.txt")" ]; then
  echo "FAIL fixtures: output differs from expected.txt"
  diff <(printf '%s\n' "$actual") "$kDir/expected.txt"
  status=1
else
  echo "OK fixtures"
fi
listed=$(python3 "$kDir/check_routes.py" --src "$kDir/fixtures/src" --api "$kDir/fixtures/api.md" --list-guarded)
if [ "$listed" != "$(cat "$kDir/expected_list.txt")" ]; then
  echo "FAIL fixtures: --list-guarded differs from expected_list.txt"
  status=1
else
  echo "OK fixtures list"
fi
if real=$(python3 "$kDir/check_routes.py"); then
  echo "OK repository: $real"
else
  echo "FAIL repository:"
  printf '%s\n' "$real"
  status=1
fi
exit "$status"
