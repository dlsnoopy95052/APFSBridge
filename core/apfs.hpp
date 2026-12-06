// Thin read-only C++ wrapper around libfsapfs. Portable (macOS + Windows).
// This layer exposes NO write operations by design.
#pragma once
#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>
#include "blocksource.hpp"

// libfsapfs handle types are typedefs of intptr_t (opaque); keep the C header out of this one.
using libfsapfs_container_t = intptr_t;
using libfsapfs_volume_t = intptr_t;
using libfsapfs_file_entry_t = intptr_t;

namespace apfsbridge {

struct ApfsError : std::runtime_error { using std::runtime_error::runtime_error; };

class Entry {
public:
    ~Entry();
    Entry(Entry &&) noexcept;
    Entry &operator=(Entry &&) noexcept;
    Entry(const Entry &) = delete;
    Entry &operator=(const Entry &) = delete;

    std::string name() const;                 // UTF-8
    uint16_t mode() const;                    // POSIX st_mode
    bool isDirectory() const;
    bool isSymlink() const;
    bool isRegular() const;
    uint64_t size() const;
    uint64_t id() const;                      // inode number
    // POSIX time in nanoseconds since 1970-01-01 UTC (0 if unavailable)
    int64_t creationTime() const;
    int64_t modificationTime() const;
    int64_t accessTime() const;
    int64_t changeTime() const;
    std::vector<Entry> children() const;      // directory only
    // Reads up to len bytes at offset. Returns bytes read (0 at EOF). Throws on error.
    size_t read(uint64_t offset, void *buf, size_t len) const;
private:
    friend class Volume;
    explicit Entry(libfsapfs_file_entry_t *e) : e_(e) {}
    libfsapfs_file_entry_t *e_;
};

class Volume {
public:
    ~Volume();
    Volume(Volume &&) noexcept;
    Volume(const Volume &) = delete;
    std::string name() const;                 // UTF-8
    std::string uuid() const;                 // lowercase, 8-4-4-4-12
    bool isLocked() const;                    // encrypted and not unlocked
    bool unlock(const std::string &password); // supported; returns false on wrong password
    Entry root() const;                       // throws if locked
    // Bytes used by this volume, or nullopt if unknown. NOTE: libfsapfs 20261030 does not implement
    // volume sizes (libfsapfs_volume_get_size is a stub that always fails), so this is currently always nullopt.
    std::optional<uint64_t> usedBytes() const;
    // Looks up an absolute '/'-separated UTF-8 path. nullopt if it does not exist.
    std::optional<Entry> open(const std::string &path) const;
private:
    friend class Container;
    explicit Volume(libfsapfs_volume_t *v) : v_(v) {}
    libfsapfs_volume_t *v_;
};

class Container {
public:
    // Opens a raw APFS container (image file or block device) read-only.
    static Container openFile(const std::string &path);
    // Opens a container that starts at offset 0 of `src` (use makeWindow for a partition). Read-only.
    static Container openSource(std::shared_ptr<BlockSource> src);
    std::shared_ptr<BlockSource> source() const { return src_; }
    ~Container();
    Container(Container &&) noexcept;
    Container(const Container &) = delete;
    uint64_t size() const;
    int volumeCount() const;
    Volume volume(int index) const;
private:
    Container(libfsapfs_container_t *c, std::shared_ptr<BlockSource> s, intptr_t *bfio) : c_(c), src_(std::move(s)), bfio_(bfio) {}
    libfsapfs_container_t *c_;
    std::shared_ptr<BlockSource> src_;
    intptr_t *bfio_ = nullptr;
};

const char *libraryVersion();

} // namespace apfsbridge
