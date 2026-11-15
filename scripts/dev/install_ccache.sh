#!/bin/bash
# Installs the pinned ccache release binary into ~/.local/bin when no ccache is found (PATH, then ~/.local/bin), for
# the compiler cache of the firmware builds (platform/scripts/build/ccache_setup.py). No root needed. The release
# archive is
# checked against its pinned SHA-256 before anything is installed; the binary is written as a temp file and renamed.
# Usage (from the project root):
#   scripts/dev/install_ccache.sh           install when missing; prints the ccache in use
# Environment (self-test only): OPENCLU_CCACHE_URL (archive URL, default the pinned release), OPENCLU_CCACHE_SHA256
# (expected digest, default the pinned one), OPENCLU_CCACHE_BIN_DIR (default ~/.local/bin), OPENCLU_CCACHE_NO_PATH=1
# (ignore a ccache on PATH).
# Log: /tmp/panel-install-ccache.log (download and unpack output).
# Exit codes: 0 ccache present or installed, 1 download, checksum or unpack failed, 2 usage error, wrong directory,
# missing tool, unsupported system or lock busy.
set -u

# The variables were renamed in 0.12.0 (Z-934); an old name alone would be ignored silently, so it stops the script.
for old in PANEL_CCACHE_URL PANEL_CCACHE_SHA256 PANEL_CCACHE_BIN_DIR PANEL_CCACHE_NO_PATH; do
  if [ -n "${!old+x}" ]; then
    echo "install_ccache.sh: $old was renamed to OPENCLU_${old#PANEL_}" >&2
    exit 2
  fi
done

# ccache 4.12.1 (released 2025-10-01); digests = the GitHub release asset digests of v4.12.1.
readonly kVersion=4.12.1
readonly kBaseUrl="https://github.com/ccache/ccache/releases/download/v${kVersion}"
readonly kSha_x86_64=742e6a6e17c0a060046874eece2949b221c228e1119698a4c6e0b096cbc87152
readonly kSha_aarch64=05d349e8f14aebecce13102e803a441b7466b91c01b943bb744ad1db754434e0
readonly kLog=/tmp/panel-install-ccache.log
readonly kBinDir="${OPENCLU_CCACHE_BIN_DIR:-$HOME/.local/bin}"
# Download limits: the archive is about 1 MB; a stalled connection must not hang the script.
readonly kConnectTimeout=15
readonly kMaxTime=300
readonly kUsage="usage: scripts/dev/install_ccache.sh"

# Prints the usage line to stderr and exits 2.
usage_exit()
{
  echo "$kUsage" >&2
  exit 2
}

# Prints the ccache already usable (PATH unless OPENCLU_CCACHE_NO_PATH=1, then the bin dir); empty when none.
present()
{
  if [ "${OPENCLU_CCACHE_NO_PATH:-0}" != 1 ] && command -v ccache >/dev/null 2>&1; then
    command -v ccache
  elif [ -x "$kBinDir/ccache" ]; then
    echo "$kBinDir/ccache"
  fi
}

# Prints "<archive name> <sha256>" of this machine's release asset; exits 2 on an unsupported system.
asset()
{
  local os arch
  os="$(uname -s)"; arch="$(uname -m)"
  if [ "$os" != Linux ]; then
    echo "FAIL unsupported system $os: install ccache with the package manager (macOS: brew install ccache)" >&2
    exit 2
  fi
  case "$arch" in
    x86_64) echo "ccache-${kVersion}-linux-x86_64.tar.xz $kSha_x86_64" ;;
    aarch64|arm64) echo "ccache-${kVersion}-linux-aarch64.tar.xz $kSha_aarch64" ;;
    *) echo "FAIL unsupported architecture $arch: install ccache with the package manager" >&2; exit 2 ;;
  esac
}

# Exits 2 naming the first tool of the arguments that is missing.
need_tools()
{
  local t
  for t in "$@"; do
    command -v "$t" >/dev/null 2>&1 || { echo "FAIL missing tool: $t" >&2; exit 2; }
  done
}

[ $# -eq 0 ] || usage_exit
[ -f platformio.ini ] || { echo "FAIL run from the project root (no platformio.ini)" >&2; exit 2; }

found="$(present)"
if [ -n "$found" ]; then
  echo "OK    ccache present: $found ($("$found" --version 2>/dev/null | head -1))"
  exit 0
fi

need_tools curl sha256sum tar xz flock
pair="$(asset)" || exit 2
read -r name sha <<< "$pair"
url="${OPENCLU_CCACHE_URL:-$kBaseUrl/$name}"
want="${OPENCLU_CCACHE_SHA256:-$sha}"

mkdir -p "$kBinDir" || { echo "FAIL cannot create $kBinDir" >&2; exit 2; }
exec 9>"$kBinDir/.install_ccache.lock"
flock -n 9 || { echo "FAIL another install_ccache.sh runs" >&2; exit 2; }

tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
: > "$kLog"
if ! curl -fsSL --connect-timeout "$kConnectTimeout" --max-time "$kMaxTime" -o "$tmp/archive" "$url" >>"$kLog" 2>&1
then
  echo "FAIL download $url ($kLog)"
  exit 1
fi
got="$(sha256sum "$tmp/archive" | cut -d' ' -f1)"
if [ "$got" != "$want" ]; then
  echo "FAIL checksum of $url: $got, expected $want (nothing installed)"
  exit 1
fi
mkdir "$tmp/x"
if ! tar -xJf "$tmp/archive" -C "$tmp/x" >>"$kLog" 2>&1; then
  echo "FAIL unpack $url ($kLog)"
  exit 1
fi
bin="$(find "$tmp/x" -type f -name ccache -perm -u+x | head -1)"
if [ -z "$bin" ]; then
  echo "FAIL no ccache binary in $url"
  exit 1
fi
tmp_bin="$kBinDir/ccache.tmp"
if ! { cp "$bin" "$tmp_bin" && chmod 755 "$tmp_bin" && mv "$tmp_bin" "$kBinDir/ccache"; }; then
  echo "FAIL cannot write $kBinDir/ccache"
  exit 1
fi
echo "OK    ccache installed: $kBinDir/ccache ($("$kBinDir/ccache" --version 2>/dev/null | head -1), sha256 $got)"
exit 0
