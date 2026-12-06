#include "session.hpp"
#include "mount.hpp"
#include "../core/apfs.hpp"
#include "../core/apfs_meta.hpp"
#include "../core/log.hpp"
#include "../core/probe.hpp"
#include "../core/rofs.hpp"
#include <thread>

namespace apfsbridge {

std::wstring mountEventName(wchar_t letter) { return std::wstring(L"Local\\APFSBridge.Mount.") + letter; }

static void post(HWND h, UINT m, void *p) { if (!PostMessageW(h, m, 0, (LPARAM)p)) { if (m == WM_APFS_MOUNTED) delete (MountResult *)p; else delete (EndResult *)p; } }

static void sessionMain(MountRequest req, HWND notify, HANDLE stop) {
    const wchar_t ch = req.letter;
    HANDLE named = CreateEventW(nullptr, TRUE, FALSE, mountEventName(ch).c_str());   // visible to the CLI
    auto fail = [&](const std::string &why, bool needPw = false) {
        LOG_E("mount of %lc: failed: %s", ch, why.c_str());
        post(notify, WM_APFS_MOUNTED, new MountResult{ch, false, "", why, needPw});
        if (named) CloseHandle(named);
        post(notify, WM_APFS_ENDED, new EndResult{ch, false});
    };
    try {
        std::string werr;
        if (!winfspAvailable(werr)) return fail(werr);
        char path[64]; snprintf(path, sizeof path, "\\\\.\\PhysicalDrive%d", req.driveNumber);
        auto dev = openReadOnly(path);
        auto part = selectContainer(dev, req.partitionIndex);
        auto cont = std::make_shared<Container>(Container::openSource(part));
        if (req.volumeIndex < 0 || req.volumeIndex >= cont->volumeCount()) return fail("volume not found in container");
        Volume vol = cont->volume(req.volumeIndex);
        std::string vname = vol.name(), vuuid = vol.uuid();
        if (vol.isLocked()) {
            if (req.password.empty())
                return fail("Volume '" + vname + "' is encrypted. Enter its password and try again. (T2/hardware-bound encryption is not supported.)", true);
            if (!vol.unlock(req.password)) return fail("Could not unlock '" + vname + "': wrong password, or unsupported encryption.", true);
            LOG_I("volume '%s' unlocked", vname.c_str());
        }
        req.password.assign(req.password.size(), '\0');
        auto fs = std::make_shared<ReadOnlyFs>(std::move(vol), cont);
        std::string merr;
        VolumeSpace sp = volumeSpace(readContainerMeta(*part), vuuid);
        auto mnt = WinFspMount::start(fs, sp.known ? sp.total : cont->size(), sp.known ? sp.free : 0, std::wstring(1, ch) + L":", merr);
        if (!mnt) return fail("WinFsp mount failed: " + merr);
        LOG_I("mounted '%s' read-only as %lc:", vname.c_str(), ch);
        post(notify, WM_APFS_MOUNTED, new MountResult{ch, true, vname, "", false});

        bool lost = false;
        HANDLE waits[2] = {stop, named};
        for (;;) {
            DWORD r = WaitForMultipleObjects(named ? 2 : 1, waits, FALSE, 1000);
            if (r == WAIT_OBJECT_0 || r == WAIT_OBJECT_0 + 1) break;
            if (!fs->deviceLost()) {
                try { uint8_t b[512]; dev->read(0, b, sizeof b); }
                catch (const DeviceLostError &) { dev->markLost(); }
                catch (const std::exception &) {}
            }
            if (fs->deviceLost() || dev->lost()) { lost = true; break; }
        }
        if (lost) LOG_E("device for %lc: was removed; unmounting", ch);
        LOG_I("unmounting %lc:", ch);
        mnt.reset(); fs.reset();
        if (named) { CloseHandle(named); named = nullptr; }
        post(notify, WM_APFS_ENDED, new EndResult{ch, lost});
    } catch (const std::exception &e) {
        fail(e.what());
    }
}

HANDLE startMountSession(const MountRequest &req, HWND notify) {
    HANDLE stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    // The thread gets its own duplicate so the caller can close theirs independently of thread lifetime.
    HANDLE dup = nullptr;
    DuplicateHandle(GetCurrentProcess(), stop, GetCurrentProcess(), &dup, 0, FALSE, DUPLICATE_SAME_ACCESS);
    std::thread([req, notify, dup]() { sessionMain(req, notify, dup); CloseHandle(dup); }).detach();
    return stop;
}

} // namespace apfsbridge
