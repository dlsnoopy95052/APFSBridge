#include "probe.hpp"
#include "apfs.hpp"
#include <cstdio>
#include <map>

namespace apfsbridge {

std::string humanBytes(uint64_t b) {
    char buf[64]; const char *u[] = {"B", "KiB", "MiB", "GiB", "TiB"}; double v = (double)b; int i = 0;
    while (v >= 1024 && i < 4) { v /= 1024; i++; }
    if (i == 0) snprintf(buf, sizeof buf, "%llu B", (unsigned long long)b); else snprintf(buf, sizeof buf, "%.2f %s", v, u[i]);
    return buf;
}

static ContainerSummary summarize(std::shared_ptr<BlockSource> win, int partIndex, const std::string &partName, uint64_t off, uint64_t size) {
    ContainerSummary c; c.partitionIndex = partIndex; c.partitionName = partName; c.offset = off; c.size = size;
    ContainerMeta meta = readContainerMeta(*win);
    if (meta.valid || meta.blockSize) { c.capacityBytes = meta.capacityBytes(); c.approxFreeBytes = meta.approxFreeBytes(); c.fusion = meta.fusion; }
    if (!meta.error.empty()) c.error = meta.error;
    std::map<std::string, const VolumeMeta *> byUuid; for (auto &v : meta.volumes) byUuid[v.uuid] = &v;
    try {
        Container cont = Container::openSource(win);
        for (int i = 0; i < cont.volumeCount(); i++) {
            Volume v = cont.volume(i);
            VolumeSummary s; s.index = i; s.name = v.name(); s.uuid = v.uuid(); s.locked = v.isLocked(); s.encrypted = s.locked;
            auto it = byUuid.find(s.uuid);
            if (it != byUuid.end()) {
                const VolumeMeta &m = *it->second;
                s.usedBytes = m.allocBlocks * meta.blockSize; s.files = m.numFiles; s.directories = m.numDirs; s.snapshots = m.numSnapshots;
                s.encrypted = s.encrypted || m.encrypted;
            }
            c.volumes.push_back(std::move(s));
        }
    } catch (const std::exception &e) {
        if (c.error.empty()) c.error = e.what();
        if (c.volumes.empty()) for (auto &m : meta.volumes) {   // fall back to our own reader so the user still sees something
            VolumeSummary s; s.index = (int)c.volumes.size(); s.name = m.name; s.uuid = m.uuid; s.encrypted = m.encrypted; s.locked = m.encrypted;
            s.usedBytes = m.allocBlocks * meta.blockSize; s.files = m.numFiles; s.directories = m.numDirs; s.snapshots = m.numSnapshots;
            c.volumes.push_back(std::move(s));
        }
    }
    return c;
}

DeviceSummary probeDevice(std::shared_ptr<BlockSource> dev) {
    DeviceSummary d; d.source = dev->describe(); d.size = dev->size();
    d.layout = probeLayout(*dev);
    if (d.layout.kind == DiskLayout::RawApfs) {
        d.containers.push_back(summarize(dev, 0, "", 0, dev->size()));
    } else if (d.layout.kind == DiskLayout::Gpt) {
        for (auto &p : d.layout.partitions) {
            bool apfs = p.isApfs || hasApfsMagic(*dev, p.offset);
            if (!apfs) continue;
            if (!p.isApfs) d.layout.diagnostics += "partition " + std::to_string(p.index) + " has an APFS container but an unexpected type GUID\n";
            d.containers.push_back(summarize(makeWindow(dev, p.offset, p.size), p.index, p.name, p.offset, p.size));
        }
    }
    return d;
}

std::shared_ptr<BlockSource> selectContainer(std::shared_ptr<BlockSource> dev, int partitionIndex, DeviceSummary *out) {
    DeviceSummary d = probeDevice(dev);
    if (out) *out = d;
    if (d.containers.empty()) throw std::runtime_error("no APFS container found on " + d.source + (d.layout.diagnostics.empty() ? "" : "\n" + d.layout.diagnostics));
    const ContainerSummary *pick = nullptr;
    if (partitionIndex == 0) {
        if (d.containers.size() > 1) throw std::runtime_error("several APFS partitions found; choose one with --partition <n> (see 'info')");
        pick = &d.containers[0];
    } else {
        for (auto &c : d.containers) if (c.partitionIndex == partitionIndex) pick = &c;
        if (!pick) throw std::runtime_error("partition " + std::to_string(partitionIndex) + " is not an APFS container");
    }
    return pick->partitionIndex == 0 ? dev : makeWindow(dev, pick->offset, pick->size);
}
}
