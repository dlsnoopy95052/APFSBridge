#!/usr/bin/env bash
# Checks required MacPorts packages and prints (or, with --install, runs) the sudo install command.
# It never runs sudo unless you pass --install.
set -euo pipefail
REQUIRED=(cmake ninja pkgconfig x86_64-w64-mingw32-gcc x86_64-w64-mingw32-binutils
          x86_64-w64-mingw32-crt x86_64-w64-mingw32-headers x86_64-w64-mingw32-winpthreads)
OPTIONAL=(nsis wine-stable)   # nsis: installer (Phase 7); wine: optional smoke tests
missing=()
for p in "${REQUIRED[@]}" "${OPTIONAL[@]}"; do
  port installed "$p" 2>/dev/null | grep -q '(active)' && echo "ok       $p" || { echo "MISSING  $p"; missing+=("$p"); }
done
[ ${#missing[@]} -eq 0 ] && exit 0
echo; echo "Install with: sudo port install ${missing[*]}"
if [ "${1:-}" = --install ]; then sudo port install "${missing[@]}"; fi
