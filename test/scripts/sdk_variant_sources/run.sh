#!/bin/bash
# Self-test of the product's memory variant sources (project_config.SDK_VARIANT_SOURCES) as build_sdk.sh of the shared
# tree checks them before building. The tree's own self-test has only its fixture's esp32s3_base entry, so the
# esp32_classic_base memory type entry has its cases here (Z-927).
# Expected: the real ini file matches; an esp32_classic_base with another memory type -> FAIL naming the entry; an
# esp32s3_base with another memory type -> FAIL naming the entry.
# Usage: test/scripts/sdk_variant_sources/run.sh (from the project root). Exit 0 = ok.
set -u
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
fail=0

# shellcheck source=/dev/null
source platform/scripts/build/build_sdk.sh < /dev/null

# Reports one case: name, expected exit code, expected whole output.
check()
{
  if [ "$rc" != "$2" ] || [ "$out" != "$3" ]; then
    echo "FAIL $1 (rc $rc): $out"; fail=1
  else
    echo "OK $1"
  fi
}

# Writes a copy of platformio.ini with the esp32 memory type $1 and the esp32s3 memory type $2 into $tmp.
write_inis()
{
  printf '[esp32s3_base]\nboard_build.arduino.memory_type = %s\n\n' "$2" > "$tmp/platformio.ini"
  printf '[esp32_classic_base]\nboard_build.arduino.memory_type = %s\n' "$1" >> "$tmp/platformio.ini"
}

out="$(check_variant_sources . 2>&1)"; rc=$?
check "real files match" 0 ""
write_inis qio_qspi qio_opi
out="$(check_variant_sources "$tmp" 2>&1)"; rc=$?
check "copies match" 0 ""
write_inis dio_qspi qio_opi
out="$(check_variant_sources "$tmp" 2>&1)"; rc=$?
check "esp32 memory type changed" 1 \
  "FAIL platformio.ini [esp32_classic_base] board_build.arduino.memory_type = 'dio_qspi', build_sdk.sh expects qio_qspi"
write_inis qio_qspi dio_opi
out="$(check_variant_sources "$tmp" 2>&1)"; rc=$?
check "esp32s3 memory type changed" 1 \
  "FAIL platformio.ini [esp32s3_base] board_build.arduino.memory_type = 'dio_opi', build_sdk.sh expects qio_opi"
exit "$fail"
