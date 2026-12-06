// Device-layer tests (portable; run on macOS): GPT parsing, sector alignment, probe/capacity, disconnects.
// Image-backed tests need build/testdata/{test.img,test-gpt.img}; pass the testdata directory as argv[1].
#include "../core/apfs.hpp"
#include "../core/apfs_meta.hpp"
#include "../core/gpt.hpp"
#include "../core/probe.hpp"
#include "../core/rofs.hpp"
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace apfsbridge;
static int fails = 0, passes = 0;
#define EXPECT(cond) do { if (cond) passes++; else { fails++; printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); } } while (0)

struct MemSource : BlockSource {
    std::vector<uint8_t> d;
    explicit MemSource(size_t n) : d(n, 0) {}
    uint64_t size() const override { return d.size(); }
    std::string describe() const override { return "mem"; }
    size_t read(uint64_t off, void *buf, size_t len) override {
        if (off >= d.size()) return 0; if (len > d.size() - off) len = d.size() - off;
        memcpy(buf, &d[off], len); return len; }
};
// Behaves like a raw Windows disk: unaligned offset or length is an error.
struct StrictSource : BlockSource {
    std::shared_ptr<BlockSource> in; uint32_t sec; int violations = 0;
    StrictSource(std::shared_ptr<BlockSource> i, uint32_t s) : in(std::move(i)), sec(s) {}
    uint64_t size() const override { return in->size(); }
    std::string describe() const override { return in->describe(); }
    size_t read(uint64_t off, void *buf, size_t len) override {
        if (off % sec || len % sec) { violations++; throw IoError("unaligned read on raw device"); }
        return in->read(off, buf, len); }
};
struct UnplugSource : BlockSource {
    std::shared_ptr<BlockSource> in; int okReads;
    UnplugSource(std::shared_ptr<BlockSource> i, int n) : in(std::move(i)), okReads(n) {}
    uint64_t size() const override { return in->size(); }
    std::string describe() const override { return in->describe(); }
    size_t read(uint64_t off, void *buf, size_t len) override {
        if (okReads-- <= 0) { markLost(); throw DeviceLostError("unplugged"); }
        return in->read(off, buf, len); }
};

static void w32(uint8_t *p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i)); }
static void w64(uint8_t *p, uint64_t v) { for (int i = 0; i < 8; i++) p[i] = (uint8_t)(v >> (8 * i)); }
static const uint8_t APFS_GUID[16] = {0xEF,0x57,0x34,0x7C,0x00,0x00,0xAA,0x11,0xAA,0x11,0x00,0x30,0x65,0x43,0xEC,0xAC};
static const uint8_t DATA_GUID[16] = {0xA2,0xA0,0xD0,0xEB,0xE5,0xB9,0x33,0x44,0x87,0xC0,0x68,0xB6,0xB7,0x26,0x99,0xC7};

static void putHeader(MemSource &m, uint32_t ss, uint64_t myLba, uint64_t altLba, uint64_t entLba, const std::vector<uint8_t> &ents, uint64_t lastUsable) {
    uint8_t *h = &m.d[myLba * ss]; memset(h, 0, 92);
    memcpy(h, "EFI PART", 8); w32(h + 8, 0x00010000); w32(h + 12, 92);
    w64(h + 24, myLba); w64(h + 32, altLba); w64(h + 40, 34); w64(h + 48, lastUsable);
    w64(h + 72, entLba); w32(h + 80, 128); w32(h + 84, 128); w32(h + 88, crc32(ents.data(), ents.size()));
    w32(h + 16, 0); w32(h + 16, crc32(h, 92));
    memcpy(&m.d[entLba * ss], ents.data(), ents.size());
}
// Disk with partition 1 (non-APFS) and partition 3 (APFS), slot 2 empty.
static std::shared_ptr<MemSource> makeGpt(uint32_t ss, uint64_t sectors, uint64_t apfsFirst, uint64_t apfsLast) {
    auto m = std::make_shared<MemSource>((size_t)(sectors * ss));
    std::vector<uint8_t> ents(128 * 128, 0);
    auto put = [&](int slot, const uint8_t *type, uint64_t f, uint64_t l, const char16_t *name) {
        uint8_t *e = &ents[slot * 128]; memcpy(e, type, 16); e[16] = (uint8_t)(slot + 1);
        w64(e + 32, f); w64(e + 40, l); for (int i = 0; name[i]; i++) { e[56 + 2*i] = name[i] & 0xFF; e[57 + 2*i] = name[i] >> 8; } };
    put(0, DATA_GUID, 2048, 4095, u"Data");
    put(2, APFS_GUID, apfsFirst, apfsLast, u"My APFS 中");
    uint64_t entSectors = (ents.size() + ss - 1) / ss, last = sectors - 1;
    putHeader(*m, ss, 1, last, 2, ents, last - entSectors - 1);
    putHeader(*m, ss, last, 1, last - entSectors, ents, last - entSectors - 1);
    return m;
}

