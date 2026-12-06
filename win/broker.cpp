#include "broker.hpp"
#include "broker_proto.hpp"
#include "../core/blocksource.hpp"
#include "../core/log.hpp"
#include <windows.h>
#include <bcrypt.h>
#include <shellapi.h>
#include <sddl.h>
#include <algorithm>
#include <cstdio>
#include <mutex>
#include <vector>

namespace apfsbridge {
using namespace broker;

bool isProcessElevated() {
    HANDLE t = nullptr; bool r = false;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &t)) {
        TOKEN_ELEVATION e; DWORD n = 0;
        if (GetTokenInformation(t, TokenElevation, &e, sizeof e, &n)) r = e.TokenIsElevated != 0;
        CloseHandle(t);
    }
    return r;
}

namespace {
std::mutex g_mu;
HANDLE g_helper = nullptr;           // elevated helper process (SYNCHRONIZE)
std::wstring g_pipe;                 // pipe name (without \\.\pipe\)
std::string g_lastError;

std::wstring currentUserSid() {
    HANDLE t = nullptr; std::wstring out;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &t)) return out;
    DWORD n = 0; GetTokenInformation(t, TokenUser, nullptr, 0, &n);
    std::vector<uint8_t> b(n);
    if (n && GetTokenInformation(t, TokenUser, b.data(), n, &n)) {
        LPWSTR s = nullptr;
        if (ConvertSidToStringSidW(((TOKEN_USER *)b.data())->User.Sid, &s)) { out = s; LocalFree(s); }
    }
    CloseHandle(t);
    return out;
}

std::wstring exeDir() {
    wchar_t p[MAX_PATH * 2]; DWORD n = GetModuleFileNameW(nullptr, p, (DWORD)(sizeof p / sizeof *p));
    std::wstring s(p, n); size_t k = s.find_last_of(L"\\/"); return k == std::wstring::npos ? L"." : s.substr(0, k);
}

