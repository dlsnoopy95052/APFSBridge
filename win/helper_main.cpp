// apfsbridge-helper.exe - tiny ELEVATED process whose only job is read-only raw disk reads.
// The GUI/CLI run as the normal user (so WinFsp drive letters show up in the user's Explorer) and talk to this
// process over a named pipe whose ACL admits only the launching user. There is no write operation in the protocol
// and the disk is opened with GENERIC_READ only.
//   apfsbridge-helper.exe --pipe <name> --parent <pid> --sid <user SID string>
// The helper exits as soon as its parent process exits.
#include "broker_proto.hpp"
#include "../core/blocksource.hpp"
#include <windows.h>
#include <sddl.h>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

using namespace apfsbridge;
using namespace apfsbridge::broker;

static bool readAll(HANDLE h, void *buf, DWORD n) {
    auto *p = (uint8_t *)buf;
    while (n) { DWORD got = 0; if (!ReadFile(h, p, n, &got, nullptr) || got == 0) return false; p += got; n -= got; }
    return true;
}
static bool writeAll(HANDLE h, const void *buf, DWORD n) {
    auto *p = (const uint8_t *)buf;
    while (n) { DWORD put = 0; if (!WriteFile(h, p, n, &put, nullptr) || put == 0) return false; p += put; n -= put; }
    return true;
}
static bool reply(HANDLE h, Status st, uint64_t value, const void *payload, uint32_t len) {
    Response r{}; r.magic = MAGIC; r.status = st; r.length = len; r.value = value;
    return writeAll(h, &r, sizeof r) && (len == 0 || writeAll(h, payload, len));
}
static bool replyError(HANDLE h, Status st, const std::string &msg) {
    std::string m = msg.substr(0, MAX_ERROR_TEXT);
    return reply(h, st, 0, m.data(), (uint32_t)m.size());
}

static void serve(HANDLE pipe) {
    std::shared_ptr<BlockSource> src;
    uint64_t size = 0;
    std::vector<uint8_t> buf;
    for (;;) {
        Request rq;
        if (!readAll(pipe, &rq, sizeof rq)) break;
        if (const char *why = validate(rq); *why) { replyError(pipe, ErrBadRequest, why); break; }
        if (rq.op == OpOpen) {
            if (src) { replyError(pipe, ErrBadRequest, "already open"); break; }
            try {
                src = openReadOnly("\\\\.\\PhysicalDrive" + std::to_string(rq.arg));   // GENERIC_READ only
                size = src->size();
                if (!reply(pipe, Ok, size, nullptr, 0)) break;
            } catch (const std::exception &e) { if (!replyError(pipe, ErrFailed, e.what())) break; }
        } else {   // OpRead
            if (!src) { replyError(pipe, ErrBadRequest, "not open"); break; }
            if (rq.offset > size || rq.length > size - rq.offset) { if (!replyError(pipe, ErrBadRequest, "read past end")) break; continue; }
            try {
                buf.resize(rq.length);
                size_t n = rq.length ? src->read(rq.offset, buf.data(), rq.length) : 0;
                if (!reply(pipe, Ok, 0, buf.data(), (uint32_t)n)) break;
            } catch (const DeviceLostError &e) { if (!replyError(pipe, ErrDeviceLost, e.what())) break; }
            catch (const std::exception &e) { if (!replyError(pipe, ErrFailed, e.what())) break; }
        }
    }
    FlushFileBuffers(pipe);
    DisconnectNamedPipe(pipe);
    CloseHandle(pipe);
}

int wmain(int argc, wchar_t **argv) {
    std::wstring pipeName, sid; DWORD parentPid = 0;
    for (int i = 1; i + 1 < argc; i += 2) {
        std::wstring k = argv[i];
        if (k == L"--pipe") pipeName = argv[i + 1];
        else if (k == L"--sid") sid = argv[i + 1];
        else if (k == L"--parent") parentPid = (DWORD)wcstoul(argv[i + 1], nullptr, 10);
    }
    if (pipeName.empty() || sid.empty() || !parentPid || pipeName.find(L'\\') != std::wstring::npos) return 2;

    HANDLE parent = OpenProcess(SYNCHRONIZE, FALSE, parentPid);
    if (!parent) return 3;
    // Die with the parent.
    std::thread([parent]() { WaitForSingleObject(parent, INFINITE); ExitProcess(0); }).detach();

    // Only the launching user (plus SYSTEM and Administrators) may connect.
    std::wstring sddl = L"D:P(A;;GA;;;SY)(A;;GA;;;BA)(A;;GRGW;;;" + sid + L")";
    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, FALSE};
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1, &sa.lpSecurityDescriptor, nullptr)) return 4;

    std::wstring full = L"\\\\.\\pipe\\" + pipeName;
    bool first = true;
    for (;;) {
        DWORD flags = PIPE_ACCESS_DUPLEX | (first ? FILE_FLAG_FIRST_PIPE_INSTANCE : 0);
        HANDLE pipe = CreateNamedPipeW(full.c_str(), flags, PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
                                       PIPE_UNLIMITED_INSTANCES, 1 << 21, 1 << 21, 0, &sa);
        if (pipe == INVALID_HANDLE_VALUE) return 5;   // e.g. the name already exists: refuse to serve
        first = false;
        if (ConnectNamedPipe(pipe, nullptr) || GetLastError() == ERROR_PIPE_CONNECTED) std::thread(serve, pipe).detach();
        else CloseHandle(pipe);
    }
}
