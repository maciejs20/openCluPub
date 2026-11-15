#!/bin/bash
# Self-test of scripts/dev/install_ccache.sh with a fake release archive (file:// URL) in a temp dir, no network.
# Expected: unknown option -> exit 2; outside the project root -> exit 2; ccache already in the bin dir -> exit 0
# "present", nothing downloaded; wrong checksum -> exit 1, nothing installed; missing archive -> exit 1; archive
# without a ccache binary -> exit 1; good archive -> exit 0, executable bin dir/ccache, no temp file left; second run
# -> exit 0 "present".
# Usage: test/scripts/install_ccache/run.sh (from the project root). Exit 0 = ok.
set -u
dir="$(cd "$(dirname "$0")" && pwd)"
readonly kScript="$dir/../../../scripts/dev/install_ccache.sh"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
proj="$tmp/proj"
bindir="$tmp/bin"
fail=0

# Runs the script in the fake project with archive URL $1, digest $2 and the remaining args; sets out and rc.
run()
{
  local url="$1" sha="$2"; shift 2
  out="$(cd "$proj" && OPENCLU_CCACHE_URL="$url" OPENCLU_CCACHE_SHA256="$sha" OPENCLU_CCACHE_BIN_DIR="$bindir" \
    OPENCLU_CCACHE_NO_PATH=1 bash "$kScript" "$@" 2>&1)"; rc=$?
}

# Reports one case: name, expected exit code, expected text in the output (fixed string).
check()
{
  local name="$1" want="$2" text="$3"
  if [ "$rc" != "$want" ] || ! grep -qF -- "$text" <<< "$out"; then
    echo "FAIL $name (rc $rc)"; echo "$out"; fail=1
  else echo "ok   $name"; fi
}

# Reports one condition: name, then the test command.
check_cond()
{
  local name="$1"; shift
  if "$@"; then echo "ok   $name"; else echo "FAIL $name"; fail=1; fi
}

# Fake releases: a ccache that prints a version line, packed like the real one; an archive without it.
mkdir -p "$proj" "$tmp/rel/ccache-9.9-linux/" "$tmp/empty/ccache-9.9-linux/doc"
touch "$proj/platformio.ini"
printf '#!/bin/sh\necho "ccache version 9.9"\n' > "$tmp/rel/ccache-9.9-linux/ccache"
chmod 755 "$tmp/rel/ccache-9.9-linux/ccache"
tar -cJf "$tmp/good.tar.xz" -C "$tmp/rel" ccache-9.9-linux
tar -cJf "$tmp/nobin.tar.xz" -C "$tmp/empty" ccache-9.9-linux
good_sha="$(sha256sum "$tmp/good.tar.xz" | cut -d' ' -f1)"
nobin_sha="$(sha256sum "$tmp/nobin.tar.xz" | cut -d' ' -f1)"

run "file://$tmp/good.tar.xz" "$good_sha" --bad
check "unknown option" 2 "usage:"

out="$(cd "$tmp" && OPENCLU_CCACHE_BIN_DIR="$bindir" OPENCLU_CCACHE_NO_PATH=1 bash "$kScript" 2>&1)"; rc=$?
check "wrong directory" 2 "no platformio.ini"

out="$(cd "$proj" && PANEL_CCACHE_BIN_DIR="$bindir" bash "$kScript" 2>&1)"; rc=$?
check "old variable name" 2 "PANEL_CCACHE_BIN_DIR was renamed to OPENCLU_CCACHE_BIN_DIR"

run "file://$tmp/good.tar.xz" 0000
check "wrong checksum" 1 "FAIL checksum"
check_cond "nothing installed after bad checksum" test ! -e "$bindir/ccache"

run "file://$tmp/missing.tar.xz" "$good_sha"
check "missing archive" 1 "FAIL download"

run "file://$tmp/nobin.tar.xz" "$nobin_sha"
check "archive without binary" 1 "FAIL no ccache binary"
check_cond "nothing installed without binary" test ! -e "$bindir/ccache"

run "file://$tmp/good.tar.xz" "$good_sha"
check "install" 0 "OK    ccache installed: $bindir/ccache (ccache version 9.9, sha256 $good_sha)"
check_cond "installed executable" test -x "$bindir/ccache"
check_cond "no temp file left" test ! -e "$bindir/ccache.tmp"

run "file://$tmp/missing.tar.xz" "$good_sha"
check "second run present" 0 "OK    ccache present: $bindir/ccache (ccache version 9.9)"

if [ "$fail" = 0 ]; then echo "install_ccache: all cases ok"; fi
exit "$fail"
