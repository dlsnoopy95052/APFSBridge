// Windows-only: one mounted volume, owned by a background thread (used by the GUI).
// The thread opens the device read-only, mounts through WinFsp, watches for unplug / stop requests,
// and tears everything down. Results are posted to a window as messages.
#pragma once
#include <windows.h>
#include <string>

namespace apfsbridge {

constexpr UINT WM_APFS_MOUNTED = WM_APP + 10;   // lParam = MountResult* (heap; receiver deletes). ok or failure.
constexpr UINT WM_APFS_ENDED   = WM_APP + 11;   // lParam = EndResult*   (heap; receiver deletes)

struct MountRequest {
    int driveNumber = -1;        // \\.\PhysicalDriveN
    int partitionIndex = 0;      // GPT slot (1-based); 0 = auto
    int volumeIndex = 0;         // libfsapfs order
    std::string password;        // only for encrypted volumes
    wchar_t letter = 0;          // 'D'..'Z'
};
struct MountResult { wchar_t letter; bool ok; std::string volumeName; std::string error; bool needPassword; };
struct EndResult   { wchar_t letter; bool deviceLost; };

// Named event shared with the CLI so 'apfsbridge status/unmount' also see GUI mounts.
std::wstring mountEventName(wchar_t letter);

// Starts the session thread. Returns the stop event (manual-reset; SetEvent => unmount). Caller owns the handle
// until it receives WM_APFS_ENDED, then must CloseHandle it.
HANDLE startMountSession(const MountRequest &req, HWND notify);

} // namespace apfsbridge
