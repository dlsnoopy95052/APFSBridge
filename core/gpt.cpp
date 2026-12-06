#include "gpt.hpp"
#include "textutil.hpp"
#include <cstring>
#include <vector>

namespace apfsbridge {

const char *const kApfsTypeGuid = "7c3457ef-0000-11aa-aa11-00306543ecac";

uint32_t crc32(const void *data, size_t len) {
    static uint32_t table[256]; static bool init = false;
    if (!init) { for (uint32_t i = 0; i < 256; i++) { uint32_t c = i; for (int k = 0; k < 8; k++) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1; table[i] = c; } init = true; }
    uint32_t c = 0xFFFFFFFFu; const uint8_t *p = (const uint8_t *)data;
    for (size_t i = 0; i < len; i++) c = table[(c ^ p[i]) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

static uint32_t rd32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint64_t rd64(const uint8_t *p) { return rd32(p) | (uint64_t)rd32(p + 4) << 32; }
static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

static std::string guidStr(const uint8_t *g) {   // GPT GUIDs are mixed-endian on disk
    char b[40];
    snprintf(b, sizeof b, "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
             g[3], g[2], g[1], g[0], g[5], g[4], g[7], g[6], g[8], g[9], g[10], g[11], g[12], g[13], g[14], g[15]);
    return b;
}

bool hasApfsMagic(BlockSource &src, uint64_t offset) {
    uint8_t b[40];
    try { if (src.read(offset, b, sizeof b) != sizeof b) return false; } catch (const IoError &) { return false; }
    return memcmp(b + 32, "NXSB", 4) == 0;
}

// Try to read a GPT header at `lba` using `ss`-byte sectors. Returns true if header + entries are valid.
static bool tryHeader(BlockSource &src, uint32_t ss, uint64_t lba, DiskLayout &out, std::string &why) {
    std::vector<uint8_t> h(ss);
    if (src.read(lba * ss, h.data(), ss) != ss) { why = "short read of header"; return false; }
    if (memcmp(h.data(), "EFI PART", 8) != 0) { why = "no GPT signature"; return false; }
    uint32_t hsize = rd32(&h[12]);
    if (hsize < 92 || hsize > ss) { why = "bad GPT header size"; return false; }
    uint32_t crc = rd32(&h[16]);
    std::vector<uint8_t> tmp(h.begin(), h.begin() + hsize);
    memset(&tmp[16], 0, 4);
    if (crc32(tmp.data(), hsize) != crc) { why = "GPT header CRC mismatch"; return false; }
    uint64_t entriesLba = rd64(&h[72]); uint32_t n = rd32(&h[80]), esz = rd32(&h[84]), ecrc = rd32(&h[88]);
    if (esz < 128 || esz > 4096 || n == 0 || n > 4096) { why = "implausible GPT entry table"; return false; }
    size_t bytes = (size_t)n * esz;
    std::vector<uint8_t> e(bytes);
    if (src.read(entriesLba * ss, e.data(), bytes) != bytes) { why = "short read of entry table"; return false; }
    if (crc32(e.data(), bytes) != ecrc) { why = "GPT entry table CRC mismatch"; return false; }
    out.partitions.clear();
    for (uint32_t i = 0; i < n; i++) {
        const uint8_t *p = &e[(size_t)i * esz];
        bool empty = true; for (int k = 0; k < 16; k++) if (p[k]) { empty = false; break; }
        if (empty) continue;
        Partition part; part.index = (int)i + 1;
        part.typeGuid = guidStr(p); part.uniqueGuid = guidStr(p + 16);
        part.firstLba = rd64(p + 32); part.lastLba = rd64(p + 40);
        if (part.lastLba < part.firstLba) continue;
        part.offset = part.firstLba * ss; part.size = (part.lastLba - part.firstLba + 1) * ss;
        if (part.offset + part.size > src.size()) { out.diagnostics += "partition " + std::to_string(part.index) + " extends past end of disk; skipped\n"; continue; }
        std::u16string nm; for (int k = 0; k < 36; k++) { char16_t c = rd16(p + 56 + 2 * k); if (!c) break; nm += c; }
        part.name = utf16ToUtf8(nm.data(), nm.size());
        part.isApfs = part.typeGuid == kApfsTypeGuid;
        out.partitions.push_back(std::move(part));
    }
    out.sectorSize = ss;
    return true;
}

DiskLayout probeLayout(BlockSource &src) {
    DiskLayout L;
    std::string note;
    for (uint32_t ss : {512u, 4096u}) {
        if (src.size() < (uint64_t)ss * 3) continue;
        std::string why;
        L = DiskLayout();
        if (tryHeader(src, ss, 1, L, why)) { L.kind = DiskLayout::Gpt; return L; }
        if (why != "no GPT signature") note += "primary GPT (" + std::to_string(ss) + "-byte sectors): " + why + "\n";
        // backup header in the last sector
        L = DiskLayout();
        uint64_t last = src.size() / ss - 1; std::string why2;
        if (tryHeader(src, ss, last, L, why2)) { L.kind = DiskLayout::Gpt; L.usedBackupHeader = true;
            L.diagnostics += "primary GPT unusable; using backup header\n"; return L; }
    }
    L = DiskLayout(); L.diagnostics = note;
    if (hasApfsMagic(src, 0)) { L.kind = DiskLayout::RawApfs; return L; }
    // MBR-only disks: report clearly instead of guessing.
    uint8_t mbr[512];
    if (src.size() >= 512 && src.read(0, mbr, 512) == 512 && mbr[510] == 0x55 && mbr[511] == 0xAA)
        L.diagnostics += "MBR partition table without a valid GPT: APFS requires GPT; not supported\n";
    else L.diagnostics += "no GPT and no APFS container signature found\n";
    return L;
}
}
