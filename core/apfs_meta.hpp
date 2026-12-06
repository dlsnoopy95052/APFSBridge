// Minimal read-only reader for APFS on-disk metadata that libfsapfs does not expose:
// container block size/count and per-volume allocated blocks (libfsapfs_volume_get_size is an unimplemented stub).
// Handles only what is needed: latest checkpoint superblock, container object map (single B-tree walk), volume superblocks.
#pragma once
#include "blocksource.hpp"
#include <string>
#include <vector>

namespace apfsbridge {

struct VolumeMeta {
    std::string uuid;               // lowercase 8-4-4-4-12
    std::string name;
    uint64_t allocBlocks = 0;       // apfs_fs_alloc_count
    uint64_t numFiles = 0, numDirs = 0, numSnapshots = 0;
    uint64_t incompatFeatures = 0, fsFlags = 0;
    bool encrypted = false;         // APFS_FS_UNENCRYPTED flag not set
};

struct ContainerMeta {
    bool valid = false;
    std::string error;
    uint32_t blockSize = 0;
    uint64_t blockCount = 0;
    uint64_t xid = 0;
    uint64_t incompatFeatures = 0;
    bool fusion = false;
    std::vector<VolumeMeta> volumes;
    uint64_t capacityBytes() const { return (uint64_t)blockSize * blockCount; }
    // Approximation: capacity minus blocks allocated by all volumes (ignores container metadata).
    uint64_t approxFreeBytes() const;
};

// Space figures for one volume, the way macOS reports them: volumes share the container's free space, so
// free = container unallocated space and total = this volume's used space + free (Explorer then shows used = volume used).
struct VolumeSpace { uint64_t total = 0, free = 0; bool known = false; };
VolumeSpace volumeSpace(const ContainerMeta &meta, const std::string &volumeUuid);

ContainerMeta readContainerMeta(BlockSource &src);
uint64_t fletcher64(const uint8_t *data, size_t len);   // APFS object checksum over bytes [8, len)
}
