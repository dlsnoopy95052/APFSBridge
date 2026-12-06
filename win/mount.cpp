// WinFsp adapter: exposes ReadOnlyFs as a READ-ONLY Windows volume.
// WinFsp (GPLv3 + FLOSS exception) is loaded at runtime; the headers are used for types only.
// WinFsp - Windows File System Proxy, Copyright (C) Bill Zissimopoulos  https://github.com/winfsp/winfsp
#include "mount.hpp"
#include "../core/log.hpp"
#include "../core/textutil.hpp"
#include "winfsp_include.hpp"
#include <sddl.h>
#include <cstring>
#include <memory>
#include <mutex>
#include <unordered_map>

extern "C" void _ReadWriteBarrier(void) { __asm__ __volatile__("" ::: "memory"); }

namespace apfsbridge {

// ---- runtime-resolved WinFsp entry points ---------------------------------------------------
namespace {
struct FspApi {
    decltype(&FspFileSystemCreate) Create;
    decltype(&FspFileSystemDelete) Delete;
    decltype(&FspFileSystemSetMountPoint) SetMountPoint;
    decltype(&FspFileSystemRemoveMountPoint) RemoveMountPoint;
    decltype(&FspFileSystemStartDispatcher) StartDispatcher;
    decltype(&FspFileSystemStopDispatcher) StopDispatcher;
    decltype(&FspFileSystemAcquireDirectoryBuffer) AcquireDirBuffer;
    decltype(&FspFileSystemFillDirectoryBuffer) FillDirBuffer;
    decltype(&FspFileSystemReleaseDirectoryBuffer) ReleaseDirBuffer;
    decltype(&FspFileSystemReadDirectoryBuffer) ReadDirBuffer;
    decltype(&FspFileSystemDeleteDirectoryBuffer) DeleteDirBuffer;
    bool loaded = false;
    std::string error;
};
FspApi g_api;

bool loadApi(std::string &err) {
    if (g_api.loaded) return true;
    PVOID mod = nullptr;
    NTSTATUS st = FspLoad(&mod);
    if (!NT_SUCCESS(st)) {
        err = "WinFsp is not installed (could not load winfsp-x64.dll). Install WinFsp from https://winfsp.dev/ or https://github.com/winfsp/winfsp/releases";
        return false;
    }
    HMODULE m = (HMODULE)mod;
#define RESOLVE(field, name) do { g_api.field = (decltype(g_api.field))GetProcAddress(m, name); \
    if (!g_api.field) { err = std::string("WinFsp is missing export ") + name; return false; } } while (0)
    RESOLVE(Create, "FspFileSystemCreate");
    RESOLVE(Delete, "FspFileSystemDelete");
    RESOLVE(SetMountPoint, "FspFileSystemSetMountPoint");
    RESOLVE(RemoveMountPoint, "FspFileSystemRemoveMountPoint");
    RESOLVE(StartDispatcher, "FspFileSystemStartDispatcher");
    RESOLVE(StopDispatcher, "FspFileSystemStopDispatcher");
    RESOLVE(AcquireDirBuffer, "FspFileSystemAcquireDirectoryBuffer");
    RESOLVE(FillDirBuffer, "FspFileSystemFillDirectoryBuffer");
    RESOLVE(ReleaseDirBuffer, "FspFileSystemReleaseDirectoryBuffer");
    RESOLVE(ReadDirBuffer, "FspFileSystemReadDirectoryBuffer");
    RESOLVE(DeleteDirBuffer, "FspFileSystemDeleteDirectoryBuffer");
#undef RESOLVE
    g_api.loaded = true;
    return true;
}
} // namespace

bool winfspAvailable(std::string &detail) { return loadApi(detail); }

// ---- per-mount state --------------------------------------------------------------------------
struct WinFspMount::Impl {
    std::shared_ptr<ReadOnlyFs> fs;
    uint64_t totalBytes = 0, freeBytes = 0;
    FSP_FILE_SYSTEM *fsp = nullptr;
    bool mountPointSet = false, dispatcherStarted = false;
    PSECURITY_DESCRIPTOR sd = nullptr;   // fixed, read/execute-only-for-everyone descriptor
    DWORD sdSize = 0;
};

