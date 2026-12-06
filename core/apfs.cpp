#include "apfs.hpp"
#include <libfsapfs.h>
#include <sys/stat.h>   // S_IFMT etc. (MinGW provides these)
#include <utility>
#include "textutil.hpp"
#include "bfio_bridge.hpp"

// Hidden by libfsapfs.h unless built against a system libbfio; the symbol is present in libfsapfs.a.
extern "C" int libfsapfs_container_open_file_io_handle(libfsapfs_container_t *container, intptr_t *file_io_handle, int access_flags, libfsapfs_error_t **error);

namespace apfsbridge {

static std::string errText(libfsapfs_error_t **err, const char *what) {
    std::string s = what;
    if (err && *err) {
        char buf[1024] = {0};
        if (libfsapfs_error_sprint(*err, buf, sizeof buf - 1) > 0) { s += ": "; s += buf; }
        libfsapfs_error_free(err);
    }
    return s;
}
#define TRY(expr_with_err, what) do { libfsapfs_error_t *err = nullptr; if ((expr_with_err) != 1) throw ApfsError(errText(&err, what)); if (err) libfsapfs_error_free(&err); } while (0)

const char *libraryVersion() { return libfsapfs_get_version(); }

// ---- Entry
Entry::~Entry() { if (e_) { libfsapfs_error_t *err = nullptr; libfsapfs_file_entry_free(&e_, &err); if (err) libfsapfs_error_free(&err); } }
Entry::Entry(Entry &&o) noexcept : e_(o.e_) { o.e_ = nullptr; }
Entry &Entry::operator=(Entry &&o) noexcept { if (this != &o) { this->~Entry(); e_ = o.e_; o.e_ = nullptr; } return *this; }

std::string Entry::name() const {
    size_t n = 0;
    TRY(libfsapfs_file_entry_get_utf8_name_size(e_, &n, &err), "get name size");
    std::string s(n, '\0');
    if (n) { TRY(libfsapfs_file_entry_get_utf8_name(e_, (uint8_t *)&s[0], n, &err), "get name"); s.resize(n - 1); }
    return s;
}
uint16_t Entry::mode() const { uint16_t m = 0; TRY(libfsapfs_file_entry_get_file_mode(e_, &m, &err), "get mode"); return m; }
bool Entry::isDirectory() const { return (mode() & 0170000) == 0040000; }
bool Entry::isSymlink() const   { return (mode() & 0170000) == 0120000; }
bool Entry::isRegular() const   { return (mode() & 0170000) == 0100000; }
uint64_t Entry::size() const { size64_t s = 0; TRY(libfsapfs_file_entry_get_size(e_, &s, &err), "get size"); return s; }

uint64_t Entry::id() const { uint64_t v = 0; TRY(libfsapfs_file_entry_get_identifier(e_, &v, &err), "get id"); return v; }
#define TIME_GETTER(Name, fn) int64_t Entry::Name() const { \
    int64_t t = 0; libfsapfs_error_t *err = nullptr; \
    if (fn(e_, &t, &err) != 1) { t = 0; } \
    if (err) { libfsapfs_error_free(&err); } \
    return t; }
TIME_GETTER(creationTime, libfsapfs_file_entry_get_creation_time)
TIME_GETTER(modificationTime, libfsapfs_file_entry_get_modification_time)
TIME_GETTER(accessTime, libfsapfs_file_entry_get_access_time)
TIME_GETTER(changeTime, libfsapfs_file_entry_get_inode_change_time)

std::vector<Entry> Entry::children() const {
    int n = 0;
    TRY(libfsapfs_file_entry_get_number_of_sub_file_entries(e_, &n, &err), "count children");
    std::vector<Entry> v; v.reserve(n);
    for (int i = 0; i < n; i++) {
        libfsapfs_file_entry_t *c = nullptr;
        TRY(libfsapfs_file_entry_get_sub_file_entry_by_index(e_, i, &c, &err), "get child");
        v.push_back(Entry(c));
    }
    return v;
}
size_t Entry::read(uint64_t offset, void *buf, size_t len) const {
    libfsapfs_error_t *err = nullptr;
    ssize_t r = libfsapfs_file_entry_read_buffer_at_offset(e_, buf, len, (off64_t)offset, &err);
    if (r < 0) throw ApfsError(errText(&err, "read"));
    return (size_t)r;
}

