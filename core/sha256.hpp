// Minimal streaming SHA-256 (FIPS 180-4). Portable, no dependencies.
#pragma once
#include <cstdint>
#include <cstddef>
#include <string>

namespace apfsbridge {
class Sha256 {
public:
    Sha256();
    void update(const void *data, size_t len);
    std::string finalHex();   // lowercase hex; object must not be reused afterwards
private:
    void block(const uint8_t *p);
    uint32_t h_[8];
    uint8_t buf_[64];
    size_t buflen_ = 0;
    uint64_t total_ = 0;
};
}