namespace {
struct FileCtx {
    std::shared_ptr<OpenNode> node;
    PVOID dirBuffer = nullptr;
};

inline WinFspMount::Impl *impl(FSP_FILE_SYSTEM *f) { return (WinFspMount::Impl *)f->UserContext; }

// File contexts handed to WinFsp are opaque IDs that are never reused, not raw pointers. WinFsp has been
// observed (Windows 11, rename of a file on the volume) calling Close twice for the same directory context;
// with raw pointers that was a double free that killed the mount. A stale or duplicate ID is simply ignored.
std::mutex g_ctxMu;
std::unordered_map<UINT64, std::shared_ptr<FileCtx>> g_ctxMap;
UINT64 g_ctxNext = 1;

PVOID ctxAdd(std::shared_ptr<FileCtx> c) {
    std::lock_guard<std::mutex> lk(g_ctxMu);
    UINT64 id = g_ctxNext++;
    g_ctxMap.emplace(id, std::move(c));
    return (PVOID)(uintptr_t)id;
}
std::shared_ptr<FileCtx> ctxGet(PVOID p) {
    std::lock_guard<std::mutex> lk(g_ctxMu);
    auto it = g_ctxMap.find((UINT64)(uintptr_t)p);
    return it == g_ctxMap.end() ? nullptr : it->second;
}
std::shared_ptr<FileCtx> ctxTake(PVOID p) {
    std::lock_guard<std::mutex> lk(g_ctxMu);
    auto it = g_ctxMap.find((UINT64)(uintptr_t)p);
    if (it == g_ctxMap.end()) return nullptr;
    auto c = std::move(it->second);
    g_ctxMap.erase(it);
    return c;
}

constexpr UINT32 ALLOC_UNIT = 4096;

NTSTATUS toNt(const FsError &e) {
    switch (e.status) {
    case FsStatus::NotFound:      return STATUS_OBJECT_NAME_NOT_FOUND;
    case FsStatus::NotADirectory: return STATUS_NOT_A_DIRECTORY;
    case FsStatus::IsADirectory:  return STATUS_FILE_IS_A_DIRECTORY;
    case FsStatus::WriteProtected:return STATUS_MEDIA_WRITE_PROTECTED;
    case FsStatus::DeviceLost:    return STATUS_DEVICE_NOT_CONNECTED;
    default:                      return STATUS_UNEXPECTED_IO_ERROR;
    }
}
void fillInfo(const NodeInfo &n, FSP_FSCTL_FILE_INFO *fi) {
    memset(fi, 0, sizeof *fi);
    fi->FileAttributes = n.isDirectory ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_READONLY;
    fi->FileSize = n.size;
    fi->AllocationSize = (n.size + ALLOC_UNIT - 1) / ALLOC_UNIT * ALLOC_UNIT;
    fi->CreationTime = n.creation; fi->LastAccessTime = n.access;
    fi->LastWriteTime = n.write;   fi->ChangeTime = n.change;
    fi->IndexNumber = n.id;
}
std::string toUtf8(PWSTR w) { return utf16ToUtf8((const char16_t *)w, wcslen(w)); }

// ---- WinFsp operations (read side) ---------------------------------------------------------
NTSTATUS GetVolumeInfo(FSP_FILE_SYSTEM *f, FSP_FSCTL_VOLUME_INFO *vi) {
    auto *m = impl(f);
    try {
        // Figures come from our own metadata reader (libfsapfs does not implement volume size); see volumeSpace().
        vi->TotalSize = m->totalBytes;
        vi->FreeSize = m->freeBytes;
        std::u16string label = utf8ToUtf16(m->fs->volumeName());
        if (label.size() > 31) label.resize(31);
        memcpy(vi->VolumeLabel, label.data(), label.size() * sizeof(WCHAR));
        vi->VolumeLabelLength = (UINT16)(label.size() * sizeof(WCHAR));
        return STATUS_SUCCESS;
    } catch (const std::exception &e) { LOG_E("GetVolumeInfo: %s", e.what()); return STATUS_UNEXPECTED_IO_ERROR; }
}

NTSTATUS GetSecurityByName(FSP_FILE_SYSTEM *f, PWSTR name, PUINT32 attrs, PSECURITY_DESCRIPTOR sd, SIZE_T *sdSize) {
    auto *m = impl(f);
    try {
        auto n = m->fs->open(toUtf8(name));
        if (attrs) *attrs = n->info.isDirectory ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_READONLY;
        if (sdSize) {
            SIZE_T cap = *sdSize; *sdSize = m->sdSize;
            if (sd) { if (cap < m->sdSize) return STATUS_BUFFER_OVERFLOW; memcpy(sd, m->sd, m->sdSize); }
        }
        return STATUS_SUCCESS;
    } catch (const FsError &e) {
        if (e.status != FsStatus::NotFound) LOG_E("GetSecurityByName %s: %s", toUtf8(name).c_str(), e.what());
        return toNt(e);
    }
}

NTSTATUS Open(FSP_FILE_SYSTEM *f, PWSTR name, UINT32 createOptions, UINT32 /*granted*/, PVOID *pctx, FSP_FSCTL_FILE_INFO *fi) {
    if (createOptions & FILE_DELETE_ON_CLOSE) return STATUS_MEDIA_WRITE_PROTECTED;
    try {
        auto n = impl(f)->fs->open(toUtf8(name));
        if ((createOptions & FILE_DIRECTORY_FILE) && !n->info.isDirectory) return STATUS_NOT_A_DIRECTORY;
        if ((createOptions & FILE_NON_DIRECTORY_FILE) && n->info.isDirectory) return STATUS_FILE_IS_A_DIRECTORY;
        fillInfo(n->info, fi);
        auto c = std::make_shared<FileCtx>(); c->node = std::move(n);
        *pctx = ctxAdd(std::move(c));
        return STATUS_SUCCESS;
    } catch (const FsError &e) {
        if (e.status != FsStatus::NotFound) LOG_E("Open %s: %s", toUtf8(name).c_str(), e.what());
        return toNt(e);
    }
}

VOID Close(FSP_FILE_SYSTEM *, PVOID p) {
    auto c = ctxTake(p);
    if (!c) { LOG_W("Close: ignoring unknown or already-closed file context"); return; }
    if (c->dirBuffer) g_api.DeleteDirBuffer(&c->dirBuffer);
}

NTSTATUS GetFileInfo(FSP_FILE_SYSTEM *, PVOID p, FSP_FSCTL_FILE_INFO *fi) {
    auto c = ctxGet(p); if (!c) return STATUS_INVALID_HANDLE;
    fillInfo(c->node->info, fi); return STATUS_SUCCESS;
}

NTSTATUS Read(FSP_FILE_SYSTEM *f, PVOID p, PVOID buf, UINT64 off, ULONG len, PULONG done) {
    auto c = ctxGet(p); if (!c) return STATUS_INVALID_HANDLE;
    try { *done = (ULONG)impl(f)->fs->read(*c->node, off, buf, len); return STATUS_SUCCESS; }
    catch (const FsError &e) { LOG_E("Read @%llu+%lu: %s", (unsigned long long)off, len, e.what()); return toNt(e); }
}

NTSTATUS ReadDirectory(FSP_FILE_SYSTEM *f, PVOID p, PWSTR /*pattern*/, PWSTR marker, PVOID buf, ULONG len, PULONG done) {
    auto cs = ctxGet(p); if (!cs) return STATUS_INVALID_HANDLE;
    FileCtx *c = cs.get();
    NTSTATUS st = STATUS_SUCCESS;
    if (g_api.AcquireDirBuffer(&c->dirBuffer, marker == nullptr, &st)) {
        try {
            bool root = c->node->info.id == 2;    // APFS root directory inode (ROOT_DIR_INO_NUM)
            UINT8 raw[sizeof(FSP_FSCTL_DIR_INFO) + 512 * sizeof(WCHAR)];
            auto *di = (FSP_FSCTL_DIR_INFO *)raw;
            auto add = [&](const std::string &name, const NodeInfo &ni) -> bool {
                std::u16string w = utf8ToUtf16(name);
                if (w.size() > 255) w.resize(255);
                memset(di, 0, sizeof *di);
                memcpy(di->FileNameBuf, w.data(), w.size() * sizeof(WCHAR));
                di->Size = (UINT16)(sizeof(FSP_FSCTL_DIR_INFO) + w.size() * sizeof(WCHAR));
                fillInfo(ni, &di->FileInfo);
                return g_api.FillDirBuffer(&c->dirBuffer, di, &st) != 0;
            };
            bool ok = true;
            if (!root) { ok = add(".", c->node->info) && add("..", c->node->info); }
            if (ok) impl(f)->fs->listDirectory(*c->node, [&](const std::string &n, const NodeInfo &ni) { return add(n, ni); });
        } catch (const FsError &e) { LOG_E("ReadDirectory: %s", e.what()); st = toNt(e); }
        g_api.ReleaseDirBuffer(&c->dirBuffer);
    }
    if (!NT_SUCCESS(st)) return st;
    g_api.ReadDirBuffer(&c->dirBuffer, marker, buf, len, done);
    return STATUS_SUCCESS;
}

NTSTATUS GetSecurity(FSP_FILE_SYSTEM *f, PVOID, PSECURITY_DESCRIPTOR sd, SIZE_T *sdSize) {
    auto *m = impl(f);
    SIZE_T cap = *sdSize; *sdSize = m->sdSize;
    if (sd) { if (cap < m->sdSize) return STATUS_BUFFER_OVERFLOW; memcpy(sd, m->sd, m->sdSize); }
    return STATUS_SUCCESS;
}

// ---- every mutating operation is refused ------------------------------------------------------
#define WP STATUS_MEDIA_WRITE_PROTECTED
NTSTATUS Create(FSP_FILE_SYSTEM *, PWSTR, UINT32, UINT32, UINT32, PSECURITY_DESCRIPTOR, UINT64, PVOID *, FSP_FSCTL_FILE_INFO *) { return WP; }
NTSTATUS Overwrite(FSP_FILE_SYSTEM *, PVOID, UINT32, BOOLEAN, UINT64, FSP_FSCTL_FILE_INFO *) { return WP; }
NTSTATUS Write(FSP_FILE_SYSTEM *, PVOID, PVOID, UINT64, ULONG, BOOLEAN, BOOLEAN, PULONG, FSP_FSCTL_FILE_INFO *) { return WP; }
NTSTATUS SetBasicInfo(FSP_FILE_SYSTEM *, PVOID, UINT32, UINT64, UINT64, UINT64, UINT64, FSP_FSCTL_FILE_INFO *) { return WP; }
NTSTATUS SetFileSize(FSP_FILE_SYSTEM *, PVOID, UINT64, BOOLEAN, FSP_FSCTL_FILE_INFO *) { return WP; }
NTSTATUS CanDelete(FSP_FILE_SYSTEM *, PVOID, PWSTR) { return WP; }
NTSTATUS Rename(FSP_FILE_SYSTEM *, PVOID, PWSTR, PWSTR, BOOLEAN) { return WP; }
NTSTATUS SetSecurity(FSP_FILE_SYSTEM *, PVOID, SECURITY_INFORMATION, PSECURITY_DESCRIPTOR) { return WP; }
NTSTATUS SetVolumeLabel(FSP_FILE_SYSTEM *, PWSTR, FSP_FSCTL_VOLUME_INFO *) { return WP; }
NTSTATUS SetDelete(FSP_FILE_SYSTEM *, PVOID, PWSTR, BOOLEAN) { return WP; }
NTSTATUS Flush(FSP_FILE_SYSTEM *, PVOID, FSP_FSCTL_FILE_INFO *) { return STATUS_SUCCESS; }   // nothing is ever dirty
VOID Cleanup(FSP_FILE_SYSTEM *, PVOID, PWSTR, ULONG) {}
#undef WP

FSP_FILE_SYSTEM_INTERFACE makeInterface() {
    FSP_FILE_SYSTEM_INTERFACE i;
    memset(&i, 0, sizeof i);
    i.GetVolumeInfo = GetVolumeInfo;   i.SetVolumeLabel = SetVolumeLabel;
    i.GetSecurityByName = GetSecurityByName;
    i.Create = Create;  i.Open = Open;  i.Overwrite = Overwrite;
    i.Cleanup = Cleanup; i.Close = Close;
    i.Read = Read;  i.Write = Write;  i.Flush = Flush;
    i.GetFileInfo = GetFileInfo; i.SetBasicInfo = SetBasicInfo; i.SetFileSize = SetFileSize;
    i.CanDelete = CanDelete;  i.Rename = Rename;
    i.GetSecurity = GetSecurity; i.SetSecurity = SetSecurity;
    i.ReadDirectory = ReadDirectory;
    i.SetDelete = SetDelete;
    return i;
}
FSP_FILE_SYSTEM_INTERFACE g_iface = makeInterface();
} // namespace

