#include "blocksource.hpp"
#include "textutil.hpp"
#include <algorithm>
#include <cstring>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#include <winioctl.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <cerrno>
#endif

namespace apfsbridge {

namespace {

#ifdef _WIN32
bool isDeviceLostError(DWORD e) {
    return e == ERROR_DEVICE_NOT_CONNECTED || e == ERROR_NOT_READY || e == ERROR_NO_SUCH_DEVICE ||
           e == ERROR_DEV_NOT_EXIST || e == ERROR_GEN_FAILURE || e == ERROR_INVALID_HANDLE ||
           e == ERROR_NO_MEDIA_IN_DRIVE || e == ERROR_FILE_INVALID || e == ERROR_UNRECOGNIZED_MEDIA ||
           e == ERROR_BAD_NET_RESP || e == ERROR_IO_DEVICE;
}
class FileSource : public BlockSource {
public:
    FileSource(const std::string &path, bool raw) : path_(path) {
        std::u16string w = utf8ToUtf16(path);
        // GENERIC_READ only: write access is never requested.
        h_ = CreateFileW((const wchar_t *)w.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                         OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_RANDOM_ACCESS, nullptr);
        if (h_ == INVALID_HANDLE_VALUE) {
            DWORD e = GetLastError();
            throw IoError("cannot open '" + path + "' read-only (Windows error " + std::to_string(e) + ")" +
                          (e == ERROR_ACCESS_DENIED ? " - access denied; raw disks need an Administrator command prompt" : ""));
        }
        if (raw) {
            GET_LENGTH_INFORMATION li; DWORD n = 0;
            if (!DeviceIoControl(h_, IOCTL_DISK_GET_LENGTH_INFO, nullptr, 0, &li, sizeof li, &n, nullptr))
                { DWORD e = GetLastError(); CloseHandle(h_); throw IoError("cannot query disk size (Windows error " + std::to_string(e) + ")"); }
            size_ = (uint64_t)li.Length.QuadPart;
        } else {
            LARGE_INTEGER s; if (!GetFileSizeEx(h_, &s)) { CloseHandle(h_); throw IoError("cannot get file size"); }
            size_ = (uint64_t)s.QuadPart;
        }
    }
    ~FileSource() override { if (h_ != INVALID_HANDLE_VALUE) CloseHandle(h_); }
    uint64_t size() const override { return size_; }
    std::string describe() const override { return path_; }
    HANDLE handle() const { return h_; }
    size_t read(uint64_t off, void *buf, size_t len) override {
        if (off >= size_) return 0;
        if (len > size_ - off) len = (size_t)(size_ - off);
        size_t total = 0;
        while (total < len) {
            DWORD want = (DWORD)std::min<size_t>(len - total, 1u << 20), got = 0;
            OVERLAPPED ov; memset(&ov, 0, sizeof ov);
            uint64_t o = off + total; ov.Offset = (DWORD)o; ov.OffsetHigh = (DWORD)(o >> 32);
            if (!ReadFile(h_, (char *)buf + total, want, &got, &ov)) {
                DWORD e = GetLastError();
                if (e == ERROR_HANDLE_EOF) break;
                if (isDeviceLostError(e)) { markLost(); throw DeviceLostError("device lost while reading " + path_ + " (Windows error " + std::to_string(e) + ")"); }
                throw IoError("read error at offset " + std::to_string(o) + " (Windows error " + std::to_string(e) + ")");
            }
            if (got == 0) break;
            total += got;
        }
        return total;
    }
private:
    std::string path_; HANDLE h_ = INVALID_HANDLE_VALUE; uint64_t size_ = 0;
};
#else
class FileSource : public BlockSource {
public:
    FileSource(const std::string &path, bool) : path_(path) {
        fd_ = ::open(path.c_str(), O_RDONLY);           // O_RDONLY only: never opened for writing
        if (fd_ < 0) throw IoError("cannot open '" + path + "' read-only: " + strerror(errno));
        struct stat st;
        if (fstat(fd_, &st) != 0) { ::close(fd_); throw IoError("cannot stat '" + path + "'"); }
        size_ = (uint64_t)st.st_size;
    }
    ~FileSource() override { if (fd_ >= 0) ::close(fd_); }
    uint64_t size() const override { return size_; }
    std::string describe() const override { return path_; }
    size_t read(uint64_t off, void *buf, size_t len) override {
        if (off >= size_) return 0;
        if (len > size_ - off) len = (size_t)(size_ - off);
        size_t total = 0;
        while (total < len) {
            ssize_t r = ::pread(fd_, (char *)buf + total, len - total, (off_t)(off + total));
            if (r < 0) { if (errno == EINTR) continue; throw IoError(std::string("read error: ") + strerror(errno)); }
            if (r == 0) break;
            total += (size_t)r;
        }
        return total;
    }
private:
    std::string path_; int fd_ = -1; uint64_t size_ = 0;
};
#endif

class AlignedSource : public BlockSource {
public:
    AlignedSource(std::shared_ptr<BlockSource> in, uint32_t sector) : in_(std::move(in)), sec_(sector ? sector : 512) {}
    uint64_t size() const override { return in_->size(); }
    std::string describe() const override { return in_->describe(); }
    size_t read(uint64_t off, void *buf, size_t len) override {
        if (in_->lost()) markLost();
        uint64_t sz = in_->size();
        if (off >= sz) return 0;
        if (len > sz - off) len = (size_t)(sz - off);
        size_t done = 0;
        std::vector<uint8_t> tmp;
        while (done < len) {
            uint64_t o = off + done;
            uint64_t aStart = o - (o % sec_);
            uint64_t aEnd = ((o + (len - done) + sec_ - 1) / sec_) * sec_;
            const uint64_t MAXCHUNK = 1u << 20;
            if (aEnd - aStart > MAXCHUNK) aEnd = aStart + MAXCHUNK;
            if (aEnd > sz) aEnd = (sz / sec_) * sec_;           // never read past the last whole sector
            if (aEnd <= aStart) break;
            tmp.resize((size_t)(aEnd - aStart));
            size_t got;
            try { got = in_->read(aStart, tmp.data(), tmp.size()); }
            catch (const DeviceLostError &) { markLost(); throw; }
            if (got <= o - aStart) break;
            size_t avail = got - (size_t)(o - aStart);
            size_t n = std::min(avail, len - done);
            memcpy((char *)buf + done, tmp.data() + (o - aStart), n);
            done += n;
            if (got < tmp.size()) break;
        }
        return done;
    }
private:
    std::shared_ptr<BlockSource> in_; uint32_t sec_;
};

class WindowSource : public BlockSource {
public:
    WindowSource(std::shared_ptr<BlockSource> in, uint64_t off, uint64_t len) : in_(std::move(in)), off_(off), len_(len) {}
    uint64_t size() const override { return len_; }
    std::string describe() const override { return in_->describe() + " [partition @" + std::to_string(off_) + "]"; }
    size_t read(uint64_t o, void *buf, size_t len) override {
        if (in_->lost()) markLost();
        if (o >= len_) return 0;
        if (len > len_ - o) len = (size_t)(len_ - o);
        try { return in_->read(off_ + o, buf, len); }
        catch (const DeviceLostError &) { markLost(); throw; }
    }
private:
    std::shared_ptr<BlockSource> in_; uint64_t off_, len_;
};

} // namespace

std::shared_ptr<BlockSource> makeAligned(std::shared_ptr<BlockSource> in, uint32_t s) { return std::make_shared<AlignedSource>(std::move(in), s); }
std::shared_ptr<BlockSource> makeWindow(std::shared_ptr<BlockSource> in, uint64_t o, uint64_t l) { return std::make_shared<WindowSource>(std::move(in), o, l); }

#ifdef _WIN32
static uint32_t querySectorSize(HANDLE h) {
    DISK_GEOMETRY_EX g; DWORD n = 0;
    if (DeviceIoControl(h, IOCTL_DISK_GET_DRIVE_GEOMETRY_EX, nullptr, 0, &g, sizeof g, &n, nullptr) && g.Geometry.BytesPerSector)
        return g.Geometry.BytesPerSector;
    return 4096;   // safe: a 4096-aligned read is also aligned for 512-byte sectors
}
std::shared_ptr<BlockSource> openPhysicalDrive(int number) {
    return openReadOnly("\\\\.\\PhysicalDrive" + std::to_string(number));
}
static RawDeviceOpener g_rawOpener = nullptr;
void setRawDeviceOpener(RawDeviceOpener o) { g_rawOpener = o; }
std::shared_ptr<BlockSource> openReadOnly(const std::string &p) {
    bool raw = p.rfind("\\\\.\\", 0) == 0 || p.rfind("//./", 0) == 0;
    if (raw && g_rawOpener) return g_rawOpener(p);
    auto fs = std::make_shared<FileSource>(p, raw);
    if (!raw) return fs;
    return makeAligned(fs, querySectorSize(fs->handle()));
}
#else
std::shared_ptr<BlockSource> openReadOnly(const std::string &p) { return std::make_shared<FileSource>(p, false); }
#endif

} // namespace apfsbridge
