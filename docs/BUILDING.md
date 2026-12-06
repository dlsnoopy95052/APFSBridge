# Building APFSBridge

Everything is developed on macOS (Intel) and cross-compiled for Windows x64 with MinGW-w64. Windows is only needed to run and test.

## Toolchain

```
scripts/setup-macports.sh        # installs MinGW-w64, cmake, ninja (asks for sudo; needs MacPorts)
sudo port install nsis           # only for the installer
scripts/build-deps.sh            # downloads and builds libfsapfs for macOS (native) and Windows (static)
scripts/fetch-winfsp-headers.sh  # WinFsp headers (compile-time only; the DLL is loaded at run time)
```

## Build and test

```
scripts/make-testimages.sh       # disposable APFS test images via hdiutil (multi-volume, CJK names, >4 GB file)
scripts/make-gpt-image.sh        # GPT-partitioned image
scripts/make-encrypted-image.sh  # encrypted volume (test password: apfsbridge-test-pw)
scripts/test-macos.sh            # portable tests run on macOS
scripts/build-windows.sh         # build/windows/*.exe (GUI, CLI, helper, test programs)
scripts/build-installer.sh       # build/installer/APFSBridge-Setup-<version>.exe
```

`scripts/build-installer.sh` also downloads the WinFsp installer (pinned version, SHA-256 checked) so it can be bundled.

## Testing on Windows

Copy the `.exe` files to a Windows 11 machine (WinFsp installed) over SSH/SCP and run `unit_tests.exe`, `test_devices.exe`, and the CLI against `build/testdata/test-gpt.img`. Notes learned the hard way:

- Mounts and drive letters belong to one logon session. An SSH session cannot see drives mounted by the desktop session.
- A running `.exe` cannot be overwritten. Close the app before copying a new build.
- The GUI log is `%LOCALAPPDATA%\APFSBridge\apfsbridge.log`.

## Layout

```
core/       portable C++: GPT parser, APFS wrapper (libfsapfs), metadata reader, read-only fs layer
win/        WinFsp adapter, disk enumeration, elevated helper, broker (client of the helper)
cli/        apfsbridge-cli
gui/        APFSBridge.exe (Win32)
installer/  NSIS script
scripts/    build and test-image scripts
tests/      unit and integration tests (run on macOS; some also on Windows)
```
