// apfsbridge-cli: read-only APFS mounting for Windows. list/info also run on macOS (for testing).
#include "../core/apfs.hpp"
#include "../core/log.hpp"
#include "../core/apfs_meta.hpp"
#include "../core/probe.hpp"
#include "../core/rofs.hpp"
#include "../core/textutil.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#ifdef _WIN32
#include "../win/broker.hpp"
#include "../win/mount.hpp"
#include "../win/physdisk.hpp"
#include <windows.h>
#endif

using namespace apfsbridge;

#ifndef APFSBRIDGE_VERSION
#define APFSBRIDGE_VERSION "0.1.3"
#endif

static const char *USAGE =
"APFSBridge " APFSBRIDGE_VERSION " - read-only APFS access for Windows\n"
"\n"
"Usage: apfsbridge <command> [options]\n"
"\n"
"Commands:\n"
"  list [--all]                 List physical drives holding APFS containers (--all: every disk)\n"
"  info <source>                Show container and volume details\n"
"  mount <source> [options]     Mount an APFS volume read-only as a drive letter\n"
"  unmount <X:>                 Unmount a drive mounted by APFSBridge\n"
"  status                       Show drive letters currently mounted by APFSBridge\n"
"  version                      Print version information\n"
"  help                         Show this help\n"
"\n"
"<source> is a disk image file or a physical drive: PhysicalDriveN (raw disk access needs an\n"
"Administrator prompt). GPT disks are scanned for APFS partitions automatically.\n"
"\n"
"mount options:\n"
"  --partition <n>              GPT partition number (required if the disk has several APFS partitions)\n"
"  --volume <index|name>        Volume to mount (required if the container has several)\n"
"  --drive <X:>                 Drive letter (default: first free letter from Z: downward)\n"
"  --password <pw>              Unlock an encrypted volume (or set APFSBRIDGE_PASSWORD)\n"
"\n"
"global options:\n"
"  -v, --verbose                Verbose diagnostic output\n"
"  --log-file <path>            Also append the log to a file\n"
"\n"
"All access is strictly read-only. No write support exists in this version.\n"
"Uses WinFsp - Windows File System Proxy, Copyright (C) Bill Zissimopoulos (https://github.com/winfsp/winfsp)\n";

static std::string fmtBytes(uint64_t b) { return humanBytes(b); }

struct Args {
    std::vector<std::string> pos;
    std::string volume, drive, password, logFile;
    int partition = 0;
    bool all = false;
    bool verbose = false;
};

static bool parseArgs(const std::vector<std::string> &a, Args &out, std::string &err) {
    for (size_t i = 1; i < a.size(); i++) {
        const std::string &s = a[i];
        auto val = [&](std::string &dst) { if (i + 1 >= a.size()) { err = "missing value for " + s; return false; } dst = a[++i]; return true; };
        if (s == "-v" || s == "--verbose") out.verbose = true;
        else if (s == "--volume") { if (!val(out.volume)) return false; }
        else if (s == "--drive") { if (!val(out.drive)) return false; }
        else if (s == "--password") { if (!val(out.password)) return false; }
        else if (s == "--partition") { std::string t; if (!val(t)) return false; char *e = nullptr; long k = strtol(t.c_str(), &e, 10); if (*e || k < 1) { err = "invalid --partition"; return false; } out.partition = (int)k; }
        else if (s == "--all") out.all = true;
        else if (s == "--log-file") { if (!val(out.logFile)) return false; }
        else if (s.size() > 1 && s[0] == '-' && s != "-") { err = "unknown option: " + s; return false; }
        else out.pos.push_back(s);
    }
    return true;
}

// Resolves "PhysicalDriveN" / "\\\\.\\PhysicalDriveN" (Windows) or an image path to a path string for openReadOnly().
static std::string resolveSource(const std::string &spec) {
#ifdef _WIN32
    int n = parsePhysicalDriveSpec(spec);
    if (n >= 0) return "\\\\.\\PhysicalDrive" + std::to_string(n);
#endif
    return spec;
}

