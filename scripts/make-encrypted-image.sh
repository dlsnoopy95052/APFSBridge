#!/usr/bin/env bash
# Disposable image with one plain volume and one ENCRYPTED volume (throwaway test passphrase). No sudo.
# Output: build/testdata/test-enc.img, manifest-enc.sha256 (SECRET volume files)
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
OUT="$ROOT/build/testdata"; IMG="$OUT/test-enc.img"; PASS="apfsbridge-test-pw"
mkdir -p "$OUT"; rm -f "$IMG" "$IMG.dmg"
hdiutil create -size 1g -layout NONE -fs APFS -volname PLAIN -type UDIF "$IMG" >/dev/null
[ -f "$IMG.dmg" ] && mv "$IMG.dmg" "$IMG"
ATT=$(hdiutil attach -nobrowse -noverify "$IMG")
DEV=$(echo "$ATT" | awk 'NR==1{print $1}')
trap 'hdiutil detach "$DEV" -force >/dev/null 2>&1 || true' EXIT
CONT=$(diskutil info "$DEV" | awk -F': *' '/APFS Container Reference|Part of Whole/{print $2; exit}')
CONT=$(diskutil apfs list | awk -v d="$(basename "$DEV")" '/^\+-- Container/{c=$3} index($0,d){print c; exit}')
printf '%s' "$PASS" | diskutil apfs addVolume "$CONT" APFS SECRET -stdinpassphrase >/dev/null
sleep 2
MNT=/Volumes/SECRET
printf 'top secret' > "$MNT/secret.txt"; mkdir -p "$MNT/机密"; printf '机密内容' > "$MNT/机密/文件.txt"
sync
( cd "$MNT" && find . -type f ! -name '.*' ! -path '*/.fseventsd/*' -print0 | xargs -0 shasum -a 256 | sed 's|  \./|  SECRET/|' ) > "$OUT/manifest-enc.sha256"
echo "wrote $IMG (password: $PASS)"
