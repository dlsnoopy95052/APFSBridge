# Architecture

## Components

- **libfsapfs** (libyal, LGPL-3.0+) parses APFS: containers, volumes, files, encryption. A small reader in `core/apfs_meta.cpp` adds what libfsapfs does not implement (volume sizes, free space), and `core/gpt.cpp` parses GPT partition tables.
- **WinFsp** provides the Windows file system driver. `win/mount.cpp` adapts our read-only file system layer (`core/rofs.cpp`) to WinFsp's callbacks. The WinFsp DLL is loaded at run time.
- **apfsbridge-helper.exe** is the only elevated process. It reads raw disks for the unprivileged app.
- **APFSBridge.exe / apfsbridge-cli.exe** run as the normal user.

## Why a separate elevated helper

Raw disk reads (`\\.\PhysicalDriveN`) need Administrator rights. If the whole app ran elevated, WinFsp would create drive letters in the *administrator's* session, and the normal File Explorer would not show them. So the app runs as the user and delegates only raw reads:

```
APFSBridge.exe (user) --named pipe--> apfsbridge-helper.exe (elevated) --> \\.\PhysicalDriveN (read-only)
      |                                  one UAC prompt, on first disk access
      +-- libfsapfs + WinFsp mount (drive letter appears in the user's Explorer)
```

The helper's protocol (`win/broker_proto.hpp`) has two operations, *open drive N* and *read bytes*. There is no write operation. Its pipe has a random name, is restricted to the launching user, rejects remote clients, and the helper exits when its parent process exits. Hooks in `core/blocksource.cpp` route raw-device opens through it, so no other code changed.

## How read-only is enforced

1. The disk is opened with read access only (`GENERIC_READ`), in the helper.
2. The block-source interface (`core/blocksource.hpp`) has no write method.
3. The WinFsp volume is marked read-only, so the kernel rejects writes before they reach us.
4. Every mutating WinFsp callback returns `STATUS_MEDIA_WRITE_PROTECTED`.
5. `scripts/audit-readonly.sh` scans the source for write-capable APIs (run as a test).

## Details worth knowing

- **File contexts:** WinFsp is configured with one context per open handle (`UmFileContextIsUserContext2 = 1`). With the default, a context is shared between handles to the same file, and closing one broke the others. Contexts are opaque never-reused IDs, so a stale or duplicate close is ignored instead of crashing.
- **Free space:** volumes share their container's free space, as on macOS. Explorer shows `used = this volume`, `free = container unallocated`.
- **Unplug:** a watchdog polls every second; a lost device unmounts the volume (exit code 4 in the CLI).