static void printDevice(const DeviceSummary &d, const char *indent = "") {
    const char *kind = d.layout.kind == DiskLayout::Gpt ? "GPT" : d.layout.kind == DiskLayout::RawApfs ? "raw APFS container (no partition table)" : "unrecognized";
    printf("%sLayout:    %s", indent, kind);
    if (d.layout.kind == DiskLayout::Gpt) printf(", %u-byte sectors%s", d.layout.sectorSize, d.layout.usedBackupHeader ? " (backup header used)" : "");
    printf("\n");
    if (d.layout.kind == DiskLayout::Gpt)
        for (auto &p : d.layout.partitions)
            printf("%s  partition %d  %-10s %s%s%s\n", indent, p.index, fmtBytes(p.size).c_str(), p.isApfs ? "APFS" : "other",
                   p.name.empty() ? "" : "  \"", (p.name.empty() ? "" : (p.name + "\"").c_str()));
    for (auto &c : d.containers) {
        printf("%sAPFS container%s: capacity %s, ~%s unallocated%s\n", indent,
               c.partitionIndex ? (" in partition " + std::to_string(c.partitionIndex)).c_str() : "",
               fmtBytes(c.capacityBytes).c_str(), fmtBytes(c.approxFreeBytes).c_str(), c.fusion ? "  [FUSION: unsupported]" : "");
        if (!c.error.empty()) printf("%s  warning: %s\n", indent, c.error.c_str());
        for (auto &v : c.volumes) {
            std::string st = v.usedBytes ? "used " + fmtBytes(*v.usedBytes) : "used unknown";
            if (v.locked) st += "  ENCRYPTED (pass --password to mount)";
            else if (v.encrypted) st += "  encrypted (unlocked)";
            if (v.snapshots) st += "  [" + std::to_string(v.snapshots) + " snapshot(s) not browsable]";
            printf("%s  [%d] %-24s %s\n", indent, v.index, v.name.c_str(), st.c_str());
        }
    }
    if (d.containers.empty()) printf("%s  no APFS container found\n", indent);
    if (!d.layout.diagnostics.empty()) { std::string t = d.layout.diagnostics; while (!t.empty() && t.back() == '\n') t.pop_back(); printf("%s  note: %s\n", indent, t.c_str()); }
}

static int cmdInfo(const Args &a) {
    if (a.pos.size() < 2) { fprintf(stderr, "usage: apfsbridge info <image | PhysicalDriveN>\n"); return 2; }
    try {
        auto dev = openReadOnly(resolveSource(a.pos[1]));
        DeviceSummary d = probeDevice(dev);
        printf("Source:    %s  (%s)\nMode:      READ-ONLY\n", a.pos[1].c_str(), fmtBytes(d.size).c_str());
        printDevice(d);
        return d.containers.empty() ? 1 : 0;
    } catch (const std::exception &e) { fprintf(stderr, "error: %s\n", e.what()); return 1; }
}

static int cmdList(const Args &a) {
    if (a.pos.size() >= 2) return cmdInfo(a);   // 'list <image>' is a convenience alias for info
#ifdef _WIN32
    auto drives = enumeratePhysicalDrives();
    int shown = 0; bool denied = false;
    for (auto &dr : drives) {
        if (dr.accessDenied) { denied = true; continue; }
        try {
            auto dev = openReadOnly(dr.path);
            DeviceSummary d = probeDevice(dev);
            if (d.containers.empty() && !a.all) continue;
            printf("%s  [%s%s]  %s %s  %s\n", dr.path.c_str(), dr.bus.c_str(), dr.removable ? ", removable" : "",
                   dr.vendor.c_str(), dr.model.c_str(), fmtBytes(dr.size).c_str());
            printDevice(d, "  ");
            shown++;
        } catch (const std::exception &e) {
            if (a.all || a.verbose) printf("%s: %s\n", dr.path.c_str(), e.what());
            if (std::string(e.what()).find("access denied") != std::string::npos) denied = true;
        }
    }
    if (!shown) printf("No APFS devices found%s.\n", a.all ? "" : " (use --all to list every disk)");
    if (denied) fprintf(stderr, "note: some disks could not be read; run from an Administrator command prompt for raw disk access.\n");
    return 0;
#else
    fprintf(stderr, "Physical drive detection is only available in the Windows build.\nUse 'apfsbridge info <image>' to inspect an image file.\n");
    return 3;
#endif
}

#ifdef _WIN32
static std::wstring eventName(wchar_t letter) { return std::wstring(L"Local\\APFSBridge.Mount.") + letter; }
static HANDLE g_stop = nullptr;
static BOOL WINAPI onCtrl(DWORD) { if (g_stop) SetEvent(g_stop); return TRUE; }

static wchar_t pickDrive(const std::string &req) {
    DWORD used = GetLogicalDrives();
    if (!req.empty()) {
        wchar_t c = (wchar_t)toupper((unsigned char)req[0]);
        if (c < L'A' || c > L'Z' || !(req.size() == 1 || (req.size() == 2 && req[1] == ':'))) return 0;
        return c;
    }
    for (wchar_t c = L'Z'; c >= L'D'; c--) if (!(used & (1u << (c - L'A')))) return c;
    return 0;
}

