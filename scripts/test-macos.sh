#!/usr/bin/env bash
# macOS tests: build natively, make test images if missing, run ctest.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
[ -f "$ROOT/third_party/install/native/lib/libfsapfs.a" ] || "$ROOT/scripts/build-deps.sh" native
[ -f "$ROOT/build/testdata/test.img" ] || "$ROOT/scripts/make-testimages.sh"
[ -f "$ROOT/build/testdata/test-gpt.img" ] || "$ROOT/scripts/make-gpt-image.sh"
[ -f "$ROOT/build/testdata/test-enc.img" ] || "$ROOT/scripts/make-encrypted-image.sh"
cmake -S "$ROOT" -B "$ROOT/build/native-cmake" -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build "$ROOT/build/native-cmake"
ctest --test-dir "$ROOT/build/native-cmake" --output-on-failure
