# STATUS

Last updated: 2026-12-06

## Phases

| Phase | State |
|---|---|
| 1 Research | Complete (docs/RESEARCH.md) |
| 2 Cross-compile environment | Complete |
| 3 macOS parsing prototype | Complete |
| 4 Minimal Windows CLI | **Code complete and cross-compiled; NOT runtime-tested on Windows** |
| 5 USB detection + mounting | **Code complete and cross-compiled; macOS-tested where portable; NOT runtime-tested on Windows** |
| 6 GUI | **Code complete and cross-compiled (`APFSBridge.exe`); NOT runtime-tested on Windows; never even rendered** |
| 7 Packaging | **NSIS installer built** (`scripts/build-installer.sh` -> build/installer/APFSBridge-Setup-0.1.0.exe, 4.4 MB). Silent install/uninstall tested on Windows both with WinFsp present and with WinFsp removed (bundled MSI installed it; image mount + write refusal verified from the installed build); in-place upgrade tested (0.1.0 -> 0.1.1 silent: ok; blocked while any APFSBridge program runs; downgrade refused in silent mode; same-version reinstall ok); **wizard UI and the interactive downgrade prompt never viewed; PATH option untested; unsigned** |
| 8 Windows test kit | Not started |

## Test results (kept strictly separate)

**[macOS-tested]** `scripts/test-macos.sh` -> 9/9 ctest pass (needs images from scripts/make-*.sh)
- 8 GB two-volume image: 11/11 files SHA-256 match (CJK, emoji, accented names; 4.83 GB file read past 4 GiB offsets).
- Core unit checks (34): SHA-256 vectors, UTF-8/16 incl. surrogates, path normalization, FILETIME, ReadOnlyFs behaviour.
- Device-layer checks (75): GPT parser on synthetic disks (512 and 4096-byte sectors, backup-header fallback, corrupt primary header/entries, both corrupt, MBR-only, blank, tiny, partition past end of disk); CRC32 vector; sector-aligning reader verified against a strict source that rejects unaligned reads (with a control proving the strict source really rejects); GPT image created by hdiutil (partition found, files read through strict 512- and 4096-aligned devices); simulated USB unplug (DeviceLost status, fail-fast afterwards, flag propagates through decorators).
- Capacity: our superblock reader matches `diskutil` exactly for VOL_ONE (13,443,072 B). Container free space is an approximation (capacity minus volume allocations).
- Encryption: an encrypted APFS volume is detected (locked) with and without libfsapfs; contents unreachable while locked; wrong password rejected; correct password reads files (incl. Chinese names).
- Read-only audit (`scripts/audit-readonly.sh`): source scan for write-capable APIs, verified to fail when a violation is injected.
- CLI: `info` (raw, GPT, encrypted), `version`, unknown command.
- NOT covered: compressed files (decmpfs), symlinks/hard links, snapshots, corrupt APFS metadata, concurrent reads, real USB hardware, 4Kn real disks, Fusion.

**[Windows-cross-compiled]** `scripts/build-windows.sh` -> PE32+ x86-64 `APFSBridge.exe` (GUI, Windows subsystem, manifest embedded), `apfsbridge-cli.exe`, `unit_tests.exe`, `test_devices.exe`, `verify_image.exe`, static, linking against libfsapfs + zlib. Imports only KERNEL32/ADVAPI32/UCRT; WinFsp is loaded at runtime. Compiled only, never executed.

