#include "rofs.hpp"
#include "textutil.hpp"

namespace apfsbridge {

NodeInfo ReadOnlyFs::infoOf(const Entry &e) {
    NodeInfo i;
    i.isDirectory = e.isDirectory();
    i.isSymlink = e.isSymlink();
    i.size = i.isDirectory ? 0 : e.size();
    i.id = e.id();
    i.creation = posixNsToFiletime(e.creationTime());
    i.access = posixNsToFiletime(e.accessTime());
    i.write = posixNsToFiletime(e.modificationTime());
    i.change = posixNsToFiletime(e.changeTime());
    return i;
}

void ReadOnlyFs::ioFail(const std::exception &x) {
    ioErrors_++;
    if (deviceLost()) throw FsError(FsStatus::DeviceLost, std::string("device removed: ") + x.what());
    throw FsError(FsStatus::IoError, x.what());
}

std::string ReadOnlyFs::volumeName() const { std::lock_guard<std::mutex> l(mu_); return vol_.name(); }
std::optional<uint64_t> ReadOnlyFs::volumeBytesUsed() const { std::lock_guard<std::mutex> l(mu_); return vol_.usedBytes(); }

std::shared_ptr<OpenNode> ReadOnlyFs::open(const std::string &winPath) {
    if (deviceLost()) throw FsError(FsStatus::DeviceLost, "device removed");
    std::lock_guard<std::mutex> l(mu_);
    try {
        std::string p = normalizePath(winPath);
        std::optional<Entry> e = (p == "/") ? std::optional<Entry>(vol_.root()) : vol_.open(p);
        if (!e) throw FsError(FsStatus::NotFound, "not found: " + p);
        NodeInfo i = infoOf(*e);
        return std::make_shared<OpenNode>(std::move(*e), i);
    } catch (const FsError &) { throw; }
    catch (const std::exception &x) { ioFail(x); }
}

size_t ReadOnlyFs::read(OpenNode &n, uint64_t offset, void *buf, size_t len) {
    if (n.info.isDirectory) throw FsError(FsStatus::IsADirectory, "is a directory");
    if (offset >= n.info.size) return 0;
    if (len > n.info.size - offset) len = (size_t)(n.info.size - offset);
    if (deviceLost()) throw FsError(FsStatus::DeviceLost, "device removed");
    std::lock_guard<std::mutex> l(mu_);
    try { return n.entry.read(offset, buf, len); }
    catch (const std::exception &x) { ioFail(x); }
}

void ReadOnlyFs::listDirectory(OpenNode &n, const std::function<bool(const std::string &, const NodeInfo &)> &cb) {
    if (!n.info.isDirectory) throw FsError(FsStatus::NotADirectory, "not a directory");
    std::lock_guard<std::mutex> l(mu_);
    try {
        for (const Entry &c : n.entry.children())
            if (!cb(c.name(), infoOf(c))) break;
    } catch (const FsError &) { throw; }
    catch (const std::exception &x) { ioFail(x); }
}

} // namespace apfsbridge
