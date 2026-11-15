#!/bin/bash
# Self-test of .claude/skills/openclu-coding/verify.sh and its check_comments.awk (scripts.md §Self-tests,
# Z-933 X-11) on two fixtures: good.cpp passes (exit 0, no finding); bad.cpp gives exactly the purpose, placeholder
# (a to-do marker without Z-nn), function-comment and line-length errors (exit 1).  The "new-line-*" lines depend on
# the merge base with main (new on a branch, old after the merge) and are left out of the comparison.
# Usage: test/scripts/verify/run.sh (from the project root).  Exit 0 = ok, 1 = a case failed, 2 = wrong directory.
set -u
readonly kVerify=.claude/skills/openclu-coding/verify.sh
readonly kFix=test/scripts/verify/fixtures
# The marker word of bad.cpp, split so this file does not trip the same check.
readonly kMarker="TO""DO"

if [ ! -f platformio.ini ]; then
  echo "run from the project root" >&2
  exit 2
fi

fail=0
# Compares one case.  $1 = name, $2 = expected exit code, $3 = actual exit code, $4 = expected text, $5 = actual text.
check()
{
  if [ "$2" != "$3" ] || [ "$4" != "$5" ]; then
    printf 'FAIL %s (rc %s, want %s)\n--- want\n%s\n--- got\n%s\n' "$1" "$3" "$2" "$4" "$5"
    fail=1
  else
    echo "OK $1"
  fi
}

# Runs verify.sh on one fixture and keeps its findings without the base-dependent "new-" lines.
run_verify()
{
  out="$(bash "$kVerify" "$1" 2>&1)"
  rc=$?
  out="$(grep -E '^(ERROR|REVIEW|verify:)' <<< "$out" | grep -v '\[new-')"
}

run_verify "$kFix/good.cpp"
check "good file passes" 0 "$rc" "verify: files 1, ERROR 0, REVIEW 0" "$out"

run_verify "$kFix/bad.cpp"
want="ERROR [purpose] $kFix/bad.cpp: no file-purpose comment at the top
ERROR [placeholder] $kFix/bad.cpp:6:// $kMarker make it faster
ERROR [function-comment] $kFix/bad.cpp:1: int add(int a, int b)
ERROR [line-length] $kFix/bad.cpp:3: 129 chars"
got_body="$(grep -v '^verify:' <<< "$out")"
check "bad file findings" 1 "$rc" "$want" "$got_body"

exit "$fail"