**[Windows-runtime-tested]** (2026-12-06, Windows 11 build 26300, WinFsp 2.2, elevated SSH session, GPT disk *image* only, no real USB yet)
- unit_tests.exe 16/16 and test_devices.exe 30/30 pass; `info` parses the GPT image.
- `mount test-gpt.img --drive Z:` works; Explorer-level APIs list the volume; 3/3 files match the macOS SHA-256 manifest (incl. CJK name).
- Writes refused: create/mkdir/rename ("media is write protected"), append/delete/RW-open (access denied). `status` and `unmount` work in the same session.
- **Bug found and fixed**: WinFsp calls `Close` twice for one directory context during a rename; the old raw-pointer context double-freed and killed the mount (0xC0000374). Contexts are now opaque never-reused IDs; duplicate Close is logged and ignored (win/mount.cpp).
- **Real USB (2026-12-06)**: `list` finds the USB disk, GPT + APFS container, two encrypted volumes; GUI mounts them with password; Explorer browses and copies files; free space is correct.
- **Privilege split**: GUI/CLI run as the normal user (manifest asInvoker) so drive letters are visible in Explorer; raw disk reads go through `apfsbridge-helper.exe` (elevated, read/open-only protocol, pipe ACL = launching user, exits with parent). One UAC prompt on first disk access. Helper protocol smoke-tested against the real disk (bad magic, out-of-range drive, read past end, unknown op all rejected).
- **Bugs fixed**: (1) WinFsp shared one file context across handles (`UmFileContextIsUserContext2=0`), so closing one handle broke others: Explorer showed "location not available"/"handle is invalid" and rename crashed the mount. Now 1 (per-handle) plus never-reused context IDs. (2) Free space was always 0; now container-free and volume-used from our metadata reader (`volumeSpace`, macOS-tested).
- **Installer (silent mode, 2026-12-06)**: installs to Program Files\APFSBridge (GUI, helper, CLI, licenses), all-users Start Menu shortcuts, Apps & features entry, detects existing WinFsp and leaves it alone, optional PATH component (off by default; untested), uninstaller removes files/shortcuts/registry and does not remove WinFsp. WinFsp 2.2.26323 MSI is bundled unmodified under WinFsp's FLOSS exception (needs GPL project + copyright notice and repo link in UI/docs: About box, installer welcome page and finish link, THIRD_PARTY_NOTICES.txt).
- **Installer finish-page bug (found 2026-12-06, fixed in 0.1.2)**: "Start APFSBridge" launched the app from the elevated installer, so the GUI ran elevated, skipped the helper, and its drive letters were invisible to the normal Explorer ("Location is not available"). Now launched via explorer.exe (verified: elevated parent -> non-elevated GUI). The GUI also warns and offers to restart normally if it is ever elevated, and the CLI warns on `mount` when elevated (these two warning paths are untested on screen).
- **Disk size "?" / "0 B" bug fixed (unreleased)**: `IOCTL_DISK_GET_LENGTH_INFO` needs read access and fails for a normal user; now falls back to `IOCTL_DISK_GET_DRIVE_GEOMETRY_EX` (verified in a non-elevated session; elevated CLI `list --all` shows correct sizes; GUI display not yet viewed).
- Still untested: real USB / `\\.\PhysicalDriveN`, the GUI, `status`/`unmount` across separate sessions (drive letters were NOT visible from a different SSH session or after the mounting session ended), Explorer itself.

**Previously listed as untested, still true unless listed above:** Untested on Windows: the whole GUI (layout, DPI scaling, list/combo behaviour, UAC prompt from the manifest, device-change refresh, close-with-mounts flow, password field), WinFsp mounting, drive letters, `unmount`/`status` named events, physical drive enumeration (IOCTL queries), raw `\\.\PhysicalDriveN` reads and the sector-alignment layer against a real device, device-lost error-code mapping, the disconnect watchdog, Explorer behaviour of the security descriptor.

## Known gaps / risks

1. **Per-volume free space**: libfsapfs's `volume_get_size` is an unimplemented stub; we read `apfs_fs_alloc_count` ourselves (macOS-verified). Container "free" is approximate, and the Windows drive's Free figure uses it only if used space is known (otherwise 0).
2. **Security descriptor** (Everyone read/execute; SYSTEM/Admins full), `PersistentAcls=1`, 4096-byte reported sector size: untested against real Explorer.
3. **Symlinks** appear as ordinary files; no reparse-point handling. Snapshots are counted but not browsable.
4. **Raw disk reads on Windows** need an Administrator prompt; Windows may also hold exclusive state on disks it has partly mounted. Never validated on hardware. `mount` of a partition on a disk Windows cannot parse is the main use case.
5. **Disconnect handling**: watchdog polls every 1 s and unmounts; error-code classification (`isDeviceLostError`) is a best guess from Win32 docs. In-flight Explorer operations may show errors. Exit code 4 = device lost.
6. **Unmount with open files**: stopping the WinFsp dispatcher invalidates open handles; there is no "files in use" prompt yet.
7. `unmount`/`status` see only mounts started in the same Windows session (named events in the Local namespace); an elevated mount from a non-elevated prompt is the likely failure mode.
8. T2/hardware encryption and Fusion unsupported; password unlock uses libfsapfs (macOS-tested only with a software-encrypted volume).
9. libfsapfs tarball GPG signature not verified (no gpg); WinFsp header tarball hash is trust-on-first-use.
10. Our APFS metadata reader assumes a fixed-size-key omap tree and the first checkpoint descriptor area layout (contiguous); unusual containers report a warning and fall back to libfsapfs-only info.

11. **GUI**: no code path in `gui/main.cpp` or `win/session.cpp` has ever executed. Layout is hand-computed pixel math, never seen on a screen. Mount logic in `win/session.cpp` duplicates `cmdMount` in the CLI (both unverified); they should be merged once one is proven on Windows.
12. GUI mount runs on a worker thread that owns the device and WinFsp mount; unplug detection is the same 1 s poll as the CLI. The GUI also creates the CLI's named event so `apfsbridge status/unmount` should see GUI mounts (untested).
13. GUI requests Administrator (manifest `requireAdministrator`) for raw disk reads; there is no non-elevated fallback. By default only USB/removable disks are scanned; "Show all disks" lists internal disks (still read-only).
14. Password is entered in the main window (no modal dialog); it is wiped from the request buffer after use, but not from the Edit control's internal buffer beyond clearing its text.

## Still to write
README.md, BUILD.md, ARCHITECTURE.md, THIRD_PARTY_NOTICES.md, CHANGELOG.md, Windows testing instructions. (LICENSE = GPL-3.0 text, added.)
