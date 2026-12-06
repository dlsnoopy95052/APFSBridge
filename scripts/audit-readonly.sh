#!/usr/bin/env bash
# Static guard for the "strictly read-only" requirement: fails if any source that touches disks/images
# contains an API usage that could open for write, write, or send a mutating IOCTL.
# core/log.cpp is exempt (it only appends to the user's log file, never to a disk or image).
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"; cd "$ROOT"
FILES=$(ls core/*.cpp core/*.hpp win/*.cpp win/*.hpp cli/*.cpp gui/*.cpp gui/*.hpp 2>/dev/null | grep -v 'core/log\.' || true)
PATTERN='GENERIC_WRITE|GENERIC_ALL|FILE_WRITE_DATA|FILE_APPEND_DATA|O_WRONLY|O_RDWR|O_CREAT|O_TRUNC|\bWriteFile\b|\bpwrite\b|\bwrite\(|FSCTL_LOCK_VOLUME|FSCTL_DISMOUNT_VOLUME|IOCTL_DISK_SET_|IOCTL_DISK_FORMAT|IOCTL_DISK_CREATE_DISK|IOCTL_DISK_DELETE|IOCTL_DISK_GROW|FSCTL_ALLOW_EXTENDED_DASD_IO|FSCTL_SET_|LIBFSAPFS_OPEN_WRITE|LIBFSAPFS_OPEN_READ_WRITE|LIBBFIO_OPEN_WRITE|"w\+?b?"|"r\+'
bad=$(grep -n -E "$PATTERN" $FILES | grep -v '^\S*:[0-9]*:\s*//' || true)
if [ -n "$bad" ]; then echo "READ-ONLY AUDIT FAILED:"; echo "$bad"; exit 1; fi
# Positive checks: the raw open paths request read access only.
grep -q 'GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE' core/blocksource.cpp || { echo "audit: expected GENERIC_READ open not found"; exit 1; }
grep -q 'O_RDONLY' core/blocksource.cpp || { echo "audit: expected O_RDONLY open not found"; exit 1; }
grep -q 'ReadOnlyVolume = 1' win/mount.cpp || { echo "audit: ReadOnlyVolume flag not set"; exit 1; }
echo "read-only audit passed ($(echo "$FILES" | wc -w | tr -d ' ') files scanned)"
