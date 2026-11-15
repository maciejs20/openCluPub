#!/bin/bash
# Self-test of the product's memory variant sources (project_config.SDK_VARIANT_SOURCES) as build_sdk.sh of the shared
# tree checks them before building. The tree's own self-test has only its fixture's esp32s3_base entry, so the kc868
# flash mode entry has its cases here (Z-927).
# Expected: the real ini files match; a kc868 env with another flash mode -> FAIL naming the entry; an esp32s3_base with
# another memory type -> FAIL naming the entry.
# Usage: test/scripts/sdk_variant_sources/run.sh (from the project root). Exit 0 = ok.
set -u
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
fail=0
readonly kKcIni=src/bsp/boards/kc868_a8/board.ini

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

# Writes a copy of the two ini files with the given flash mode $1 and memory type $2 into $tmp.
write_inis()
{
  mkdir -p "$tmp/$(dirname "$kKcIni")"
  printf '[esp32s3_base]\nboard_build.arduino.memory_type = %s\n' "$2" > "$tmp/platformio.ini"
  printf '[env:kc868a8-n4]\nboard_build.flash_mode = %s\n' "$1" > "$tmp/$kKcIni"
}

out="$(check_variant_sources . 2>&1)"; rc=$?
check "real files match" 0 ""
write_inis qio qio_opi
out="$(check_variant_sources "$tmp" 2>&1)"; rc=$?
check "copies match" 0 ""
write_inis dio qio_opi
out="$(check_variant_sources "$tmp" 2>&1)"; rc=$?
check "kc868 flash mode changed" 1 \
  "FAIL $kKcIni [env:kc868a8-n4] board_build.flash_mode = 'dio', build_sdk.sh expects qio"
write_inis qio dio_opi
out="$(check_variant_sources "$tmp" 2>&1)"; rc=$?
check "esp32s3 memory type changed" 1 \
  "FAIL platformio.ini [esp32s3_base] board_build.arduino.memory_type = 'dio_opi', build_sdk.sh expects qio_opi"
exit "$fail"
