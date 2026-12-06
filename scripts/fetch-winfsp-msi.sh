#!/usr/bin/env bash
# Downloads the unmodified WinFsp installer (redistributable under WinFsp's FLOSS exception) and its license.
# The SHA-256 below was recorded on first download (trust-on-first-use); winget's own hash check passed for the same file.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
D="$ROOT/third_party/winfsp-msi"
VER=2.2.26323
SHA=36ce01f9eedbbe6842b7fb4bedc79d7d4f71983e8aceb6877b46a07b331c7e19
mkdir -p "$D"
if [ ! -f "$D/winfsp-$VER.msi" ]; then
  curl -fsSL -o "$D/winfsp-$VER.msi" "https://github.com/winfsp/winfsp/releases/download/v2.2/winfsp-$VER.msi"
fi
echo "$SHA  $D/winfsp-$VER.msi" | shasum -a 256 -c -
[ -f "$D/WinFsp-License.txt" ] || curl -fsSL -o "$D/WinFsp-License.txt" https://raw.githubusercontent.com/winfsp/winfsp/master/License.txt