static int cmdMount(const Args &a) {
    if (a.pos.size() < 2) { fprintf(stderr, "usage: apfsbridge mount <source> [--volume N|NAME] [--drive X:]\n"); return 2; }
    std::string werr;
    if (!winfspAvailable(werr)) { fprintf(stderr, "error: %s\n", werr.c_str()); return 1; }
    if (isProcessElevated())
        fprintf(stderr, "warning: running as Administrator. The drive will be visible to elevated programs only, NOT in your normal\n"
                        "         File Explorer. Run this from a normal (non-elevated) prompt instead.\n");
    wchar_t letter = pickDrive(a.drive);
    if (!letter) { fprintf(stderr, "error: invalid or no free drive letter%s\n", a.drive.empty() ? "" : (" '" + a.drive + "'").c_str()); return 2; }
    if (GetLogicalDrives() & (1u << (letter - L'A'))) { fprintf(stderr, "error: drive %lc: is already in use\n", letter); return 1; }
    try {
        auto dev = openReadOnly(resolveSource(a.pos[1]));
        auto part = selectContainer(dev, a.partition);
        auto cont = std::make_shared<Container>(Container::openSource(part));
        LOG_I("opened %s (APFS container %s, %d volume(s))", a.pos[1].c_str(), fmtBytes(cont->size()).c_str(), cont->volumeCount());
        int n = cont->volumeCount(), idx = -1;
        if (n == 0) { fprintf(stderr, "error: the container has no volumes\n"); return 1; }
        if (a.volume.empty()) {
            if (n > 1) { fprintf(stderr, "error: container has %d volumes; choose one with --volume <index|name> (see 'info')\n", n); return 2; }
            idx = 0;
        } else {
            char *end = nullptr; long k = strtol(a.volume.c_str(), &end, 10);
            if (*end == 0 && k >= 0 && k < n) idx = (int)k;
            else for (int i = 0; i < n && idx < 0; i++) { Volume v = cont->volume(i); if (v.name() == a.volume) idx = i; }
            if (idx < 0) { fprintf(stderr, "error: no such volume '%s'\n", a.volume.c_str()); return 2; }
        }
        Volume vol = cont->volume(idx);
        std::string vname = vol.name(), vuuid = vol.uuid();
        if (vol.isLocked()) {
            std::string pw = a.password;
            if (pw.empty()) { const char *e = getenv("APFSBRIDGE_PASSWORD"); if (e) pw = e; }
            if (pw.empty()) {
                fprintf(stderr, "error: volume '%s' is encrypted. Supply --password (or APFSBRIDGE_PASSWORD).\n"
                                "       Note: T2/hardware-bound encryption and Fusion drives are not supported.\n", vname.c_str());
                return 1;
            }
            if (!vol.unlock(pw)) { fprintf(stderr, "error: could not unlock volume '%s' (wrong password, or unsupported encryption)\n", vname.c_str()); return 1; }
            LOG_I("volume '%s' unlocked", vname.c_str());
        }
        auto fs = std::make_shared<ReadOnlyFs>(std::move(vol), cont);
        std::string merr;
        std::wstring mp = std::wstring(1, letter) + L":";
        VolumeSpace sp = volumeSpace(readContainerMeta(*part), vuuid);
        auto mnt = WinFspMount::start(fs, sp.known ? sp.total : cont->size(), sp.known ? sp.free : 0, mp, merr);
        if (!mnt) { fprintf(stderr, "error: mount failed: %s\n", merr.c_str()); return 1; }
        g_stop = CreateEventW(nullptr, TRUE, FALSE, eventName(letter).c_str());
        SetConsoleCtrlHandler(onCtrl, TRUE);
        printf("Mounted '%s' read-only as %lc:  (Ctrl+C or 'apfsbridge unmount %lc:' to unmount)\n", vname.c_str(), letter, letter);
        fflush(stdout);
        // Watchdog: if the drive is unplugged, drop the mount instead of leaving a dead drive letter behind.
        bool lost = false;
        for (;;) {
            if (WaitForSingleObject(g_stop, 1000) == WAIT_OBJECT_0) break;
            if (!fs->deviceLost()) {
                try { uint8_t probe[512]; dev->read(0, probe, sizeof probe); } catch (const DeviceLostError &) { dev->markLost(); } catch (const std::exception &) {}
            }
            if (fs->deviceLost() || dev->lost()) { lost = true; break; }
        }
        if (lost) { LOG_E("device for %lc: was removed; unmounting", letter); fprintf(stderr, "error: the drive was disconnected; unmounting %lc:\n", letter); }
        LOG_I("unmounting %lc:", letter);
        mnt.reset();
        fs.reset();
        printf("Unmounted %lc:\n", letter);
        CloseHandle(g_stop); g_stop = nullptr;
        return lost ? 4 : 0;
    } catch (const std::exception &e) { fprintf(stderr, "error: %s\n", e.what()); return 1; }
}

