#!/usr/bin/env bash
# Create a disposable GPT-partitioned APFS image (one APFS partition) with hdiutil. No sudo.
# Output: build/testdata/test-gpt.img + manifest-gpt.sha256
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
OUT="$ROOT/build/testdata"; IMG="$OUT/test-gpt.img"
mkdir -p "$OUT"; rm -f "$IMG" "$IMG.dmg"
hdiutil create -size 2g -layout GPTSPUD -fs APFS -volname GPT_VOL -type UDIF "$IMG" >/dev/null
[ -f "$IMG.dmg" ] && mv "$IMG.dmg" "$IMG"
ATT=$(hdiutil attach -nobrowse -noverify "$IMG")
DEV=$(echo "$ATT" | awk 'NR==1{print $1}')
trap 'hdiutil detach "$DEV" -force >/dev/null 2>&1 || true' EXIT
MNT=$(echo "$ATT" | grep -o '/Volumes/.*' | head -1)
mkdir -p "$MNT/文档" "$MNT/dir"
printf 'gpt hello' > "$MNT/hello.txt"
printf '你好 GPT' > "$MNT/文档/说明.txt"
head -c 3000000 /dev/urandom > "$MNT/dir/random.bin"
sync
( cd "$MNT" && find . -type f ! -name '.*' ! -path '*/.fseventsd/*' -print0 | xargs -0 shasum -a 256 | sed 's|  \./|  GPT_VOL/|' ) > "$OUT/manifest-gpt.sha256"
echo "wrote $IMG; $(wc -l < "$OUT/manifest-gpt.sha256") files"