static void testGpt() {
    EXPECT(crc32("123456789", 9) == 0xCBF43926u);
    for (uint32_t ss : {512u, 4096u}) {
        uint64_t sectors = (64ull << 20) / ss;
        auto m = makeGpt(ss, sectors, 8192 * 512 / ss, 8192 * 512 / ss + 1000);
        DiskLayout L = probeLayout(*m);
        EXPECT(L.kind == DiskLayout::Gpt); EXPECT(L.sectorSize == ss); EXPECT(!L.usedBackupHeader);
        EXPECT(L.partitions.size() == 2);
        if (L.partitions.size() == 2) {
            EXPECT(L.partitions[0].index == 1 && !L.partitions[0].isApfs && L.partitions[0].name == "Data");
            EXPECT(L.partitions[1].index == 3 && L.partitions[1].isApfs);
            EXPECT(L.partitions[1].typeGuid == kApfsTypeGuid);
            EXPECT(L.partitions[1].offset == 8192ull * 512 && L.partitions[1].size == 1001ull * ss);
            EXPECT(L.partitions[1].name == "My APFS \xE4\xB8\xAD");
        }
        // corrupt primary header -> backup is used
        auto c1 = makeGpt(ss, sectors, 8192 * 512 / ss, 8192 * 512 / ss + 1000); c1->d[ss + 40] ^= 0xFF;
        DiskLayout L1 = probeLayout(*c1);
        EXPECT(L1.kind == DiskLayout::Gpt && L1.usedBackupHeader && L1.partitions.size() == 2);
        // corrupt primary entry table -> backup is used
        auto c2 = makeGpt(ss, sectors, 8192 * 512 / ss, 8192 * 512 / ss + 1000); c2->d[2 * ss + 5] ^= 0xFF;
        EXPECT(probeLayout(*c2).usedBackupHeader);
        // corrupt both -> unknown, with a diagnostic
        auto c3 = makeGpt(ss, sectors, 8192 * 512 / ss, 8192 * 512 / ss + 1000); c3->d[ss + 40] ^= 0xFF; c3->d[(sectors - 1) * ss + 40] ^= 0xFF;
        DiskLayout L3 = probeLayout(*c3);
        EXPECT(L3.kind == DiskLayout::Unknown && L3.diagnostics.find("CRC") != std::string::npos);
        // partition running past the end of the disk is skipped, not trusted
        auto c4 = makeGpt(ss, sectors, 8192 * 512 / ss, sectors + 10);
        DiskLayout L4 = probeLayout(*c4);
        EXPECT(L4.kind == DiskLayout::Gpt && L4.partitions.size() == 1 && L4.diagnostics.find("past end") != std::string::npos);
    }
    MemSource blank(1 << 20);
    EXPECT(probeLayout(blank).kind == DiskLayout::Unknown);
    MemSource mbr(1 << 20); mbr.d[510] = 0x55; mbr.d[511] = 0xAA;
    DiskLayout Lm = probeLayout(mbr);
    EXPECT(Lm.kind == DiskLayout::Unknown && Lm.diagnostics.find("MBR") != std::string::npos);
    MemSource tiny(100);
    EXPECT(probeLayout(tiny).kind == DiskLayout::Unknown);          // must not crash on tiny sources
}

static std::string readAll(ReadOnlyFs &fs, const std::string &path) {
    auto n = fs.open(path); std::string out(n->info.size, '\0');
    size_t r = n->info.size ? fs.read(*n, 0, &out[0], out.size()) : 0; out.resize(r); return out;
}