// ---- Volume
Volume::~Volume() { if (v_) { libfsapfs_error_t *err = nullptr; libfsapfs_volume_free(&v_, &err); if (err) libfsapfs_error_free(&err); } }
Volume::Volume(Volume &&o) noexcept : v_(o.v_) { o.v_ = nullptr; }
std::string Volume::name() const {
    size_t n = 0;
    TRY(libfsapfs_volume_get_utf8_name_size(v_, &n, &err), "get volume name size");
    std::string s(n, '\0');
    if (n) { TRY(libfsapfs_volume_get_utf8_name(v_, (uint8_t *)&s[0], n, &err), "get volume name"); s.resize(n - 1); }
    return s;
}
std::string Volume::uuid() const {
    uint8_t g[16] = {0}; libfsapfs_error_t *err = nullptr;
    if (libfsapfs_volume_get_identifier(v_, g, sizeof g, &err) != 1) { if (err) libfsapfs_error_free(&err); return ""; }
    static const char hx[] = "0123456789abcdef"; std::string o;
    for (int i = 0; i < 16; i++) { if (i == 4 || i == 6 || i == 8 || i == 10) o += '-'; o += hx[g[i] >> 4]; o += hx[g[i] & 15]; }
    return o;
}
bool Volume::isLocked() const {
    libfsapfs_error_t *err = nullptr;
    int r = libfsapfs_volume_is_locked(v_, &err);
    if (r < 0) throw ApfsError(errText(&err, "is_locked"));
    return r == 1;
}
bool Volume::unlock(const std::string &pw) {
    TRY(libfsapfs_volume_set_utf8_password(v_, (const uint8_t *)pw.data(), pw.size(), &err), "set password");
    libfsapfs_error_t *e2 = nullptr;
    int r = libfsapfs_volume_unlock(v_, &e2);
    if (e2) libfsapfs_error_free(&e2);
    return r >= 0 && !isLocked();
}
std::optional<uint64_t> Volume::usedBytes() const {
    size64_t v = 0; libfsapfs_error_t *err = nullptr;
    int r = libfsapfs_volume_get_size(v_, &v, &err);
    if (err) libfsapfs_error_free(&err);
    if (r != 1) return std::nullopt;
    return v;
}
std::optional<Entry> Volume::open(const std::string &path) const {
    libfsapfs_file_entry_t *e = nullptr;
    libfsapfs_error_t *err = nullptr;
    int r = libfsapfs_volume_get_file_entry_by_utf8_path(v_, (const uint8_t *)path.data(), path.size(), &e, &err);
    if (r < 0) throw ApfsError(errText(&err, ("lookup '" + path + "'").c_str()));
    if (err) libfsapfs_error_free(&err);
    if (r == 0) return std::nullopt;
    return Entry(e);
}
Entry Volume::root() const {
    libfsapfs_file_entry_t *e = nullptr;
    TRY(libfsapfs_volume_get_root_directory(v_, &e, &err), "get root directory");
    return Entry(e);
}

// ---- Container
Container Container::openFile(const std::string &path) {
    try { return openSource(openReadOnly(path)); }
    catch (const IoError &e) { throw ApfsError(e.what()); }
}
Container Container::openSource(std::shared_ptr<BlockSource> src) {
    libfsapfs_container_t *c = nullptr;
    libfsapfs_error_t *err = nullptr;
    if (libfsapfs_container_initialize(&c, &err) != 1) throw ApfsError(errText(&err, "initialize container"));
    intptr_t *bfio = bfioCreate(src);
    if (!bfio) { libfsapfs_container_free(&c, nullptr); throw ApfsError("cannot create I/O handle"); }
    if (libfsapfs_container_open_file_io_handle(c, bfio, LIBFSAPFS_OPEN_READ, &err) != 1) {
        std::string m = errText(&err, ("cannot open APFS container '" + src->describe() + "'").c_str());
        libfsapfs_container_free(&c, nullptr); bfioFree(bfio);
        throw ApfsError(m);
    }
    return Container(c, std::move(src), bfio);
}
Container::~Container() {
    if (c_) { libfsapfs_error_t *err = nullptr; libfsapfs_container_close(c_, &err); if (err) libfsapfs_error_free(&err); libfsapfs_container_free(&c_, &err); if (err) libfsapfs_error_free(&err); }
    bfioFree(bfio_);
}
Container::Container(Container &&o) noexcept : c_(o.c_), src_(std::move(o.src_)), bfio_(o.bfio_) { o.c_ = nullptr; o.bfio_ = nullptr; }
uint64_t Container::size() const { size64_t s = 0; TRY(libfsapfs_container_get_size(c_, &s, &err), "get size"); return s; }
int Container::volumeCount() const { int n = 0; TRY(libfsapfs_container_get_number_of_volumes(c_, &n, &err), "count volumes"); return n; }
Volume Container::volume(int i) const {
    libfsapfs_volume_t *v = nullptr;
    TRY(libfsapfs_container_get_volume_by_index(c_, i, &v, &err), "get volume");
    return Volume(v);
}
} // namespace apfsbridge
