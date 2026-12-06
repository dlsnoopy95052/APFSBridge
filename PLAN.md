# APFSBridge Development Plan

Read-only APFS mounting on Windows 10/11 x64. All code is built on Intel macOS with MinGW-w64.
Decisions: **libfsapfs** (parsing) + **WinFsp** (filesystem) + C/C++ + Win32 GUI + CMake/Ninja. See docs/RESEARCH.md.

## Phases and exit criteria

1. **Research**: done. Output: docs/RESEARCH.md.
2. **Cross-compile environment**: MacPorts script (needs user approval to run `sudo port`), toolchain file, fetch and build libfsapfs for macOS (native) and MinGW (static). Exit: both libs build via one script; sha256 of the pinned tarball is recorded.
3. **APFS parsing prototype on macOS**: small C++ core (`core/`) wrapping libfsapfs: container open, volume enumeration, tree walk, read. Test images from hdiutil (multi-dir, CJK names, >4 GB sparse file, 2+ volumes). Exit: SHA-256 of every file matches the source.
4. **Minimal Windows CLI**: `apfsbridge-cli.exe mount image.img X:` through WinFsp, read-only. Exit: cross-compiles; core logic tested on macOS through a filesystem-ops abstraction.
5. **USB detection + mounting**: enumerate physical drives (IOCTL, GPT parsing, APFS GUID `7C3457EF-0000-11AA-AA11-00306543ECAC`), read-only bfio handle, drive-letter picker, safe unmount, disconnect handling, encrypted-volume detection, logging. GPT parsing is unit-tested on macOS with synthetic disks.
6. **Win32 GUI**: list, info, drive letter combo, Refresh/Mount/Unmount, read-only indicator, log viewer.
7. **Packaging**: zip, NSIS installer (WinFsp prerequisite check).
8. **Windows verification kit**: docs/WINDOWS_TESTING.md plus PowerShell integration scripts. Not run here.

## Principles

- Read-only everywhere: `GENERIC_READ` handle, `ReadOnlyVolume=1`, all write callbacks return `STATUS_MEDIA_WRITE_PROTECTED`.
- Core logic is platform-neutral so it is testable on macOS. The Windows-only part is a thin layer (WinFsp, device IOCTLs, GUI).
- Results labels: **[macOS-tested]**, **[Windows-cross-compiled]**, **[Windows-runtime-tested]**. The last stays empty until someone runs it on Windows.
- Ask before any `sudo` / system install.

## Proposed layout

```
core/      portable C++: GPT parser, APFS wrapper (libfsapfs), path/Unicode helpers
win/       WinFsp adapter, physical-disk enumeration, mount manager
cli/       apfsbridge-cli
gui/       APFSBridge.exe (Win32)
third_party/ pinned tarballs + build output (git-ignored)
scripts/   setup-macports.sh, build-deps.sh, build-windows.sh, test-macos.sh, make-testimages.sh
tests/     unit + integration (macOS) ; tests/windows (future)
docs/, installer/
```
