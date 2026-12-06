#!/usr/bin/env bash
# Build libfsapfs for macOS (native, for tests) and Windows x64 (MinGW-w64 cross). No sudo needed.
# Usage: scripts/build-deps.sh [native|windows|all]
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
VER=20261030
TARBALL="libfsapfs-experimental-$VER.tar.gz"
SHA256=c727d23197af3f2c9e39618545c4719366633a666725b83be2a3214a48a11df5
DL="$ROOT/third_party/dl"; SRC="$ROOT/third_party/src"; OUT="$ROOT/third_party/install"
JOBS=$(sysctl -n hw.ncpu 2>/dev/null || echo 4)
mkdir -p "$DL" "$SRC" "$OUT"

if [ ! -f "$DL/$TARBALL" ]; then
  curl -fsSL -o "$DL/$TARBALL" "https://github.com/libyal/libfsapfs/releases/download/$VER/$TARBALL"
fi
echo "$SHA256  $DL/$TARBALL" | shasum -a 256 -c -

ZVER=1.3.1; ZTAR="zlib-$ZVER.tar.gz"
ZSHA=9a93b2b7dfdac77ceba5a558a580e74667dd6fede4585b91eefb60f03b72df23
build_zlib_windows() {
  [ -f "$DL/$ZTAR" ] || curl -fsSL -o "$DL/$ZTAR" "https://github.com/madler/zlib/releases/download/v$ZVER/$ZTAR"
  echo "$ZSHA  $DL/$ZTAR" | shasum -a 256 -c -
  local b="$SRC/zlib-windows"; rm -rf "$b"; mkdir -p "$b"
  tar -xzf "$DL/$ZTAR" -C "$b" --strip-components=1
  ( cd "$b"
    CHOST=x86_64-w64-mingw32 CC=x86_64-w64-mingw32-gcc AR=x86_64-w64-mingw32-ar RANLIB=x86_64-w64-mingw32-ranlib \
      ./configure --static --prefix="$OUT/zlib-windows" >configure.log 2>&1
    make -j"$JOBS" libz.a >make.log 2>&1; make install >install.log 2>&1 )
  echo "built zlib -> $OUT/zlib-windows"
}

build() { # name, configure-args...
  local name=$1; shift
  local bdir="$SRC/$name"
  rm -rf "$bdir"; mkdir -p "$bdir"
  tar -xzf "$DL/$TARBALL" -C "$bdir" --strip-components=1
  ( cd "$bdir"
    ./configure --prefix="$OUT/$name" --enable-static --disable-shared \
      --disable-python --disable-nls --without-openssl --without-libfuse "$@" >configure.log 2>&1 || { tail -30 configure.log; exit 1; }
    make -j"$JOBS" >make.log 2>&1 || { tail -30 make.log; exit 1; }
    make install >install.log 2>&1 )
  echo "built $name -> $OUT/$name"
}

what=${1:-all}
if [ "$what" = native ] || [ "$what" = all ]; then build native; fi
if [ "$what" = windows ] || [ "$what" = all ]; then
  build_zlib_windows
  # libfsapfs needs zlib's uncompress() for decmpfs/ZLIB-compressed files.
  build windows --host=x86_64-w64-mingw32 --enable-winapi \
    --with-zlib="$OUT/zlib-windows" CPPFLAGS="-I$OUT/zlib-windows/include" LDFLAGS="-L$OUT/zlib-windows/lib"
fi
