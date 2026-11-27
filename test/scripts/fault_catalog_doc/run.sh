#!/bin/bash
# Self-test of scripts/gen/fault_catalog_doc.py: on the fixture catalogue (two groups in reverse file order) it checks
# that --check fails on a stale table and writes nothing, that a run writes exactly expected.md (kGroups order, need
# names), that a second run and --check then pass without a change, that missing markers fail and a missing file is a
# usage error; then --check on the real catalogue and docs/architektura.md.
# Usage: bash test/scripts/fault_catalog_doc/run.sh   (from the project root)
# Log: none (output is short).  Exit codes: 0 all pass, 1 a case failed, 2 wrong directory.
set -u

readonly kDir=test/scripts/fault_catalog_doc
readonly kGen=scripts/gen/fault_catalog_doc.py

if [ ! -f platformio.ini ] || [ ! -d "$kDir" ]; then
  echo "run from the project root" >&2
  exit 2
fi
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
status=0

# Prints OK or FAIL for case $1 from condition result $2 (0 = pass) and records a failure.
result()
{
  if [ "$2" -eq 0 ]; then
    echo "OK $1"
  else
    echo "FAIL $1"
    status=1
  fi
}

cp "$kDir/fixtures/stale.md" "$work/doc.md"
python3 "$kGen" --header "$kDir/fixtures/catalog.h" --doc "$work/doc.md" --check > /dev/null
rc=$?
cmp -s "$work/doc.md" "$kDir/fixtures/stale.md"
result "stale table: --check exits 1 and writes nothing" $(( rc != 1 || $? != 0 ))

python3 "$kGen" --header "$kDir/fixtures/catalog.h" --doc "$work/doc.md" > /dev/null
rc=$?
cmp -s "$work/doc.md" "$kDir/fixtures/expected.md"
result "a run writes the table in catalogue order" $(( rc != 0 || $? != 0 ))

before="$(stat -c %y "$work/doc.md")"
python3 "$kGen" --header "$kDir/fixtures/catalog.h" --doc "$work/doc.md" > /dev/null
rc=$?
after="$(stat -c %y "$work/doc.md")"
[ "$rc" -eq 0 ] && [ "$before" = "$after" ]
result "a current table is not rewritten" $?

python3 "$kGen" --header "$kDir/fixtures/catalog.h" --doc "$work/doc.md" --check > /dev/null
result "--check passes on a current table" $?

cp "$kDir/fixtures/no_markers.md" "$work/none.md"
python3 "$kGen" --header "$kDir/fixtures/catalog.h" --doc "$work/none.md" > /dev/null
result "missing markers exit 1" $(( $? != 1 ))

python3 "$kGen" --header "$work/absent.h" --doc "$work/doc.md" > /dev/null 2>&1
result "a missing file exits 2" $(( $? != 2 ))

python3 "$kGen" --check > /dev/null
result "the real table in docs/architektura.md is current" $?

exit "$status"
