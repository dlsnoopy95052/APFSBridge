#!/usr/bin/env bash
# Builds build/installer/APFSBridge-Setup-<version>.exe (needs makensis: sudo port install nsis).
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
VERSION="$(sed -n 's/^project(APFSBridge VERSION \([0-9.]*\).*/\1/p' "$ROOT/CMakeLists.txt")"
"$ROOT/scripts/build-windows.sh"
"$ROOT/scripts/fetch-winfsp-msi.sh"
mkdir -p "$ROOT/build/installer"
OUT="$ROOT/build/installer/APFSBridge-Setup-$VERSION.exe"
makensis -V2 -DVERSION="$VERSION" -DBUILD_DIR="$ROOT/build/windows" -DROOT_DIR="$ROOT" -DOUT_FILE="$OUT" "$ROOT/installer/APFSBridge.nsi"
ls -l "$OUT"; shasum -a 256 "$OUT"
