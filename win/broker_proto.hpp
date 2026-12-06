// Wire protocol between the unprivileged app (GUI/CLI) and the elevated helper (apfsbridge-helper.exe).
// The helper exists only to read raw disks, so the protocol has exactly two operations and NO write operation:
//   Open  - open \\.\PhysicalDrive<arg> read-only; reply value = size in bytes
//   Read  - read <length> bytes at <offset>;       reply payload = the bytes
// Portable header (no Windows types) so it can be unit-tested on macOS.
#pragma once
#include <cstdint>

namespace apfsbridge { namespace broker {

constexpr uint32_t MAGIC = 0x42465041;           // 'APFB'
constexpr uint32_t VERSION = 1;
constexpr uint32_t MAX_READ = 1u << 20;          // 1 MiB per request
constexpr uint32_t MAX_DRIVE = 63;               // PhysicalDrive0..63
constexpr uint32_t MAX_ERROR_TEXT = 512;

enum Op : uint32_t { OpOpen = 1, OpRead = 2 };
enum Status : int32_t { Ok = 0, ErrFailed = 1, ErrDeviceLost = 2, ErrBadRequest = 3 };

#pragma pack(push, 1)
struct Request {
    uint32_t magic, version, op, arg;            // arg: drive number for Open
    uint64_t offset;
    uint32_t length;                             // bytes wanted for Read
    uint32_t reserved;
};
struct Response {
    uint32_t magic;
    int32_t status;
    uint32_t length;                             // payload bytes that follow (data for Read, text for errors)
    uint32_t reserved;
    uint64_t value;                              // Open: size in bytes
};
#pragma pack(pop)
static_assert(sizeof(Request) == 32, "wire layout");
static_assert(sizeof(Response) == 24, "wire layout");

// Returns empty string if valid, else a reason.
inline const char *validate(const Request &r) {
    if (r.magic != MAGIC) return "bad magic";
    if (r.version != VERSION) return "unsupported protocol version";
    if (r.op == OpOpen) return r.arg <= MAX_DRIVE ? "" : "drive number out of range";
    if (r.op == OpRead) return r.length <= MAX_READ ? "" : "read too large";
    return "unknown operation";
}

}} // namespace
