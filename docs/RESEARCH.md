# Phase 1 Research: APFS libraries and Windows filesystem frameworks

Research date: 2026-12-05. Sources: upstream git repositories cloned and inspected,
GitHub API metadata, MacPorts queries on the dev machine. Nothing here was run on Windows.

## Dev machine (inspected)

| Item | Result |
|---|---|
| Host | macOS 14.8.9, x86_64 (Intel) |
| MacPorts | 2.12.7 |
| Already installed | cmake 3.31.12, ninja 1.13.2, pkgconfig, x86_64-w64-mingw32 gcc/g++ 16.2.0, binutils 2.47, crt/headers/winpthreads 14.0.0 |
| Available, not installed | nsis 3.12 (installer), wine-stable 11.0 (optional smoke tests), autoconf 2.73, automake 1.20 |
| Not in MacPorts | libfsapfs (must be built from the upstream tarball) |
| Disk | 939 GiB free on /Volumes/Apps |

## APFS parsing library: libfsapfs (libyal)

- Repo: github.com/libyal/libfsapfs, last push 2026-12-04, latest release `20261030` (experimental tarball with signature).
- License: LGPL-3.0-or-later. Dynamic or static linking is allowed if the app stays GPLv3-compatible and relinking is possible.
- Read-only by design. The API has no write path.
- Supports APFS v2, LZFSE/LZVN/ZLIB/raw decmpfs compression, extended attributes, and **encryption** (password/recovery key; not T2).
- Does NOT support: APFS v1, Fusion drives, snapshots (listing is exposed, mounting is not), T2 encryption, LZBitmap/"uncompressed" decmpfs types.
- Release tarball ships a pre-generated `configure` and bundles all libyal sub-libraries (libcerror, libbfio, ...), so no autotools are required. Optional deps: zlib, OpenSSL (libcaes can use built-in AES).
- Supports `--host=x86_64-w64-mingw32 --enable-winapi`, so cross-compiling on macOS is realistic. Not yet verified.
- Windows file handles via libbfio: physical-drive access (`\\.\PhysicalDriveN`) is supported by libcfile, but we will supply our own read-only bfio handle (`CreateFileW` with `GENERIC_READ`, `FILE_SHARE_READ|WRITE`) for sector alignment and disconnect handling.

## Can `fsapfsmount` be cross-compiled for Windows as-is?

`fsapfstools/mount_dokan.c` exists, but:
- It targets the **Dokan** API through a legacy build path (`builddokan.ps1`, MSBuild) written around Dokan 0.x/1.x.
- It mounts a single volume, takes an image-file path or `\\.\PhysicalDriveN` plus offset, and has no USB or GPT discovery, drive-letter selection, or multi-volume UX.
- Its read-only enforcement is a per-callback `STATUS_MEDIA_WRITE_PROTECTED`; adequate, but we want the mount flag set too.

**Decision:** do not ship fsapfsmount. Use libfsapfs as a library and write our own thin filesystem layer. `mount_dokan.c` and `mount_file_entry.c` are useful references for path handling and error mapping.

## Windows filesystem framework: WinFsp vs Dokan

| | WinFsp (v2.2, 2026-11) | Dokan (v2.3.1, 2025-09) |
|---|---|---|
| License | GPLv3 + FLOSS exception (link to winfsp-x64.dll; distribute unmodified installer; FLOSS-licensed only; must show WinFsp copyright notice and repo link in UI/docs) | Library LGPL, driver MIT |
| Maintenance | very active | active, slower |
| Cross-compile on macOS | **Verified**: `winfsp/winfsp.h` compiles with x86_64-w64-mingw32-gcc (warnings only). `FspLoad()` is inline and loads the DLL at runtime, so **no import library or Windows SDK is needed**. | Headers are MSVC-oriented; libs built via MSBuild; would need our own import lib. |
| Read-only mount | `VolumeParams.ReadOnlyVolume = 1`: the kernel rejects writes before they reach us | `DOKAN_OPTION_WRITE_PROTECT` |
| Drive letter mounting | `FspFileSystemSetMountPoint(fs, L"X:")` | `DokanMain` with mount point |
| Large-file / Unicode | native 64-bit sizes, UTF-16 | same |
| User needs to install | WinFsp (signed MSI, ~2 MB), one prerequisite | Dokan driver |

**Decision: WinFsp**, called directly via its native API (not the FUSE shim), loaded at runtime via `FspLoad`. The kernel driver is Microsoft-attestation-signed upstream, so we write no kernel code. The installer will detect WinFsp and offer to launch the official WinFsp installer. We never bundle a modified copy.

## Licensing consequences

- APFSBridge license: **GPL-3.0-or-later**. It combines WinFsp headers/GPLv3 code with LGPL-3.0 libfsapfs and satisfies the WinFsp FLOSS exception terms (OSI license, no proprietary code).
- Required UI/doc attribution string: "WinFsp - Windows File System Proxy, Copyright (C) Bill Zissimopoulos" plus https://github.com/winfsp/winfsp (put in About box, README, THIRD_PARTY_NOTICES).
- libfsapfs + bundled libyal libs: LGPL-3.0-or-later. Ship their source reference and build scripts (static linking is OK because our whole app is GPLv3 and the sources are open).
- zlib: zlib license. OpenSSL: avoid for now (libcaes built-in AES); revisit only if needed.
- NSIS: zlib/libpng-style license, used as a build tool only.

## Known risks

1. libfsapfs is "experimental"; compatibility with images produced by macOS 14+ must be tested (Phase 3).
2. Snapshots and Fusion unsupported; report clearly.
3. Raw access to `\\.\PhysicalDriveN` needs Administrator rights on Windows; the GUI must request elevation.
4. WinFsp threading: its dispatcher calls our callbacks concurrently, so we need a mutex around libfsapfs handles unless libfsapfs is shown thread-safe for concurrent reads.
5. Cannot test Windows runtime here; wine cannot run WinFsp's kernel driver. Compile-only claims only.
6. hdiutil can create APFS images on this Mac; we will check whether it can create multi-volume containers (otherwise use `diskutil apfs addVolume` on an attached image, which may need no sudo for a disk image).
