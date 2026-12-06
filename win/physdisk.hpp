// Windows-only: enumerate physical drives (metadata only; no data is read here).
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace apfsbridge {
struct PhysicalDriveInfo {
    int number = 0;
    std::string path;           // \\.\PhysicalDriveN
    std::string vendor, model;
    std::string bus;            // "USB", "SATA", "NVMe", ...
    bool removable = false;
    bool isUsb = false;
    uint64_t size = 0;
    bool accessDenied = false;  // could not even query (need Administrator)
};
std::vector<PhysicalDriveInfo> enumeratePhysicalDrives();
// Accepts "PhysicalDriveN", "\\.\PhysicalDriveN" (any case). Returns -1 if not a physical drive spec.
int parsePhysicalDriveSpec(const std::string &s);
}
