# APFSBridge

Read-only access to Apple **APFS** drives on **Windows 11 x64**. Plug in an APFS-formatted USB drive, pick a volume, and it appears as a normal drive letter in File Explorer so you can browse and copy files.

**APFSBridge never writes to, formats, repairs or repartitions a disk.** Read-only is enforced at several layers (see [How it works](#how-it-works)).

> Status: early (0.1.0). Developed and cross-compiled on macOS; tested on one Windows 11 PC with one real APFS USB drive. See [STATUS.md](STATUS.md) for exactly what has and has not been tested.

## Features

- Detects APFS containers on USB/removable disks automatically (GPT, 512- and 4096-byte sectors, backup GPT fallback).
- Multiple APFS volumes per container, each mountable as its own drive letter.
- Encrypted (password-protected) volumes: the password is asked for in a dialog only when you mount one.
- Browse and copy through File Explorer; free/used space shown per volume.
- Handles Unicode names (CJK, emoji) and files larger than 4 GiB.
- Unplug detection: mounts are removed if the drive disappears (verified with simulated unplug only, not yet with a real unplug).
- Simple GUI (`APFSBridge.exe`) and a command-line tool (`apfsbridge-cli.exe`).

## Requirements

- Windows 11 x64 (should work on Windows 10 x64, untested).
- [WinFsp](https://winfsp.dev) (the installer includes and installs it if missing).
- Administrator approval (one UAC prompt) the first time a disk is read, for raw disk access.

## Install

Run `APFSBridge-Setup-<version>.exe`. It installs to `C:\Program Files\APFSBridge`, adds Start Menu shortcuts, and installs WinFsp if needed. The installer is not code-signed yet, so Windows SmartScreen will warn about an unknown publisher.

## Use

**GUI:** start *APFSBridge*, press *Refresh*, select a volume, optionally choose a drive letter, press *Mount*. Enter the password if the volume is encrypted. *Open* shows it in Explorer; *Unmount* (or closing the window) removes it.

**Command line:**

```
apfsbridge-cli list                      # physical drives that hold APFS containers (--all: every disk)
apfsbridge-cli info PhysicalDrive2       # container and volume details (also works on disk image files)
apfsbridge-cli mount PhysicalDrive2 --partition 3 --volume U1TB --drive Z:
apfsbridge-cli status                    # mounts made by APFSBridge
apfsbridge-cli unmount Z:
```

Encrypted volumes: pass `--password` or set `APFSBRIDGE_PASSWORD`. `mount` stays running while the drive is mounted (Ctrl+C unmounts).

## Known limitations

- Snapshots are counted but not browsable; symlinks appear as plain files.
- Fusion drives and T2/hardware-bound encryption are not supported.
- Free space is approximate (container free space shared by all volumes, as on macOS).
- Real-hardware testing so far: one USB drive, mounted through the GUI (including encrypted volumes). The CLI `mount` has been tested on disk images only.

## How it works

- **Parsing:** [libfsapfs](https://github.com/libyal/libfsapfs) (libyal, LGPL-3.0+), plus a small reader for metadata libfsapfs does not expose (GPT, volume sizes).
- **Windows integration:** [WinFsp](https://github.com/winfsp/winfsp) provides the file system driver. APFSBridge loads its DLL at run time.
- **Privilege split:** the GUI and CLI run as your normal user, so drive letters show up in *your* Explorer. Raw disk reads go through `apfsbridge-helper.exe`, a tiny elevated process with a two-operation protocol (open drive read-only, read bytes) and **no write operation**. Its named pipe only admits the user who launched it, and it exits when the app exits.
- **Read-only, enforced three ways:** the disk is opened with read access only; the WinFsp volume is marked read-only so the kernel rejects writes; and every write callback in APFSBridge returns "media is write protected". `scripts/audit-readonly.sh` scans the source for write-capable APIs.

## Build

Everything is developed on macOS and cross-compiled for Windows with MinGW-w64.

```
scripts/setup-macports.sh        # toolchain (asks for sudo; needs MacPorts)
scripts/build-deps.sh            # builds libfsapfs for macOS and Windows
scripts/make-testimages.sh       # disposable APFS test images via hdiutil
scripts/test-macos.sh            # portable tests on macOS
scripts/build-windows.sh         # build/windows/*.exe
scripts/build-installer.sh       # build/installer/APFSBridge-Setup-<version>.exe (needs nsis)
```

See [PLAN.md](PLAN.md) and [docs/RESEARCH.md](docs/RESEARCH.md) for design notes.

## License

APFSBridge is licensed **GPL-3.0-or-later** (see [LICENSE](LICENSE)). Third-party components are listed in [THIRD_PARTY_NOTICES.txt](THIRD_PARTY_NOTICES.txt).

WinFsp - Windows File System Proxy, Copyright (C) Bill Zissimopoulos
<https://github.com/winfsp/winfsp>
