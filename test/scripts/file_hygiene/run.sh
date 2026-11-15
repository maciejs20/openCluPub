#!/bin/bash
# File hygiene convention test (testing.md §Convention-enforcing tests, core §7; Z-933 X-06): every tracked text file
# has LF line ends, no UTF-8 BOM and ends with a newline.  Binary files (git attribute -text by content) are skipped.
# Allow-list (kAllow, extended regex on the path): vendor captures under docs/non-free/ kept byte for byte, the CRLF
# Lua fixtures of test_static_engine (real exported input; the engine must read CRLF), the RTF capture log and the
# unchanged third-party font licences.  Size limit: not checked (the project has no size limit value yet).
# Usage: test/scripts/file_hygiene/run.sh (from the project root).  Exit 0 = clean, 1 = findings, 2 = wrong directory.
set -u
kAllow='^(docs/non-free/|test/native/clu/test_static_script/kc868_board_(main|om)\.lua$'
kAllow+='|docs/tf-bus/seria5/log\.txt\.rtf$|assets/fonts/[^/]+\.txt$)'
readonly kAllow

if [ ! -f platformio.ini ]; then
  echo "run from the project root" >&2
  exit 2
fi

fail=0
# Prints one finding and marks the run failed.  $1 = path, $2 = reason.
finding()
{
  echo "FAIL $1: $2"
  fail=1
}

count=0
while IFS=$'\t' read -r info path; do
  tree_eol="${info%% *}"
  [ "$tree_eol" = "w/-text" ] && continue
  [[ "$path" =~ $kAllow ]] && continue
  [ -f "$path" ] || continue
  count=$((count + 1))
  case "$tree_eol" in
    w/crlf | w/mixed) finding "$path" "CRLF line ends" ;;
  esac
  if [ "$(head -c 3 "$path" | od -An -tx1 | tr -d ' \n')" = "efbbbf" ]; then
    finding "$path" "UTF-8 BOM"
  fi
  if [ -s "$path" ] && [ -n "$(tail -c 1 "$path" | tr -d '\n')" ]; then
    finding "$path" "no final newline"
  fi
done < <(git ls-files --eol | sed -E 's/^i\/[^ ]+ +(w\/[^ ]*) +attr\/[^\t]*\t/\1\t/')

echo "$count text files checked, $([ "$fail" = 0 ] && echo 0 || echo some) with findings"
exit "$fail"
