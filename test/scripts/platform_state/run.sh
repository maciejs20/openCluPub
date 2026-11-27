#!/bin/bash
# Self-test runner of scripts/build/platform_state.py:
# runs test/scripts/platform_state/test_platform_state.py (stdlib unittest).
# Usage: test/scripts/platform_state/run.sh (from the project root).  Exit 0 = all tests pass, 1 = a test failed,
# 2 = wrong directory or no python3.
set -u
readonly kTest=test/scripts/platform_state/test_platform_state.py

if [ ! -f platformio.ini ]; then
  echo "run from the project root" >&2
  exit 2
fi
if ! command -v python3 > /dev/null; then
  echo "python3 not found" >&2
  exit 2
fi
if python3 "$kTest"; then
  exit 0
fi
exit 1
