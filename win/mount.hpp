// Windows-only: mount a ReadOnlyFs as a drive letter through WinFsp (loaded at runtime).
#pragma once
#include "../core/rofs.hpp"
#include <memory>
#include <string>

namespace apfsbridge {

class WinFspMount {
public:
    // mountPoint like L"X:". Returns nullptr and sets `error` on failure.
    static std::unique_ptr<WinFspMount> start(std::shared_ptr<ReadOnlyFs> fs, uint64_t totalBytes, uint64_t freeBytes,
                                              const std::wstring &mountPoint, std::string &error);
    ~WinFspMount();                 // unmounts
    WinFspMount(const WinFspMount &) = delete;
    struct Impl;
private:
    WinFspMount() = default;
    std::unique_ptr<Impl> impl_;
};

// True if the WinFsp runtime DLL can be loaded.
bool winfspAvailable(std::string &detail);

} // namespace apfsbridge