// ---- lifecycle -----------------------------------------------------------------------------------
std::unique_ptr<WinFspMount> WinFspMount::start(std::shared_ptr<ReadOnlyFs> fs, uint64_t totalBytes, uint64_t freeBytes,
                                                const std::wstring &mountPoint, std::string &error) {
    if (!loadApi(error)) return nullptr;
    std::unique_ptr<WinFspMount> mnt(new WinFspMount());
    mnt->impl_.reset(new Impl());
    Impl *im = mnt->impl_.get();
    im->fs = std::move(fs); im->totalBytes = totalBytes; im->freeBytes = freeBytes;

    // Everyone: read+execute; SYSTEM and Administrators: full (but the volume is read-only anyway).
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(L"O:BAG:BAD:P(A;;FRFX;;;WD)(A;;FA;;;SY)(A;;FA;;;BA)",
                                                              SDDL_REVISION_1, &im->sd, &im->sdSize)) {
        error = "failed to build security descriptor (Win32 error " + std::to_string(GetLastError()) + ")";
        return nullptr;
    }

    FSP_FSCTL_VOLUME_PARAMS vp;
    memset(&vp, 0, sizeof vp);
    vp.Version = sizeof vp;
    vp.SectorSize = 4096;
    vp.SectorsPerAllocationUnit = 1;
    vp.MaxComponentLength = 255;
    vp.VolumeCreationTime = 0;
    vp.VolumeSerialNumber = 0;
    vp.FileInfoTimeout = 10000;           // data never changes underneath us (read-only)
    vp.CaseSensitiveSearch = 0;           // matches libfsapfs lookup on default (case-insensitive) volumes
    vp.CasePreservedNames = 1;
    vp.UnicodeOnDisk = 1;
    vp.PersistentAcls = 1;
    vp.ReadOnlyVolume = 1;                // kernel rejects writes before they reach us
    // One context per open handle. With 0, WinFsp shares the first handle's context across every handle to the same
    // file, so closing one handle freed a context other handles were still using (Explorer: "location is not available").
    vp.UmFileContextIsUserContext2 = 1;
    wcsncpy(vp.FileSystemName, L"APFS", sizeof(vp.FileSystemName) / sizeof(WCHAR) - 1);

    NTSTATUS st = g_api.Create((PWSTR)L"" FSP_FSCTL_DISK_DEVICE_NAME, &vp, &g_iface, &im->fsp);
    if (!NT_SUCCESS(st)) { error = "FspFileSystemCreate failed: 0x" + std::to_string((unsigned)st); return nullptr; }
    im->fsp->UserContext = im;

    st = g_api.SetMountPoint(im->fsp, (PWSTR)mountPoint.c_str());
    if (!NT_SUCCESS(st)) {
        char b[64]; snprintf(b, sizeof b, "0x%08lX", (unsigned long)st);
        error = std::string("could not assign drive letter (NTSTATUS ") + b + "); is it already in use?";
        g_api.Delete(im->fsp); im->fsp = nullptr; return nullptr;
    }
    im->mountPointSet = true;
    st = g_api.StartDispatcher(im->fsp, 0);
    if (!NT_SUCCESS(st)) {
        char b[64]; snprintf(b, sizeof b, "0x%08lX", (unsigned long)st);
        error = std::string("FspFileSystemStartDispatcher failed: ") + b;
        g_api.RemoveMountPoint(im->fsp); g_api.Delete(im->fsp); im->fsp = nullptr; return nullptr;
    }
    im->dispatcherStarted = true;
    return mnt;
}

WinFspMount::~WinFspMount() {
    if (!impl_) return;
    if (impl_->fsp) {
        if (impl_->dispatcherStarted) g_api.StopDispatcher(impl_->fsp);
        if (impl_->mountPointSet) g_api.RemoveMountPoint(impl_->fsp);
        g_api.Delete(impl_->fsp);
    }
    if (impl_->sd) LocalFree(impl_->sd);
}

} // namespace apfsbridge
