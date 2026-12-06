#include "physdisk.hpp"
#include <windows.h>
#include <winioctl.h>
#include <cctype>
#include <cstring>

namespace apfsbridge {

int parsePhysicalDriveSpec(const std::string &in) {
    std::string s; for (char c : in) s += (char)tolower((unsigned char)c);
    if (s.rfind("\\\\.\\", 0) == 0) s = s.substr(4);
    const std::string pre = "physicaldrive";
    if (s.compare(0, pre.size(), pre) != 0 || s.size() == pre.size() || s.size() > pre.size() + 3) return -1;
    int n = 0; for (size_t i = pre.size(); i < s.size(); i++) { if (!isdigit((unsigned char)s[i])) return -1; n = n * 10 + (s[i] - '0'); }
    return n;
}

static std::string trim(std::string s) {
    while (!s.empty() && (s.back() == ' ' || s.back() == '\0')) s.pop_back();
    size_t i = 0; while (i < s.size() && s[i] == ' ') i++;
    return s.substr(i);
}

static const char *busName(STORAGE_BUS_TYPE t) {
    switch (t) {
    case BusTypeUsb: return "USB"; case BusTypeSata: return "SATA"; case BusTypeNvme: return "NVMe";
    case BusTypeAta: return "ATA"; case BusTypeScsi: return "SCSI"; case BusTypeSd: return "SD";
    case BusTypeMmc: return "MMC"; case BusTypeSas: return "SAS"; case BusTypeFileBackedVirtual: return "Virtual";
    case BusTypeVirtual: return "Virtual"; case BusType1394: return "FireWire"; default: return "Other";
    }
}

std::vector<PhysicalDriveInfo> enumeratePhysicalDrives() {
    std::vector<PhysicalDriveInfo> out;
    for (int n = 0; n < 32; n++) {
        std::string path = "\\\\.\\PhysicalDrive" + std::to_string(n);
        // dwDesiredAccess = 0: query metadata only; works without Administrator and cannot read or write data.
        HANDLE h = CreateFileA(path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h == INVALID_HANDLE_VALUE) {
            DWORD e = GetLastError();
            if (e == ERROR_ACCESS_DENIED) { PhysicalDriveInfo i; i.number = n; i.path = path; i.accessDenied = true; out.push_back(i); }
            continue;
        }
        PhysicalDriveInfo i; i.number = n; i.path = path;
        STORAGE_PROPERTY_QUERY q; memset(&q, 0, sizeof q); q.PropertyId = StorageDeviceProperty; q.QueryType = PropertyStandardQuery;
        alignas(8) BYTE buf[1024]; DWORD got = 0;
        if (DeviceIoControl(h, IOCTL_STORAGE_QUERY_PROPERTY, &q, sizeof q, buf, sizeof buf, &got, nullptr)) {
            auto *d = (STORAGE_DEVICE_DESCRIPTOR *)buf;
            if (d->VendorIdOffset) i.vendor = trim((char *)buf + d->VendorIdOffset);
            if (d->ProductIdOffset) i.model = trim((char *)buf + d->ProductIdOffset);
            i.bus = busName(d->BusType); i.isUsb = d->BusType == BusTypeUsb; i.removable = d->RemovableMedia != 0;
        }
        // GET_LENGTH_INFO needs read access (fails for a non-elevated user). The geometry query works with no access
        // rights at all, so use it as the fallback; otherwise the GUI/CLI would show "?" / "0 B" for every disk.
        GET_LENGTH_INFORMATION li;
        if (DeviceIoControl(h, IOCTL_DISK_GET_LENGTH_INFO, nullptr, 0, &li, sizeof li, &got, nullptr)) i.size = (uint64_t)li.Length.QuadPart;
        if (i.size == 0) {
            DISK_GEOMETRY_EX ge; memset(&ge, 0, sizeof ge);
            if (DeviceIoControl(h, IOCTL_DISK_GET_DRIVE_GEOMETRY_EX, nullptr, 0, &ge, sizeof ge, &got, nullptr)) i.size = (uint64_t)ge.DiskSize.QuadPart;
        }
        CloseHandle(h);
        out.push_back(i);
    }
    return out;
}
}
