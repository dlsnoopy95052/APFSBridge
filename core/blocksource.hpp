// Read-only byte-addressable sources (image file, physical drive, partition window).
// There is intentionally no write method anywhere in this interface.
#pragma once
#include <atomic>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>

namespace apfsbridge {

struct IoError : std::runtime_error { using std::runtime_error::runtime_error; };
struct DeviceLostError : IoError { using IoError::IoError; };   // media removed / USB unplugged

class BlockSource {
public:
    virtual ~BlockSource() = default;
    virtual uint64_t size() const = 0;
    // Reads up to len bytes at offset; returns bytes read (short only at end of source).
    // Throws IoError (or DeviceLostError) on failure. Must be safe for concurrent calls.
    virtual size_t read(uint64_t offset, void *buf, size_t len) = 0;
    virtual std::string describe() const = 0;
    bool lost() const { return lost_.load(); }
    void markLost() { lost_.store(true); }
protected:
    std::atomic<bool> lost_{false};
};

// Image file or (on Windows) a raw device path such as \\.\PhysicalDrive2. Opened read-only.
// Raw devices are wrapped so that every underlying read is sector-aligned.
std::shared_ptr<BlockSource> openReadOnly(const std::string &utf8Path);

// Rounds every read to sector boundaries on the inner source (needed for Windows raw disks).
std::shared_ptr<BlockSource> makeAligned(std::shared_ptr<BlockSource> inner, uint32_t sectorSize);

// A [offset, offset+length) window of another source (e.g. one GPT partition).
std::shared_ptr<BlockSource> makeWindow(std::shared_ptr<BlockSource> inner, uint64_t offset, uint64_t length);

#ifdef _WIN32
// Optional hook: when set, raw device paths (\\\\.\\...) are opened through it instead of directly. The unprivileged
// GUI/CLI install a broker that forwards reads to the elevated helper process (see win/broker.hpp).
using RawDeviceOpener = std::shared_ptr<BlockSource> (*)(const std::string &path);
void setRawDeviceOpener(RawDeviceOpener opener);

// Raw read-only access to a physical drive by number. sectorSize/size are discovered via IOCTLs.
std::shared_ptr<BlockSource> openPhysicalDrive(int number);
#endif

} // namespace apfsbridge