static void testAlignment(const std::string &dir) {
    auto raw = openReadOnly(dir + "/test.img");
    auto strict = std::make_shared<StrictSource>(raw, 4096);
    auto al = makeAligned(strict, 4096);
    std::vector<uint8_t> a(50), b(50);
    EXPECT(al->read(1000, a.data(), 50) == 50 && raw->read(1000, b.data(), 50) == 50 && a == b);
    std::vector<uint8_t> big1(3u << 20), big2(3u << 20);                 // crosses the 1 MiB internal chunk limit
    EXPECT(al->read(4096 * 7 + 13, big1.data(), big1.size()) == big1.size());
    EXPECT(raw->read(4096 * 7 + 13, big2.data(), big2.size()) == big2.size() && big1 == big2);
    uint8_t t[64];
    EXPECT(al->read(al->size() - 10, t, 64) == 10);                       // short read at end of device
    EXPECT(al->read(al->size() + 100, t, 64) == 0);
    // Control: without the aligner the strict device really does reject unaligned reads (so the checks above mean something).
    bool rejected = false; try { strict->read(1000, a.data(), 50); } catch (const IoError &) { rejected = true; }
    EXPECT(rejected && strict->violations == 1);
    strict->violations = 0;
    // The whole APFS stack works through a strict 4096-aligned device, including big-file reads.
    auto cont = std::make_shared<Container>(Container::openSource(al));
    ReadOnlyFs fs(cont->volume(0), cont);
    EXPECT(readAll(fs, "\\hello.txt") == "hello apfs");
    auto big = fs.open("\\random_5MB.bin"); std::vector<char> tmp(5000000);
    EXPECT(fs.read(*big, 0, tmp.data(), tmp.size()) == tmp.size());
    EXPECT(strict->violations == 0);
}

static void testRealImages(const std::string &dir) {
    // capacity vs ground truth from `diskutil apfs list` (Capacity Consumed for VOL_ONE = 13,443,072 B at creation time)
    DeviceSummary d1 = probeDevice(openReadOnly(dir + "/test.img"));
    EXPECT(d1.layout.kind == DiskLayout::RawApfs && d1.containers.size() == 1);
    if (!d1.containers.empty()) {
        auto &c = d1.containers[0];
        EXPECT(c.capacityBytes == 8589934592ull); EXPECT(c.volumes.size() == 2);
        if (c.volumes.size() == 2) {
            EXPECT(c.volumes[0].name == "VOL_ONE" && c.volumes[1].name == "VOL_TWO");
            EXPECT(c.volumes[0].usedBytes && *c.volumes[0].usedBytes > 13000000 && *c.volumes[0].usedBytes < 14000000);
            EXPECT(!c.volumes[0].encrypted && !c.volumes[0].locked);
            EXPECT(c.volumes[0].uuid == "54f18aa8-683f-4677-8281-941b493215c1");
        }
    }
    {   // volumeSpace(): free = container unallocated, total = volume used + free (what Explorer's free-space bar uses)
        auto src = openReadOnly(dir + "/test.img");
        ContainerMeta meta = readContainerMeta(*src);
        VolumeSpace sp = volumeSpace(meta, "54f18aa8-683f-4677-8281-941b493215c1");
        EXPECT(sp.known);
        EXPECT(sp.free == meta.approxFreeBytes() && sp.free > 8000000000ull);
        EXPECT(sp.total > sp.free && sp.total - sp.free > 13000000 && sp.total - sp.free < 14000000);   // used ~13.4 MB
        EXPECT(!volumeSpace(meta, "00000000-0000-0000-0000-000000000000").known);
    }
    // GPT image created by hdiutil
    auto gimg = openReadOnly(dir + "/test-gpt.img");
    DeviceSummary d2 = probeDevice(gimg);
    EXPECT(d2.layout.kind == DiskLayout::Gpt && d2.containers.size() == 1);
    if (d2.containers.empty()) return;
    EXPECT(d2.containers[0].volumes.size() == 1 && d2.containers[0].volumes[0].name == "GPT_VOL");
    EXPECT(d2.containers[0].partitionIndex >= 1 && d2.containers[0].offset > 0);
    // Mount-path equivalent: select the partition, open it through a strict 512- and 4096-aligned device, read files.
    for (uint32_t ss : {512u, 4096u}) {
        auto strict = std::make_shared<StrictSource>(gimg, ss);
        auto dev = makeAligned(strict, ss);
        auto part = selectContainer(dev, 0);
        auto cont = std::make_shared<Container>(Container::openSource(part));
        ReadOnlyFs fs(cont->volume(0), cont);
        EXPECT(readAll(fs, "\\hello.txt") == "gpt hello");
        EXPECT(readAll(fs, "\\\xE6\x96\x87\xE6\xA1\xA3\\\xE8\xAF\xB4\xE6\x98\x8E.txt") == "\xE4\xBD\xA0\xE5\xA5\xBD GPT");
        EXPECT(strict->violations == 0);
    }
    bool threw = false; try { selectContainer(gimg, 99); } catch (const std::exception &) { threw = true; }
    EXPECT(threw);
}

