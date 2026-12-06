// Portable read-only filesystem view of one APFS volume.
// All libfsapfs access is serialized by one mutex (libfsapfs thread-safety for concurrent reads
// on one container is not assumed). There are deliberately no mutating methods.
#pragma once
#include "apfs.hpp"
#include <functional>
#include <mutex>

namespace apfsbridge {

enum class FsStatus { Ok, NotFound, NotADirectory, IsADirectory, IoError, WriteProtected, DeviceLost };

struct FsError : std::runtime_error {
    FsStatus status;
    FsError(FsStatus s, const std::string &m) : std::runtime_error(m), status(s) {}
};

struct NodeInfo {
    bool isDirectory = false;
    bool isSymlink = false;
    uint64_t size = 0;          // bytes (0 for directories)
    uint64_t id = 0;
    uint64_t creation = 0, access = 0, write = 0, change = 0;   // Windows FILETIME
};

class OpenNode {                // one open file/directory
public:
    OpenNode(Entry e, NodeInfo i) : entry(std::move(e)), info(i) {}
    Entry entry;
    NodeInfo info;
};

class ReadOnlyFs {
public:
    // `owner` keeps the Container alive for as long as the volume is used.
    explicit ReadOnlyFs(Volume &&v, std::shared_ptr<Container> owner = {}) : owner_(std::move(owner)), vol_(std::move(v)) {}
    std::string volumeName() const;
    std::optional<uint64_t> volumeBytesUsed() const;   // nullopt = unknown (see Volume::usedBytes)
    // `winPath` is a UTF-8 path using '\' or '/' separators.
    std::shared_ptr<OpenNode> open(const std::string &winPath);
    // Returns bytes read; 0 at/after EOF.
    size_t read(OpenNode &n, uint64_t offset, void *buf, size_t len);
    // Calls cb(name, info) for each child (excluding "." and ".."); stop early if cb returns false.
    void listDirectory(OpenNode &n, const std::function<bool(const std::string &, const NodeInfo &)> &cb);
    uint64_t ioErrorCount() const { return ioErrors_; }
    // True once the underlying device reported removal (USB unplugged). All later operations fail with DeviceLost.
    bool deviceLost() const { return owner_ && owner_->source() && owner_->source()->lost(); }
private:
    static NodeInfo infoOf(const Entry &e);
    [[noreturn]] void ioFail(const std::exception &x);   // caller holds mu_
    std::shared_ptr<Container> owner_;   // declared before vol_: destroyed after it
    Volume vol_;
    mutable std::mutex mu_;
    uint64_t ioErrors_ = 0;
};

} // namespace apfsbridge
