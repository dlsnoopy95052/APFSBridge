#include "apfs_meta.hpp"
#include <cstring>

namespace apfsbridge {

static uint32_t rd32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint64_t rd64(const uint8_t *p) { return rd32(p) | (uint64_t)rd32(p + 4) << 32; }
static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

uint64_t fletcher64(const uint8_t *data, size_t len) {
    // Checksum covers everything after the 8-byte checksum field.
    uint64_t sum1 = 0, sum2 = 0; const uint64_t mod = 0xFFFFFFFFull;
    for (size_t i = 8; i + 4 <= len; i += 4) { sum1 = (sum1 + rd32(data + i)) % mod; sum2 = (sum2 + sum1) % mod; }
    uint64_t c1 = mod - ((sum1 + sum2) % mod), c2 = mod - ((sum1 + c1) % mod);
    return (c2 << 32) | c1;
}
static bool checksumOk(const uint8_t *blk, size_t bs) { return fletcher64(blk, bs) == rd64(blk); }

uint64_t ContainerMeta::approxFreeBytes() const {
    uint64_t used = 0; for (auto &v : volumes) used += v.allocBlocks * blockSize;
    uint64_t cap = capacityBytes(); return cap > used ? cap - used : 0;
}

VolumeSpace volumeSpace(const ContainerMeta &m, const std::string &uuid) {
    VolumeSpace s;
    if (!m.valid) return s;
    for (auto &v : m.volumes) {
        if (v.uuid != uuid) continue;
        s.free = m.approxFreeBytes();
        s.total = v.allocBlocks * m.blockSize + s.free;
        s.known = true;
    }
    return s;
}

namespace {
struct Reader {
    BlockSource &src; uint32_t bs;
    bool block(uint64_t paddr, std::vector<uint8_t> &out) {
        out.resize(bs);
        return src.read(paddr * bs, out.data(), bs) == bs && checksumOk(out.data(), bs);
    }
};

// Looks up (oid, <= xid) in an omap B-tree rooted at physical block `root`; returns paddr or 0.
bool omapLookup(Reader &r, uint64_t omapPhysBlock, uint64_t oid, uint64_t xid, uint64_t &paddr, std::string &err) {
    std::vector<uint8_t> om;
    if (!r.block(omapPhysBlock, om)) { err = "object map block unreadable/bad checksum"; return false; }
    uint64_t node = rd64(&om[48]);                       // om_tree_oid (physical)
    for (int depth = 0; depth < 16; depth++) {
        std::vector<uint8_t> n;
        if (!r.block(node, n)) { err = "omap tree node unreadable/bad checksum"; return false; }
        uint16_t flags = rd16(&n[32]), level = rd16(&n[34]); uint32_t nkeys = rd32(&n[36]);
        uint16_t tocOff = rd16(&n[40]), tocLen = rd16(&n[42]);
        bool root = flags & 1, fixed = flags & 4;
        if (!fixed) { err = "unexpected non-fixed omap node"; return false; }
        size_t keyArea = 56 + tocOff + tocLen;
        size_t valEnd = r.bs - (root ? 40 : 0);
        int best = -1;
        for (uint32_t i = 0; i < nkeys; i++) {
            const uint8_t *toc = &n[56 + tocOff + (size_t)i * 4];
            size_t ko = keyArea + rd16(toc);
            if (ko + 16 > n.size()) { err = "corrupt omap key offset"; return false; }
            uint64_t koid = rd64(&n[ko]), kxid = rd64(&n[ko + 8]);
            if (koid < oid || (koid == oid && kxid <= xid)) best = (int)i; else break;
        }
        if (best < 0) { err = "oid not found in object map"; return false; }
        const uint8_t *toc = &n[56 + tocOff + (size_t)best * 4];
        size_t vo = valEnd - rd16(toc + 2);
        if (level > 0) { if (vo + 8 > n.size()) { err = "corrupt omap val"; return false; } node = rd64(&n[vo]); continue; }
        size_t ko = keyArea + rd16(toc);
        if (rd64(&n[ko]) != oid) { err = "oid not found in object map"; return false; }
        if (vo + 16 > n.size()) { err = "corrupt omap val"; return false; }
        paddr = rd64(&n[vo + 8]);
        return true;
    }
    err = "omap tree too deep"; return false;
}
} // namespace

ContainerMeta readContainerMeta(BlockSource &src) {
    ContainerMeta m;
    try {
        uint8_t head[4096];
        if (src.read(0, head, sizeof head) < 64 || memcmp(head + 32, "NXSB", 4) != 0) { m.error = "no APFS container superblock"; return m; }
        uint32_t bs = rd32(head + 36);
        if (bs < 4096 || bs > 65536 || (bs & (bs - 1))) { m.error = "implausible block size"; return m; }
        Reader r{src, bs};
        std::vector<uint8_t> best; uint64_t bestXid = 0;
        std::vector<uint8_t> b0(bs);
        if (src.read(0, b0.data(), bs) == bs && checksumOk(b0.data(), bs)) { best = b0; bestXid = rd64(&b0[16]); }
        // Latest checkpoint superblock lives in the checkpoint descriptor area.
        uint32_t descBlocks = rd32(&b0[104]) & 0x7FFFFFFF; uint64_t descBase = rd64(&b0[112]);
        if (!(rd32(&b0[104]) & 0x80000000) && descBlocks && descBlocks < 65536) {
            std::vector<uint8_t> blk;
            for (uint32_t i = 0; i < descBlocks; i++) {
                if (!r.block(descBase + i, blk)) continue;
                if ((rd32(&blk[24]) & 0xFFFF) != 1 || memcmp(&blk[32], "NXSB", 4) != 0) continue;   // NX_SUPERBLOCK objects only
                uint64_t x = rd64(&blk[16]);
                if (x > bestXid) { bestXid = x; best = blk; }
            }
        }
        if (best.empty()) { m.error = "no valid container superblock (bad checksums)"; return m; }
        const uint8_t *sb = best.data();
        m.blockSize = bs; m.blockCount = rd64(sb + 40); m.xid = bestXid; m.incompatFeatures = rd64(sb + 64);
        m.fusion = m.incompatFeatures & 0x100;
        uint64_t omapOid = rd64(sb + 160);
        uint32_t maxFs = rd32(sb + 180); if (maxFs > 100) maxFs = 100;
        for (uint32_t i = 0; i < maxFs; i++) {
            uint64_t fsOid = rd64(sb + 184 + 8 * i);
            if (!fsOid) continue;
            uint64_t paddr; std::string err;
            if (!omapLookup(r, omapOid, fsOid, bestXid, paddr, err)) { m.error = "volume " + std::to_string(i) + ": " + err; continue; }
            std::vector<uint8_t> vb;
            if (!r.block(paddr, vb) || memcmp(&vb[32], "APSB", 4) != 0) { m.error = "volume " + std::to_string(i) + ": bad volume superblock"; continue; }
            VolumeMeta v;
            char u[40]; const uint8_t *g = &vb[240];
            snprintf(u, sizeof u, "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
                     g[0], g[1], g[2], g[3], g[4], g[5], g[6], g[7], g[8], g[9], g[10], g[11], g[12], g[13], g[14], g[15]);
            v.uuid = u;
            v.allocBlocks = rd64(&vb[88]);
            v.numFiles = rd64(&vb[184]); v.numDirs = rd64(&vb[192]); v.numSnapshots = rd64(&vb[216]);
            v.incompatFeatures = rd64(&vb[56]); v.fsFlags = rd64(&vb[264]);
            v.encrypted = !(v.fsFlags & 1);                              // APFS_FS_UNENCRYPTED = 0x1
            size_t nl = 0; while (nl < 256 && vb[704 + nl]) nl++;
            v.name.assign((const char *)&vb[704], nl);
            m.volumes.push_back(std::move(v));
        }
        m.valid = true;
    } catch (const IoError &e) { m.error = e.what(); }
    return m;
}
}
