// GPT partition-table parser (read-only). Validates header/entry CRC32, falls back to the backup header.
#pragma once
#include "blocksource.hpp"
#include <string>
#include <vector>

namespace apfsbridge {

struct Partition {
    int index = 0;                  // 1-based slot number in the GPT entry array
    std::string name;               // UTF-8
    std::string typeGuid, uniqueGuid;   // lowercase 8-4-4-4-12
    uint64_t firstLba = 0, lastLba = 0;
    uint64_t offset = 0, size = 0;  // bytes
    bool isApfs = false;            // type GUID is Apple APFS (7C3457EF-0000-11AA-AA11-00306543ECAC)
};

struct DiskLayout {
    enum Kind { Unknown, Gpt, RawApfs } kind = Unknown;   // RawApfs: no partition table, container at offset 0
    uint32_t sectorSize = 0;
    bool usedBackupHeader = false;
    std::vector<Partition> partitions;
    std::string diagnostics;        // human-readable notes (why a table was rejected, MBR-only, etc.)
};

DiskLayout probeLayout(BlockSource &src);
bool hasApfsMagic(BlockSource &src, uint64_t offset);   // "NXSB" at offset+32

uint32_t crc32(const void *data, size_t len);
extern const char *const kApfsTypeGuid;
}
