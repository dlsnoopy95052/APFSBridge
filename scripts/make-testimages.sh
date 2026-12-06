#!/usr/bin/env bash
# Create a disposable multi-volume APFS test image with hdiutil/diskutil (no sudo).
# Output: build/testdata/test.img (raw APFS container, no partition map) + manifest.sha256
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
OUT="$ROOT/build/testdata"; IMG="$OUT/test.img"
rm -rf "$OUT"; mkdir -p "$OUT"
hdiutil create -size 8g -layout NONE -fs APFS -volname VOL_ONE -type UDIF "$IMG.tmp" >/dev/null
mv "$IMG.tmp.dmg" "$IMG" 2>/dev/null || mv "$IMG.tmp" "$IMG"
ATT=$(hdiutil attach -nobrowse -noverify "$IMG" )
DEV=$(echo "$ATT" | awk 'NR==1{print $1}')
cleanup(){ hdiutil detach "$DEV" -force >/dev/null 2>&1 || true; }
trap cleanup EXIT
MNT1=$(echo "$ATT" | grep -o '/Volumes/.*' | head -1)
CONT=$(diskutil info "$DEV" | awk -F': *' '/APFS Physical Store|Part of Whole/{print $2}' | head -1)
CONTDISK=$(diskutil apfs list | awk -v d="$(basename "$DEV")" '/^\+-- Container/{c=$3} index($0,d){print c; exit}')
diskutil apfs addVolume "$CONTDISK" APFS VOL_TWO >/dev/null
MNT2=/Volumes/VOL_TWO
w(){ mkdir -p "$(dirname "$1")"; printf '%s' "$2" > "$1"; }
# Volume 1: dirs, Unicode, small/medium files, >4GB sparse file
w "$MNT1/hello.txt" "hello apfs"
w "$MNT1/docs/readme.md" "# readme"
w "$MNT1/docs/deep/er/est/file.txt" "deep"
w "$MNT1/中文目录/文件.txt" "你好，世界"
w "$MNT1/日本語/ファイル.txt" "こんにちは世界"
w "$MNT1/mixed/emoji_😀_é_ñ.txt" "unicode"
w "$MNT1/empty/.keep" ""
head -c 5000000 /dev/urandom > "$MNT1/random_5MB.bin"
dd if=/dev/urandom of="$MNT1/big_4.5GB.bin" bs=1m count=4 2>/dev/null          # sparse: random head...
dd if=/dev/urandom of="$MNT1/big_4.5GB.bin" bs=1m seek=4600 count=4 2>/dev/null # ...and tail past 4 GiB
# Volume 2
w "$MNT2/second.txt" "second volume"
w "$MNT2/日本/二つ目.txt" "二つ目のボリューム"
sync
( cd "$MNT1" && find . -type f ! -name '.*' ! -path '*/.fseventsd/*' -print0 | xargs -0 shasum -a 256 | sed 's|  \./|  VOL_ONE/|' ) > "$OUT/manifest.sha256"
( cd "$MNT2" && find . -type f ! -name '.*' ! -path '*/.fseventsd/*' -print0 | xargs -0 shasum -a 256 | sed 's|  \./|  VOL_TWO/|' ) >> "$OUT/manifest.sha256"
diskutil apfs list "$CONTDISK" > "$OUT/apfs-list.txt" || true
echo "manifest: $(wc -l < "$OUT/manifest.sha256") files"