static void testDisconnect(const std::string &dir) {
    auto unplug = std::make_shared<UnplugSource>(openReadOnly(dir + "/test.img"), 1 << 30);
    auto cont = std::make_shared<Container>(Container::openSource(unplug));
    ReadOnlyFs fs(cont->volume(0), cont);
    auto h = fs.open("\\random_5MB.bin");
    std::vector<char> buf(4096);
    EXPECT(fs.read(*h, 0, buf.data(), buf.size()) == buf.size());
    EXPECT(!fs.deviceLost());
    unplug->okReads = 0;                                            // pull the plug
    bool lost = false;
    try { fs.read(*h, 3000000, buf.data(), buf.size()); } catch (const FsError &e) { lost = e.status == FsStatus::DeviceLost; }
    EXPECT(lost); EXPECT(fs.deviceLost()); EXPECT(fs.ioErrorCount() >= 1);
    bool lost2 = false;
    try { fs.open("\\hello.txt"); } catch (const FsError &e) { lost2 = e.status == FsStatus::DeviceLost; }
    EXPECT(lost2);                                                   // later operations fail fast without touching the device
    // The lost flag also propagates through window/aligned decorators.
    auto u2 = std::make_shared<UnplugSource>(std::make_shared<MemSource>(8192), 0);
    auto w = makeWindow(makeAligned(u2, 512), 0, 4096);
    uint8_t x[16]; try { w->read(0, x, 16); } catch (const DeviceLostError &) {}
    EXPECT(w->lost());
}

static void testEncrypted(const std::string &dir) {
    std::string img = dir + "/test-enc.img";
    DeviceSummary d = probeDevice(openReadOnly(img));
    EXPECT(d.containers.size() == 1 && d.containers[0].volumes.size() == 2);
    if (d.containers[0].volumes.size() != 2) return;
    auto &plain = d.containers[0].volumes[0]; auto &sec = d.containers[0].volumes[1];
    EXPECT(plain.name == "PLAIN" && !plain.encrypted && !plain.locked);
    EXPECT(sec.name == "SECRET" && sec.encrypted && sec.locked);

    Container c = Container::openFile(img);
    Volume locked = c.volume(1);
    EXPECT(locked.isLocked());
    bool rootThrew = false; try { locked.root(); } catch (const ApfsError &) { rootThrew = true; }
    EXPECT(rootThrew);                                           // locked volume content is not accessible
    EXPECT(!c.volume(1).unlock("wrong password"));
    Volume v = c.volume(1);
    EXPECT(!v.isLocked() || v.unlock("apfsbridge-test-pw"));
    EXPECT(v.unlock("apfsbridge-test-pw"));
    EXPECT(!v.isLocked());
    auto cont = std::make_shared<Container>(Container::openFile(img));
    Volume v2 = cont->volume(1); EXPECT(v2.unlock("apfsbridge-test-pw"));
    ReadOnlyFs fs(std::move(v2), cont);
    EXPECT(readAll(fs, "\\secret.txt") == "top secret");
    EXPECT(readAll(fs, "\\\xE6\x9C\xBA\xE5\xAF\x86\\\xE6\x96\x87\xE4\xBB\xB6.txt") == "\xE6\x9C\xBA\xE5\xAF\x86\xE5\x86\x85\xE5\xAE\xB9");
}

int main(int argc, char **argv) {
    testGpt();
    if (argc > 1) {
        std::string dir = argv[1];
        try { testAlignment(dir); testRealImages(dir); testDisconnect(dir); testEncrypted(dir); }
        catch (const std::exception &e) { printf("FAIL exception: %s\n", e.what()); fails++; }
    } else printf("(image tests skipped)\n");
    printf("%d passed, %d failed\n", passes, fails);
    return fails ? 1 : 0;
}
