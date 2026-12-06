#!/usr/bin/env bash
# Vendors WinFsp's public headers (GPLv3 + FLOSS exception) into third_party/winfsp/ for compile-time use only.
# At runtime APFSBridge loads the user-installed winfsp-x64.dll; nothing from WinFsp is bundled.
# NOTE: the SHA-256 below was recorded on first download (trust-on-first-use); GitHub tag archives are
# generally but not contractually byte-stable. If it ever changes, verify the headers by diff before updating.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
VER=2.2; TAR="winfsp-v$VER.tar.gz"
SHA=33f080ed987c1b4e13d5c5cb11fe9f432d503de46e481bdb220822ed3c1e9f4c
DL="$ROOT/third_party/dl"; DEST="$ROOT/third_party/winfsp"
mkdir -p "$DL"
[ -f "$DL/$TAR" ] || curl -fsSL -o "$DL/$TAR" "https://github.com/winfsp/winfsp/archive/refs/tags/v$VER.tar.gz"
echo "$SHA  $DL/$TAR" | shasum -a 256 -c -
rm -rf "$DEST"; mkdir -p "$DEST"
tar -xzf "$DL/$TAR" -C "$DEST" --strip-components=1 "winfsp-$VER/inc/winfsp" "winfsp-$VER/License.txt"
echo "WinFsp $VER headers -> $DEST/inc"
