// High-level, read-only device inspection shared by CLI and GUI (and testable on macOS with images).
#pragma once
#include "apfs_meta.hpp"
#include "gpt.hpp"
#include <memory>
#include <optional>

namespace apfsbridge {

struct VolumeSummary {
    int index = 0;                      // index in libfsapfs volume order (what 'mount --volume N' uses)
    std::string name, uuid;
    bool encrypted = false;             // FileVault / encrypted APFS volume
    bool locked = false;                // encrypted and not unlocked
    std::optional<uint64_t> usedBytes;  // from our own superblock reader
    uint64_t files = 0, directories = 0, snapshots = 0;
};

struct ContainerSummary {
    int partitionIndex = 0;             // GPT slot (1-based); 0 = whole device is the container
    std::string partitionName;
    uint64_t offset = 0, size = 0;      // bytes within the device
    uint64_t capacityBytes = 0, approxFreeBytes = 0;
    bool fusion = false;
    std::string error;                  // non-empty: container could not be read fully
    std::vector<VolumeSummary> volumes;
};

struct DeviceSummary {
    std::string source;
    uint64_t size = 0;
    DiskLayout layout;
    std::vector<ContainerSummary> containers;   // APFS containers only
};

DeviceSummary probeDevice(std::shared_ptr<BlockSource> dev);

// Returns a source for the container selected by GPT partition index (0 = first/only APFS container).
// Throws std::runtime_error with a user-presentable message (none found / several found / bad index).
std::shared_ptr<BlockSource> selectContainer(std::shared_ptr<BlockSource> dev, int partitionIndex, DeviceSummary *summaryOut = nullptr);

std::string humanBytes(uint64_t b);
}