static int cmdUnmount(const Args &a) {
    if (a.pos.size() < 2) { fprintf(stderr, "usage: apfsbridge unmount <X:>\n"); return 2; }
    wchar_t letter = pickDrive(a.pos[1]);
    if (!letter) { fprintf(stderr, "error: invalid drive letter\n"); return 2; }
    HANDLE ev = OpenEventW(EVENT_MODIFY_STATE | SYNCHRONIZE, FALSE, eventName(letter).c_str());
    if (!ev) { fprintf(stderr, "error: %lc: is not mounted by APFSBridge (in this Windows session)\n", letter); return 1; }
    SetEvent(ev); CloseHandle(ev);
    for (int i = 0; i < 100; i++) {          // wait up to ~10 s for the mounting process to finish
        Sleep(100);
        HANDLE e2 = OpenEventW(SYNCHRONIZE, FALSE, eventName(letter).c_str());
        if (!e2) { printf("Unmounted %lc:\n", letter); return 0; }
        CloseHandle(e2);
    }
    fprintf(stderr, "error: unmount of %lc: did not complete (files may still be open)\n", letter);
    return 1;
}

static int cmdStatus(const Args &) {
    int n = 0;
    for (wchar_t c = L'A'; c <= L'Z'; c++) {
        HANDLE e = OpenEventW(SYNCHRONIZE, FALSE, eventName(c).c_str());
        if (e) { printf("%lc:  mounted by APFSBridge (read-only)\n", c); CloseHandle(e); n++; }
    }
    if (!n) printf("No APFSBridge mounts in this session.\n");
    std::string d; printf("WinFsp:  %s\n", winfspAvailable(d) ? "installed" : "NOT installed");
    return 0;
}
#else
static int cmdMount(const Args &) { fprintf(stderr, "error: 'mount' is only available in the Windows build.\n"); return 1; }
static int cmdUnmount(const Args &) { fprintf(stderr, "error: 'unmount' is only available in the Windows build.\n"); return 1; }
static int cmdStatus(const Args &) { printf("Mounting is only available in the Windows build.\n"); return 0; }
#endif

static int run(const std::vector<std::string> &argv) {
    if (argv.size() < 2) { fputs(USAGE, stdout); return 2; }
    const std::string &cmd = argv[1];
    Args a; std::string err;
    if (!parseArgs(argv, a, err)) { fprintf(stderr, "error: %s\n", err.c_str()); return 2; }   // a.pos[0] is the command
    if (a.verbose) logSetLevel(LogLevel::Debug);
    if (!a.logFile.empty()) logSetFile(a.logFile);
    if (cmd == "help" || cmd == "--help" || cmd == "-h") { fputs(USAGE, stdout); return 0; }
    if (cmd == "version" || cmd == "--version") {
        printf("apfsbridge %s\nlibfsapfs %s\nmode: read-only\n", APFSBRIDGE_VERSION, libraryVersion());
        return 0;
    }
    if (cmd == "list") return cmdList(a);
    if (cmd == "info") return cmdInfo(a);
    if (cmd == "mount") return cmdMount(a);
    if (cmd == "unmount") return cmdUnmount(a);
    if (cmd == "status") return cmdStatus(a);
    fprintf(stderr, "error: unknown command '%s' (try 'apfsbridge help')\n", cmd.c_str());
    return 2;
}

#ifdef _WIN32
int wmain(int argc, wchar_t **wargv) {
    SetConsoleOutputCP(CP_UTF8);
    apfsbridge::installBrokerIfNeeded();   // non-elevated: raw disk reads go through the elevated helper
    std::vector<std::string> v;
    for (int i = 0; i < argc; i++) v.push_back(utf16ToUtf8((const char16_t *)wargv[i], wcslen(wargv[i])));
    return run(v);
}
#else
int main(int argc, char **argv) { return run(std::vector<std::string>(argv, argv + argc)); }
#endif
