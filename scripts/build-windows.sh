#!/usr/bin/env bash
# Cross-compile Windows x64 binaries on macOS. Output: build/windows/
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
[ -f "$ROOT/third_party/install/windows/lib/libfsapfs.a" ] || "$ROOT/scripts/build-deps.sh" windows
cmake -S "$ROOT" -B "$ROOT/build/windows" -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_TOOLCHAIN_FILE="$ROOT/cmake/mingw-w64-x86_64.cmake"
cmake --build "$ROOT/build/windows"
