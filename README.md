# APFSBridge

**Open Apple-formatted (APFS) USB drives on Windows.** Plug the drive in, pick it in APFSBridge, and it shows up as a normal drive letter (like `Z:`) in File Explorer. You can browse folders and copy files off it.

**It is strictly read-only.** APFSBridge never writes to, formats, repairs or changes your drive, so it is safe to use on a drive holding backups (including Time Machine backups).

> Version 0.1.2, an early release. It has been tested on one Windows 11 PC with one real APFS drive. See [STATUS.md](STATUS.md) for exactly what has and has not been tested.

## Before you start

**When you plug in an APFS drive, Windows will say *"You need to format the disk in drive X: before you can use it."* Click Cancel. Never click Format.** Windows can't read Apple drives, so it offers to erase them. APFSBridge is the way to read the drive instead.

You need:
- Windows 11, 64-bit (Windows 10 64-bit is likely to work but is untested).
- The drive's password, if it is encrypted.

## Install

Download `APFSBridge-Setup-<version>.exe` from the project's Releases page and run it. It installs APFSBridge, and also WinFsp (the free driver that lets Windows show the drive) if you don't have it. To build it yourself instead, see [docs/BUILDING.md](docs/BUILDING.md). A SHA-256 checksum file is published next to each installer.

Windows SmartScreen may say "unknown publisher" because the installer is not code-signed yet. Choose *More info*, then *Run anyway*.

## Open a drive

1. Plug in the APFS drive. If Windows offers to format it, click **Cancel**.
2. Start **APFSBridge** from the Start menu.
3. Click **Refresh**. Windows asks permission (a UAC prompt) so APFSBridge can read the disk. Click **Yes**. This happens once each time you start the app.
4. Your drive appears in the top list, and its volumes (the separate "disks" inside it) in the second list. Select the volume you want.
5. Click **Mount**. If the volume is encrypted, a box asks for its password.
6. Click **Open**, or look for the new drive letter in File Explorer. Browse and copy files as usual.
7. When done, select the volume and click **Unmount**, then unplug the drive. Closing APFSBridge also unmounts everything.

Keep APFSBridge running while you use the drive. The drive letter disappears when the app closes.

## Troubleshooting

| Problem | What to do |
|---|---|
| The drive isn't in the list | Click **Refresh**. Tick **Show all disks** if it isn't a USB or removable drive. |
| "Administrator permission was declined" | You clicked No on the prompt. Click Refresh and choose Yes. APFSBridge can't read a disk without it. |
| Mount button is greyed out | WinFsp is missing. Re-run the installer, or install it from <https://winfsp.dev>. |
| "Wrong password" | Passwords are case-sensitive. Click Mount to try again. Drives encrypted by a Mac's T2 security chip are not supported. |
| Windows still says the disk needs formatting | That message is Windows' own. Click Cancel. Use the APFSBridge drive letter instead. |
| The drive letter vanished | The app was closed, or the drive was unplugged. Start APFSBridge and mount again. |
| A Time Machine drive shows fewer or different files than expected | APFS snapshots (older states of the volume) are not browsable yet. You see the volume's current contents only (see below). |

If something else goes wrong, the log is in `%LOCALAPPDATA%\APFSBridge\apfsbridge.log`.

## What is supported

- USB and other removable drives with APFS volumes, including several volumes on one drive.
- Encrypted volumes (you enter the password when mounting).
- Unicode file names and large files (over 4 GB).
- Free and used space shown per volume.

Not supported (yet): browsing snapshots, symbolic links (they show as plain files), Fusion drives, T2/hardware-bound encryption, any kind of writing.

## Command line (optional)

```
apfsbridge-cli list                      # find drives that contain APFS volumes
apfsbridge-cli info PhysicalDrive2       # show a drive's volumes (also works on disk image files)
apfsbridge-cli mount PhysicalDrive2 --partition 3 --volume MyVolume --drive Z:
apfsbridge-cli status                    # what is mounted
apfsbridge-cli unmount Z:
```

Run `list` first: it prints the `PhysicalDriveN` name, and the partition and volume to use. For encrypted volumes pass `--password`, or set `APFSBRIDGE_PASSWORD`. `mount` keeps running while the drive is mounted; press Ctrl+C to unmount. (The installer can optionally add the CLI to your PATH.)

## For developers

- [docs/BUILDING.md](docs/BUILDING.md): build on macOS, cross-compile for Windows, run the tests, build the installer.
- [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md): how it works and how read-only is enforced.
- [PLAN.md](PLAN.md), [docs/RESEARCH.md](docs/RESEARCH.md), [STATUS.md](STATUS.md): plan, research and test status.

## License

APFSBridge is licensed **GPL-3.0-or-later** (see [LICENSE](LICENSE)). Third-party components are listed in [THIRD_PARTY_NOTICES.txt](THIRD_PARTY_NOTICES.txt).

WinFsp - Windows File System Proxy, Copyright (C) Bill Zissimopoulos
<https://github.com/winfsp/winfsp>