// Caller holds g_mu.
bool ensureHelper(std::string &err) {
    if (g_helper && WaitForSingleObject(g_helper, 0) == WAIT_TIMEOUT) return true;
    if (g_helper) { CloseHandle(g_helper); g_helper = nullptr; }
    std::wstring sid = currentUserSid();
    if (sid.empty()) { err = "could not determine the current user"; return false; }
    uint8_t rnd[12]; wchar_t hex[32] = {};
    if (BCryptGenRandom(nullptr, rnd, sizeof rnd, BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) { err = "random generator failed"; return false; }
    for (int i = 0; i < 12; i++) swprintf(hex + i * 2, 3, L"%02x", rnd[i]);
    g_pipe = L"APFSBridge." + std::to_wstring(GetCurrentProcessId()) + L"." + hex;

    std::wstring exe = exeDir() + L"\\apfsbridge-helper.exe";
    if (GetFileAttributesW(exe.c_str()) == INVALID_FILE_ATTRIBUTES) { err = "apfsbridge-helper.exe is missing next to the application"; return false; }
    std::wstring args = L"--pipe " + g_pipe + L" --parent " + std::to_wstring(GetCurrentProcessId()) + L" --sid " + sid;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    SHELLEXECUTEINFOW sei{}; sei.cbSize = sizeof sei;
    sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NO_CONSOLE;
    sei.lpVerb = L"runas"; sei.lpFile = exe.c_str(); sei.lpParameters = args.c_str(); sei.nShow = SW_HIDE;
    if (!ShellExecuteExW(&sei) || !sei.hProcess) {
        err = GetLastError() == ERROR_CANCELLED ? "Administrator permission was declined; raw disk access needs it."
                                                : "could not start the elevated helper (Win32 error " + std::to_string(GetLastError()) + ")";
        return false;
    }
    g_helper = sei.hProcess;
    return true;
}

HANDLE connectPipe(std::string &err) {
    std::wstring full = L"\\\\.\\pipe\\" + g_pipe;
    for (int i = 0; i < 300; i++) {   // up to ~30 s: covers the user reading the UAC dialog
        HANDLE h = CreateFileW(full.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h != INVALID_HANDLE_VALUE) return h;
        if (g_helper && WaitForSingleObject(g_helper, 0) != WAIT_TIMEOUT) { err = "the elevated helper exited unexpectedly"; return INVALID_HANDLE_VALUE; }
        Sleep(100);
    }
    err = "timed out waiting for the elevated helper";
    return INVALID_HANDLE_VALUE;
}

class RemoteSource : public BlockSource {
public:
    RemoteSource(HANDLE pipe, uint64_t size, std::string name) : pipe_(pipe), size_(size), name_(std::move(name)) {}
    ~RemoteSource() override { if (pipe_ != INVALID_HANDLE_VALUE) CloseHandle(pipe_); }
    uint64_t size() const override { return size_; }
    std::string describe() const override { return name_ + " (via elevated helper)"; }
    size_t read(uint64_t off, void *buf, size_t len) override {
        if (lost()) throw DeviceLostError("device was removed");
        if (off >= size_) return 0;
        if (len > size_ - off) len = (size_t)(size_ - off);
        auto *out = (uint8_t *)buf; size_t done = 0;
        std::lock_guard<std::mutex> lk(mu_);
        while (done < len) {
            uint32_t chunk = (uint32_t)std::min<size_t>(len - done, MAX_READ);
            Request rq{MAGIC, VERSION, OpRead, 0, off + done, chunk, 0};
            Response rs;
            std::vector<uint8_t> text;
            if (!io(rq, rs, out + done, chunk, text)) { markLost(); throw DeviceLostError("lost connection to the elevated helper"); }
            if (rs.status != Ok) {
                std::string msg(text.begin(), text.end());
                if (rs.status == ErrDeviceLost) { markLost(); throw DeviceLostError(msg); }
                throw IoError(msg.empty() ? "read failed" : msg);
            }
            if (rs.length == 0) break;
            done += rs.length;
        }
        return done;
    }
    bool open(uint32_t drive, std::string &err) {
        Request rq{MAGIC, VERSION, OpOpen, drive, 0, 0, 0};
        Response rs; std::vector<uint8_t> text;
        std::lock_guard<std::mutex> lk(mu_);
        if (!io(rq, rs, nullptr, 0, text)) { err = "lost connection to the elevated helper"; return false; }
        if (rs.status != Ok) { err = std::string(text.begin(), text.end()); if (err.empty()) err = "open failed"; return false; }
        size_ = rs.value; return true;
    }
private:
    // Sends rq; reads the response header; payload goes to dataOut (if status Ok and it fits) else into 'text'.
    bool io(const Request &rq, Response &rs, uint8_t *dataOut, uint32_t dataMax, std::vector<uint8_t> &text) {
        DWORD n = 0;
        if (!WriteFile(pipe_, &rq, sizeof rq, &n, nullptr) || n != sizeof rq) return false;
        if (!readFull(&rs, sizeof rs) || rs.magic != MAGIC) return false;
        if (rs.status == Ok) {
            if (rs.length > dataMax) return false;
            return rs.length == 0 || readFull(dataOut, rs.length);
        }
        if (rs.length > MAX_ERROR_TEXT) return false;
        text.resize(rs.length);
        return rs.length == 0 || readFull(text.data(), rs.length);
    }
    bool readFull(void *b, DWORD n) {
        auto *p = (uint8_t *)b;
        while (n) { DWORD got = 0; if (!ReadFile(pipe_, p, n, &got, nullptr) || !got) return false; p += got; n -= got; }
        return true;
    }
    HANDLE pipe_; uint64_t size_; std::string name_; std::mutex mu_;
};

std::shared_ptr<BlockSource> brokerOpen(const std::string &path) {
    // path is \\.\PhysicalDriveN (anything else is a caller bug; this broker only does physical drives)
    std::string low; for (char c : path) low += (char)tolower((unsigned char)c);
    const std::string pre = "\\\\.\\physicaldrive";
    if (low.rfind(pre, 0) != 0 || low.size() == pre.size()) throw IoError("raw access is only supported for physical drives: " + path);
    uint32_t n = (uint32_t)strtoul(low.c_str() + pre.size(), nullptr, 10);

    std::string err; HANDLE pipe;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        if (!ensureHelper(err)) { g_lastError = err; throw IoError(err); }
        pipe = connectPipe(err);
    }
    if (pipe == INVALID_HANDLE_VALUE) { g_lastError = err; throw IoError(err); }
    auto src = std::make_shared<RemoteSource>(pipe, 0, path);
    if (!src->open(n, err)) throw IoError(err);
    return src;
}
} // namespace

std::string brokerLastError() { std::lock_guard<std::mutex> lk(g_mu); return g_lastError; }

void installBrokerIfNeeded() {
    if (isProcessElevated()) { LOG_I("running elevated: reading disks directly"); return; }
    setRawDeviceOpener(brokerOpen);
}

} // namespace apfsbridge
