#include "bfio_bridge.hpp"
#include <libfsapfs.h>   // provides size64_t / off64_t on all platforms
#include <cstdio>
#include <cstring>

extern "C" {
typedef intptr_t libbfio_handle_t;
typedef intptr_t libcerror_error_t;
int libbfio_handle_initialize(libbfio_handle_t **handle, intptr_t *io_handle,
    int (*free_io_handle)(intptr_t **, libcerror_error_t **),
    int (*clone_io_handle)(intptr_t **, intptr_t *, libcerror_error_t **),
    int (*open)(intptr_t *, int, libcerror_error_t **),
    int (*close)(intptr_t *, libcerror_error_t **),
    ssize_t (*read)(intptr_t *, uint8_t *, size_t, libcerror_error_t **),
    ssize_t (*write)(intptr_t *, const uint8_t *, size_t, libcerror_error_t **),
    off64_t (*seek_offset)(intptr_t *, off64_t, int, libcerror_error_t **),
    int (*exists)(intptr_t *, libcerror_error_t **),
    int (*is_open)(intptr_t *, libcerror_error_t **),
    int (*get_size)(intptr_t *, size64_t *, libcerror_error_t **),
    uint8_t flags, libcerror_error_t **error);
int libbfio_handle_free(libbfio_handle_t **handle, libcerror_error_t **error);
}

namespace apfsbridge {
namespace {
struct Io {
    std::shared_ptr<BlockSource> src;
    uint64_t pos = 0;
    bool open = false;
};
Io *io(intptr_t *p) { return reinterpret_cast<Io *>(p); }

int cbFree(intptr_t **p, libcerror_error_t **) { if (p && *p) { delete io(*p); *p = nullptr; } return 1; }
int cbClone(intptr_t **dst, intptr_t *src, libcerror_error_t **) {
    Io *c = new Io(*io(src)); *dst = reinterpret_cast<intptr_t *>(c); return 1;
}
int cbOpen(intptr_t *p, int flags, libcerror_error_t **) {
    if (flags & ~1) return -1;          // only LIBBFIO_ACCESS_FLAG_READ is ever accepted
    io(p)->open = true; io(p)->pos = 0; return 1;
}
int cbClose(intptr_t *p, libcerror_error_t **) { io(p)->open = false; return 0; }
ssize_t cbRead(intptr_t *p, uint8_t *buf, size_t n, libcerror_error_t **) {
    Io *h = io(p);
    try { size_t r = h->src->read(h->pos, buf, n); h->pos += r; return (ssize_t)r; }
    catch (const std::exception &) { return -1; }   // BlockSource has already recorded device loss if applicable
}
ssize_t cbWrite(intptr_t *, const uint8_t *, size_t, libcerror_error_t **) { return -1; }   // read-only: always refuse
off64_t cbSeek(intptr_t *p, off64_t off, int whence, libcerror_error_t **) {
    Io *h = io(p); int64_t np;
    switch (whence) {
    case 0: np = off; break;
    case 1: np = (int64_t)h->pos + off; break;
    case 2: np = (int64_t)h->src->size() + off; break;
    default: return -1;
    }
    if (np < 0) return -1;
    h->pos = (uint64_t)np; return np;
}
int cbExists(intptr_t *, libcerror_error_t **) { return 1; }
int cbIsOpen(intptr_t *p, libcerror_error_t **) { return io(p)->open ? 1 : 0; }
int cbSize(intptr_t *p, size64_t *size, libcerror_error_t **) { *size = io(p)->src->size(); return 1; }
} // namespace

intptr_t *bfioCreate(std::shared_ptr<BlockSource> src) {
    Io *h = new Io(); h->src = std::move(src);
    libbfio_handle_t *handle = nullptr;
    if (libbfio_handle_initialize(&handle, reinterpret_cast<intptr_t *>(h), cbFree, cbClone, cbOpen, cbClose, cbRead, cbWrite,
                                  cbSeek, cbExists, cbIsOpen, cbSize, /*LIBBFIO_FLAG_IO_HANDLE_MANAGED*/ 0x01, nullptr) != 1) {
        delete h; return nullptr;
    }
    return handle;
}
void bfioFree(intptr_t *&handle) { if (handle) { libbfio_handle_free(&handle, nullptr); handle = nullptr; } }
}
