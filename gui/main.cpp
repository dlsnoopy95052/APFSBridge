// APFSBridge GUI: native Win32 front end. All disk access is read-only (see core/ and win/).
#include "../core/log.hpp"
#include "../core/probe.hpp"
#include "../core/textutil.hpp"
#include "../win/broker.hpp"
#include "../win/mount.hpp"
#include "../win/physdisk.hpp"
#include "../win/session.hpp"
#include <windows.h>
#include <commctrl.h>
#include <shlobj.h>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using namespace apfsbridge;

#include "buildinfo.h"

#ifndef APFSBRIDGE_VERSION
#define APFSBRIDGE_VERSION "0.1.2"
#endif

namespace {

enum {
    ID_REFRESH = 100, ID_SHOWALL, ID_LETTER, ID_PASSWORD, ID_MOUNT, ID_UNMOUNT, ID_OPENDRIVE, ID_ABOUT, ID_VERBOSE,
    ID_DEVICES, ID_VOLUMES, ID_DETAILS, ID_LOG, ID_STATUS, ID_TIMER_DEVCHANGE, ID_TIMER_CLOSE
};
constexpr UINT WM_REFRESH_DONE = WM_APP + 20;
constexpr UINT WM_LOGLINE = WM_APP + 21;

std::wstring W(const std::string &s) { auto u = utf8ToUtf16(s); return std::wstring(u.begin(), u.end()); }
std::string U(const std::wstring &s) { return utf16ToUtf8(reinterpret_cast<const char16_t *>(s.data()), s.size()); }

struct DriveEntry {
    PhysicalDriveInfo info;
    bool probed = false;
    DeviceSummary sum;
    std::string probeError;
};
struct VolRow {
    int drive = -1, partition = 0, volume = 0;
    int driveIdx = -1, containerIdx = -1, volIdx = -1;
};
struct MountedInfo { HANDLE stop; VolRow key; std::string name; bool unmounting = false; };

struct App {
    HWND hwnd = nullptr, banner = nullptr, bRefresh, cShowAll, lLetter, cLetter, bMount, bUnmount, bOpen, bAbout, cVerbose;
    HWND lvDev, lvVol, eDetails, eLog, status;
    HFONT font = nullptr, bold = nullptr;
    UINT dpi = 96;
    std::vector<DriveEntry> drives;
    std::vector<VolRow> rows;
    std::map<wchar_t, MountedInfo> mounted;
    bool refreshing = false, closing = false, winfsp = false;
    std::string winfspDetail;
    std::mutex logMu; std::vector<std::wstring> logQ;
} g;

int S(int px) { return MulDiv(px, (int)g.dpi, 96); }

// ---------- logging ----------
void logSinkFn(LogLevel lv, const std::string &msg) {
    static const char *names[] = {"ERROR", "WARN ", "INFO ", "DEBUG"};
    SYSTEMTIME t; GetLocalTime(&t);
    wchar_t head[64]; swprintf(head, 64, L"%02d:%02d:%02d %hs  ", t.wHour, t.wMinute, t.wSecond, names[(int)lv]);
    { std::lock_guard<std::mutex> lk(g.logMu); g.logQ.push_back(std::wstring(head) + W(msg) + L"\r\n"); }
    if (g.hwnd) PostMessageW(g.hwnd, WM_LOGLINE, 0, 0);
}
void drainLog() {
    std::vector<std::wstring> q;
    { std::lock_guard<std::mutex> lk(g.logMu); q.swap(g.logQ); }
    if (q.empty()) return;
    std::wstring all; for (auto &s : q) all += s;
    int len = GetWindowTextLengthW(g.eLog);
    if (len > 400000) { SetWindowTextW(g.eLog, L""); len = 0; }   // keep the control bounded
    SendMessageW(g.eLog, EM_SETSEL, len, len);
    SendMessageW(g.eLog, EM_REPLACESEL, FALSE, (LPARAM)all.c_str());
    SendMessageW(g.eLog, EM_SCROLLCARET, 0, 0);
}

// ---------- helpers ----------
void setText(HWND h, const std::wstring &t) { SetWindowTextW(h, t.c_str()); }
void setStatus(const std::wstring &t) { SendMessageW(g.status, SB_SETTEXTW, 0, (LPARAM)t.c_str()); }

int lvAddCol(HWND lv, int i, const wchar_t *t, int w) {
    LVCOLUMNW c{}; c.mask = LVCF_TEXT | LVCF_WIDTH; c.pszText = (LPWSTR)t; c.cx = S(w);
    return (int)SendMessageW(lv, LVM_INSERTCOLUMNW, i, (LPARAM)&c);
}
void lvSet(HWND lv, int row, int col, const std::wstring &t) {
    LVITEMW it{}; it.iSubItem = col; it.pszText = (LPWSTR)t.c_str();
    if (col == 0) { it.mask = LVIF_TEXT; it.iItem = row; SendMessageW(lv, LVM_INSERTITEMW, 0, (LPARAM)&it); }
    else SendMessageW(lv, LVM_SETITEMTEXTW, row, (LPARAM)&it);
}
int selected(HWND lv) { return (int)SendMessageW(lv, LVM_GETNEXTITEM, -1, LVNI_SELECTED); }

const VolRow *selectedRow() { int s = selected(g.lvVol); return (s >= 0 && s < (int)g.rows.size()) ? &g.rows[s] : nullptr; }
wchar_t mountedLetterFor(const VolRow &r) {
    for (auto &kv : g.mounted) if (kv.second.key.drive == r.drive && kv.second.key.partition == r.partition && kv.second.key.volume == r.volume) return kv.first;
    return 0;
}

// ---------- device & volume lists ----------
void fillLetters() {
    SendMessageW(g.cLetter, CB_RESETCONTENT, 0, 0);
    SendMessageW(g.cLetter, CB_ADDSTRING, 0, (LPARAM)L"Auto");
    DWORD used = GetLogicalDrives();
    for (wchar_t c = L'D'; c <= L'Z'; c++) if (!(used & (1u << (c - L'A')))) { wchar_t s[3] = {c, L':', 0}; SendMessageW(g.cLetter, CB_ADDSTRING, 0, (LPARAM)s); }
    SendMessageW(g.cLetter, CB_SETCURSEL, 0, 0);
}

void updateButtons() {
    const VolRow *r = selectedRow();
    bool isMounted = r && mountedLetterFor(*r);
    EnableWindow(g.bMount, r && !isMounted && g.winfsp && !g.closing);
    EnableWindow(g.bUnmount, isMounted && !g.mounted[mountedLetterFor(*r)].unmounting);
    EnableWindow(g.bOpen, isMounted);
    EnableWindow(g.bRefresh, !g.refreshing);
}

void fillVolumes() {
    ListView_DeleteAllItems(g.lvVol);
    g.rows.clear();
    int di = selected(g.lvDev);
    if (di >= 0 && di < (int)g.drives.size()) {
        auto &d = g.drives[di];
        for (size_t ci = 0; ci < d.sum.containers.size(); ci++) {
            auto &c = d.sum.containers[ci];
            for (size_t vi = 0; vi < c.volumes.size(); vi++) {
                auto &v = c.volumes[vi];
                VolRow r; r.drive = d.info.number; r.partition = c.partitionIndex; r.volume = v.index;
                r.driveIdx = di; r.containerIdx = (int)ci; r.volIdx = (int)vi;
                int row = (int)g.rows.size(); g.rows.push_back(r);
                lvSet(g.lvVol, row, 0, W(v.name.empty() ? "(unnamed)" : v.name));
                lvSet(g.lvVol, row, 1, v.usedBytes ? W(humanBytes(*v.usedBytes)) : L"?");
                lvSet(g.lvVol, row, 2, W(humanBytes(c.capacityBytes)));
                lvSet(g.lvVol, row, 3, v.locked ? L"Encrypted (locked)" : v.encrypted ? L"Encrypted (unlocked)" : L"No");
                wchar_t m = mountedLetterFor(r);
                lvSet(g.lvVol, row, 4, m ? std::wstring(1, m) + L": (read-only)" : L"-");
            }
        }
    }
    updateButtons();
}

void fillDevices() {
    int prev = selected(g.lvDev);
    ListView_DeleteAllItems(g.lvDev);
    for (size_t i = 0; i < g.drives.size(); i++) {
        auto &d = g.drives[i];
        std::string name = d.info.vendor.empty() ? d.info.model : d.info.vendor + " " + d.info.model;
        std::string layout = !d.probed ? "not probed" : d.sum.layout.kind == DiskLayout::Gpt ? "GPT" : d.sum.layout.kind == DiskLayout::RawApfs ? "Raw APFS" : "Unknown";
        std::string apfs = !d.probed ? (d.probeError.empty() ? "-" : "error") : d.sum.containers.empty() ? "No APFS found" : std::to_string(d.sum.containers.size()) + " container(s)";
        lvSet(g.lvDev, (int)i, 0, L"Disk " + std::to_wstring(d.info.number));
        lvSet(g.lvDev, (int)i, 1, W(name.empty() ? "(unknown)" : name));
        lvSet(g.lvDev, (int)i, 2, W(d.info.bus));
        lvSet(g.lvDev, (int)i, 3, d.info.size ? W(humanBytes(d.info.size)) : L"?");
        lvSet(g.lvDev, (int)i, 4, W(layout));
        lvSet(g.lvDev, (int)i, 5, W(apfs));
    }
    int sel = g.drives.empty() ? -1 : (prev >= 0 && prev < (int)g.drives.size() ? prev : 0);
    if (sel >= 0) { LVITEMW it{}; it.stateMask = it.state = LVIS_SELECTED | LVIS_FOCUSED; SendMessageW(g.lvDev, LVM_SETITEMSTATE, sel, (LPARAM)&it); }
    fillVolumes();
}

void showDetails() {
    std::string t;
    if (const VolRow *r = selectedRow()) {
        auto &d = g.drives[r->driveIdx]; auto &c = d.sum.containers[r->containerIdx]; auto &v = c.volumes[r->volIdx];
        t += "Volume:      " + v.name + "\r\nUUID:        " + v.uuid + "\r\n";
        t += "Used:        " + (v.usedBytes ? humanBytes(*v.usedBytes) : std::string("unknown")) + "\r\n";
        t += "Container:   " + humanBytes(c.capacityBytes) + " total, about " + humanBytes(c.approxFreeBytes) + " unallocated (approximate; shared by all volumes)\r\n";
        t += "Contents:    " + std::to_string(v.files) + " files, " + std::to_string(v.directories) + " folders\r\n";
        t += std::string("Encryption:  ") + (v.locked ? "locked - you will be asked for the password when you press Mount" : v.encrypted ? "encrypted (unlocked)" : "none") + "\r\n";
        if (v.snapshots) t += "Snapshots:   " + std::to_string(v.snapshots) + " (not browsable; the live volume is shown)\r\n";
        if (c.fusion) t += "WARNING:     Fusion drive - not supported\r\n";
        if (!c.error.empty()) t += "Warning:     " + c.error + "\r\n";
        t += "Access:      READ-ONLY. Nothing is ever written to this disk.\r\n";
    } else {
        int di = selected(g.lvDev);
        if (di >= 0 && di < (int)g.drives.size()) {
            auto &d = g.drives[di];
            t += "Disk " + std::to_string(d.info.number) + ": " + d.info.vendor + " " + d.info.model + "\r\n";
            t += "Bus: " + d.info.bus + (d.info.removable ? ", removable" : "") + ", " + humanBytes(d.info.size) + "\r\n";
            if (d.info.accessDenied) t += "Could not query this disk (access denied).\r\n";
            if (!d.probeError.empty()) t += "Could not read this disk: " + d.probeError + "\r\n";
            if (d.probed) {
                for (auto &p : d.sum.layout.partitions) t += "  Partition " + std::to_string(p.index) + ": " + (p.name.empty() ? "(unnamed)" : p.name) + ", " + humanBytes(p.size) + (p.isApfs ? "  [APFS]" : "") + "\r\n";
                if (d.sum.containers.empty()) t += "No APFS container found on this disk.\r\n";
                std::string dg = d.sum.layout.diagnostics; while (!dg.empty() && (dg.back() == '\n' || dg.back() == '\r')) dg.pop_back();
                if (!dg.empty()) { for (size_t i = 0; (i = dg.find('\n', i)) != std::string::npos; i += 2) if (i == 0 || dg[i-1] != '\r') { dg.insert(i, "\r"); } t += "Note: " + dg + "\r\n"; }
            }
        } else t = g.drives.empty() ? "No disks to show. Plug in an APFS-formatted USB drive and press Refresh." : "";
    }
    setText(g.eDetails, W(t));
}

// ---------- refresh (worker thread) ----------
void startRefresh() {
    if (g.refreshing) return;
    g.refreshing = true;
    bool all = SendMessageW(g.cShowAll, BM_GETCHECK, 0, 0) == BST_CHECKED;
    updateButtons(); setStatus(L"Scanning disks (read-only)...");
    HWND h = g.hwnd;
    std::thread([h, all]() {
        auto *out = new std::vector<DriveEntry>();
        try {
            for (auto &pi : enumeratePhysicalDrives()) {
                if (!all && !(pi.isUsb || pi.removable)) continue;
                DriveEntry e; e.info = pi;
                if (!pi.accessDenied) {
                    try { e.sum = probeDevice(openReadOnly("\\\\.\\PhysicalDrive" + std::to_string(pi.number))); e.probed = true; }
                    catch (const std::exception &ex) { e.probeError = ex.what(); LOG_W("disk %d: %s", pi.number, ex.what()); }
                }
                out->push_back(std::move(e));
            }
        } catch (const std::exception &ex) { LOG_E("disk enumeration failed: %s", ex.what()); }
        if (!PostMessageW(h, WM_REFRESH_DONE, 0, (LPARAM)out)) delete out;
    }).detach();
    LOG_I("scanning for %s", all ? "all disks" : "USB / removable disks");
}

// ---------- password prompt (shown only when mounting an encrypted volume) ----------
namespace pwdlg {
struct State { std::wstring prompt, result; };
enum { ID_PROMPT = 101, ID_EDIT = 102 };
INT_PTR CALLBACK proc(HWND d, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_INITDIALOG:
        SetWindowLongPtrW(d, GWLP_USERDATA, l);
        SetDlgItemTextW(d, ID_PROMPT, ((State *)l)->prompt.c_str());
        SetFocus(GetDlgItem(d, ID_EDIT));
        return FALSE;   // we set the focus ourselves
    case WM_COMMAND: {
        auto *st = (State *)GetWindowLongPtrW(d, GWLP_USERDATA);
        if (LOWORD(w) == IDOK) {
            wchar_t b[512] = {}; GetDlgItemTextW(d, ID_EDIT, b, 512);
            st->result = b; SecureZeroMemory(b, sizeof b);
            SetDlgItemTextW(d, ID_EDIT, L"");
            EndDialog(d, IDOK); return TRUE;
        }
        if (LOWORD(w) == IDCANCEL) { SetDlgItemTextW(d, ID_EDIT, L""); EndDialog(d, IDCANCEL); return TRUE; }
        break;
    }
    }
    return FALSE;
}
void word(std::vector<WORD> &v, DWORD x) { v.push_back((WORD)(x & 0xFFFF)); v.push_back((WORD)(x >> 16)); }
void str(std::vector<WORD> &v, const wchar_t *t) { while (*t) v.push_back(*t++); v.push_back(0); }
void item(std::vector<WORD> &v, DWORD style, short x, short y, short cx, short cy, WORD id, WORD cls, const wchar_t *text) {
    if (v.size() % 2) v.push_back(0);                 // items are DWORD-aligned
    word(v, style | WS_CHILD | WS_VISIBLE); word(v, 0);
    v.push_back(x); v.push_back(y); v.push_back(cx); v.push_back(cy); v.push_back(id);
    v.push_back(0xFFFF); v.push_back(cls); str(v, text); v.push_back(0);
}
} // namespace pwdlg

// Modal password prompt. Returns false if cancelled. The dialog is built in memory (no resource file).
bool askPassword(HWND owner, const std::wstring &volumeName, std::wstring &out) {
    using namespace pwdlg;
    std::vector<WORD> t;
    word(t, DS_MODALFRAME | DS_CENTER | DS_SETFONT | WS_POPUP | WS_CAPTION | WS_SYSMENU); word(t, 0);
    t.push_back(4);                                           // item count
    t.push_back(0); t.push_back(0); t.push_back(210); t.push_back(78);   // x y cx cy (dialog units)
    t.push_back(0); t.push_back(0);                           // no menu, default class
    str(t, L"Encrypted volume");
    t.push_back(9); str(t, L"Segoe UI");                      // DS_SETFONT: point size, face
    item(t, SS_LEFT, 8, 8, 194, 18, ID_PROMPT, 0x0082, L"");
    item(t, ES_PASSWORD | ES_AUTOHSCROLL | WS_BORDER | WS_TABSTOP, 8, 30, 194, 14, ID_EDIT, 0x0081, L"");
    item(t, BS_DEFPUSHBUTTON | WS_TABSTOP, 94, 56, 50, 14, IDOK, 0x0080, L"OK");
    item(t, BS_PUSHBUTTON | WS_TABSTOP, 152, 56, 50, 14, IDCANCEL, 0x0080, L"Cancel");
    State st; st.prompt = L"Enter the password for \"" + volumeName + L"\":";
    INT_PTR r = DialogBoxIndirectParamW(GetModuleHandleW(nullptr), (LPCDLGTEMPLATEW)t.data(), owner, proc, (LPARAM)&st);
    bool ok = r == IDOK && !st.result.empty();
    if (ok) out = st.result;
    SecureZeroMemory(&st.result[0], st.result.size() * sizeof(wchar_t));
    return ok;
}

// ---------- mount / unmount ----------
void doMount() {
    const VolRow *r = selectedRow();
    if (!r || mountedLetterFor(*r)) return;
    wchar_t letter = 0;
    int ci = (int)SendMessageW(g.cLetter, CB_GETCURSEL, 0, 0);
    DWORD used = GetLogicalDrives();
    if (ci > 0) { wchar_t buf[8] = {}; SendMessageW(g.cLetter, CB_GETLBTEXT, ci, (LPARAM)buf); letter = buf[0]; }
    else for (wchar_t c = L'Z'; c >= L'D'; c--) if (!(used & (1u << (c - L'A')))) { letter = c; break; }
    if (!letter || (used & (1u << (letter - L'A'))) || g.mounted.count(letter)) {
        MessageBoxW(g.hwnd, L"That drive letter is not available. Pick another one or press Refresh.", L"APFSBridge", MB_ICONWARNING); fillLetters(); return;
    }
    MountRequest req; req.driveNumber = r->drive; req.partitionIndex = r->partition; req.volumeIndex = r->volume; req.letter = letter;
    if (g.drives[r->driveIdx].sum.containers[r->containerIdx].volumes[r->volIdx].locked) {
        std::wstring name = W(g.drives[r->driveIdx].sum.containers[r->containerIdx].volumes[r->volIdx].name);
        std::wstring pw;
        if (!askPassword(g.hwnd, name, pw)) return;     // Cancel: do not mount
        req.password = U(pw);
        SecureZeroMemory(&pw[0], pw.size() * sizeof(wchar_t));
    }
    MountedInfo mi; mi.key = *r; mi.stop = startMountSession(req, g.hwnd);
    g.mounted[letter] = mi;
    EnableWindow(g.bMount, FALSE);
    setStatus(std::wstring(L"Mounting as ") + letter + L": ...");
}

void doUnmount() {
    const VolRow *r = selectedRow(); if (!r) return;
    wchar_t m = mountedLetterFor(*r); if (!m) return;
    g.mounted[m].unmounting = true; SetEvent(g.mounted[m].stop);
    setStatus(std::wstring(L"Unmounting ") + m + L": ...");
    updateButtons();
}

void onMounted(MountResult *res) {
    std::unique_ptr<MountResult> p(res);
    auto it = g.mounted.find(p->letter);
    if (!p->ok) {
        std::wstring m = W(p->error);
        setStatus(L"Mount failed");
        if (!g.closing) MessageBoxW(g.hwnd, m.c_str(), L"APFSBridge - mount failed", MB_ICONERROR);
        (void)it;   // entry is removed on the WM_APFS_ENDED that follows
        return;
    }
    setStatus(std::wstring(L"Mounted '") + W(p->volumeName) + L"' read-only as " + p->letter + L":");
    fillVolumes();
}

void onEnded(EndResult *res) {
    std::unique_ptr<EndResult> p(res);
    auto it = g.mounted.find(p->letter);
    if (it != g.mounted.end()) { CloseHandle(it->second.stop); g.mounted.erase(it); }
    if (p->deviceLost && !g.closing) {
        MessageBoxW(g.hwnd, (std::wstring(L"The drive for ") + p->letter + L": was disconnected. The drive letter has been removed.\n\n"
            L"Next time, unmount before unplugging.").c_str(), L"APFSBridge - drive removed", MB_ICONWARNING);
    }
    setStatus(g.winfsp ? L"Ready" : L"WinFsp is not installed");
    fillLetters(); fillVolumes();
    if (g.closing && g.mounted.empty()) DestroyWindow(g.hwnd);
    else if (p->deviceLost) startRefresh();
}

// ---------- about ----------
void showAbout() {
    std::wstring t = L"APFSBridge " + W(APFSBRIDGE_VERSION) + L"\n"
        L"Built: " + W(APFSBRIDGE_BUILD_TIME) + L"\n\n"
        L"Read-only access to Apple APFS drives on Windows.\n\n"
        L"This program never writes to, formats, repairs or repartitions a disk.\n"
        L"Not all APFS features are supported (see README): snapshots are not browsable; Fusion drives and\n"
        L"T2/hardware-bound encryption are unsupported.\n\n"
        L"Licensed GPL-3.0-or-later.\n\n"
        L"Uses libfsapfs (libyal, LGPL-3.0+) to read APFS.\n\n"
        L"WinFsp - Windows File System Proxy, Copyright (C) Bill Zissimopoulos\n"
        L"https://github.com/winfsp/winfsp\n\n"
        L"WinFsp: " + (g.winfsp ? std::wstring(L"installed") : L"NOT installed - " + W(g.winfspDetail));
    MessageBoxW(g.hwnd, t.c_str(), L"About APFSBridge", MB_ICONINFORMATION);
}

void openDrive() {
    const VolRow *r = selectedRow(); if (!r) return;
    wchar_t m = mountedLetterFor(*r); if (!m) return;
    std::wstring p = std::wstring(1, m) + L":\\";
    ShellExecuteW(g.hwnd, L"open", p.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

// ---------- layout ----------
void layout() {
    RECT rc; GetClientRect(g.hwnd, &rc);
    int W_ = rc.right, m = S(8), x = m, y = m;
    RECT sr; GetWindowRect(g.status, &sr); int sh = sr.bottom - sr.top;
    SendMessageW(g.status, WM_SIZE, 0, 0);
    int H = rc.bottom - sh;
    MoveWindow(g.banner, x, y, W_ - 2 * m, S(22), TRUE); y += S(28);
    int bh = S(26), cx = x;
    auto put = [&](HWND h, int w) { MoveWindow(h, cx, y, w, bh, TRUE); cx += w + S(6); };
    put(g.bRefresh, S(80)); put(g.cShowAll, S(130)); put(g.cVerbose, S(80));
    put(g.lLetter, S(76)); { MoveWindow(g.cLetter, cx, y, S(70), S(200), TRUE); cx += S(76); }
    put(g.bMount, S(80)); put(g.bUnmount, S(80)); put(g.bOpen, S(70)); put(g.bAbout, S(70));
    y += bh + S(8);
    int avail = H - y - m;
    int hDev = avail * 22 / 100, hVol = avail * 22 / 100, hDet = avail * 24 / 100, hLog = avail - hDev - hVol - hDet - 3 * m;
    auto box = [&](HWND h, int hh) { MoveWindow(h, x, y, W_ - 2 * m, hh, TRUE); y += hh + m; };
    box(g.lvDev, hDev); box(g.lvVol, hVol); box(g.eDetails, hDet); box(g.eLog, hLog);
    // Force a full repaint so no stale fragments of old text (e.g. the banner) remain after a resize.
    RedrawWindow(g.hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_UPDATENOW);
}

HWND mk(const wchar_t *cls, const wchar_t *txt, DWORD style, int id, DWORD ex = 0) {
    HWND h = CreateWindowExW(ex, cls, txt, WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, g.hwnd, (HMENU)(INT_PTR)id, GetModuleHandleW(nullptr), nullptr);
    SendMessageW(h, WM_SETFONT, (WPARAM)g.font, TRUE);
    return h;
}

void createControls() {
    NONCLIENTMETRICSW ncm{sizeof ncm}; SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof ncm, &ncm, 0);
    g.font = CreateFontIndirectW(&ncm.lfMessageFont);
    LOGFONTW b = ncm.lfMessageFont; b.lfWeight = FW_BOLD; g.bold = CreateFontIndirectW(&b);
    g.banner = mk(L"STATIC", L"READ-ONLY MODE: APFSBridge never writes to, formats or repairs your drive.", SS_CENTER | SS_CENTERIMAGE | SS_ENDELLIPSIS | SS_NOPREFIX | WS_BORDER, 0);
    SendMessageW(g.banner, WM_SETFONT, (WPARAM)g.bold, TRUE);
    g.bRefresh = mk(L"BUTTON", L"Refresh", BS_PUSHBUTTON | WS_TABSTOP, ID_REFRESH);
    g.cShowAll = mk(L"BUTTON", L"Show all disks", BS_AUTOCHECKBOX | WS_TABSTOP, ID_SHOWALL);
    g.cVerbose = mk(L"BUTTON", L"Verbose log", BS_AUTOCHECKBOX | WS_TABSTOP, ID_VERBOSE);
    g.lLetter = mk(L"STATIC", L"Drive letter:", SS_CENTERIMAGE, 0);
    g.cLetter = mk(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, ID_LETTER);
    g.bMount = mk(L"BUTTON", L"Mount", BS_PUSHBUTTON | WS_TABSTOP, ID_MOUNT);
    g.bUnmount = mk(L"BUTTON", L"Unmount", BS_PUSHBUTTON | WS_TABSTOP, ID_UNMOUNT);
    g.bOpen = mk(L"BUTTON", L"Open", BS_PUSHBUTTON | WS_TABSTOP, ID_OPENDRIVE);
    g.bAbout = mk(L"BUTTON", L"About", BS_PUSHBUTTON | WS_TABSTOP, ID_ABOUT);
    DWORD lvs = LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | WS_BORDER | WS_TABSTOP;
    g.lvDev = mk(WC_LISTVIEWW, L"", lvs, ID_DEVICES);
    g.lvVol = mk(WC_LISTVIEWW, L"", lvs, ID_VOLUMES);
    for (HWND lv : {g.lvDev, g.lvVol}) ListView_SetExtendedListViewStyle(lv, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
    lvAddCol(g.lvDev, 0, L"Disk", 70); lvAddCol(g.lvDev, 1, L"Model", 260); lvAddCol(g.lvDev, 2, L"Bus", 70);
    lvAddCol(g.lvDev, 3, L"Size", 90); lvAddCol(g.lvDev, 4, L"Layout", 90); lvAddCol(g.lvDev, 5, L"APFS", 130);
    lvAddCol(g.lvVol, 0, L"Volume", 220); lvAddCol(g.lvVol, 1, L"Used", 100); lvAddCol(g.lvVol, 2, L"Container size", 110);
    lvAddCol(g.lvVol, 3, L"Encrypted", 140); lvAddCol(g.lvVol, 4, L"Mounted as", 140);
    DWORD es = ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL | WS_BORDER | WS_TABSTOP;
    g.eDetails = mk(L"EDIT", L"", es, ID_DETAILS);
    g.eLog = mk(L"EDIT", L"", es | ES_AUTOHSCROLL | WS_HSCROLL, ID_LOG);
    SendMessageW(g.eLog, EM_SETLIMITTEXT, 1000000, 0);
    g.status = CreateWindowExW(0, STATUSCLASSNAMEW, L"", WS_CHILD | WS_VISIBLE, 0, 0, 0, 0, g.hwnd, (HMENU)(INT_PTR)ID_STATUS, GetModuleHandleW(nullptr), nullptr);
    SendMessageW(g.status, WM_SETFONT, (WPARAM)g.font, TRUE);
    fillLetters(); updateButtons();
}

LRESULT CALLBACK wndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_CREATE: g.hwnd = h; g.dpi = GetDpiForWindow(h); createControls(); return 0;
    case WM_SIZE: if (g.status) layout(); return 0;
    case WM_GETMINMAXINFO: { auto *mm = (MINMAXINFO *)l; mm->ptMinTrackSize.x = S(900); mm->ptMinTrackSize.y = S(620); return 0; }
    case WM_DPICHANGED: { g.dpi = HIWORD(w); auto *r = (RECT *)l; SetWindowPos(h, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE); layout(); return 0; }
    case WM_COMMAND:
        switch (LOWORD(w)) {
        case ID_REFRESH: fillLetters(); startRefresh(); break;
        case ID_SHOWALL: startRefresh(); break;
        case ID_VERBOSE: logSetLevel(SendMessageW(g.cVerbose, BM_GETCHECK, 0, 0) == BST_CHECKED ? LogLevel::Debug : LogLevel::Info); break;
        case ID_MOUNT: doMount(); break;
        case ID_UNMOUNT: doUnmount(); break;
        case ID_OPENDRIVE: openDrive(); break;
        case ID_ABOUT: showAbout(); break;
        }
        return 0;
    case WM_NOTIFY: {
        auto *nh = (NMHDR *)l;
        if (nh->code == LVN_ITEMCHANGED && ((NMLISTVIEW *)l)->uChanged & LVIF_STATE) {
            if (nh->idFrom == ID_DEVICES) { fillVolumes(); showDetails(); }
            else if (nh->idFrom == ID_VOLUMES) { updateButtons(); showDetails(); }
        } else if (nh->code == NM_DBLCLK && nh->idFrom == ID_VOLUMES) {
            const VolRow *r = selectedRow(); if (r && !mountedLetterFor(*r)) doMount();
        }
        return 0;
    }
    case WM_DEVICECHANGE:
        if (w == 0x0007 /*DBT_DEVNODES_CHANGED*/ && !g.closing) SetTimer(h, ID_TIMER_DEVCHANGE, 1500, nullptr);   // debounce
        return TRUE;
    case WM_TIMER:
        if (w == ID_TIMER_DEVCHANGE) { KillTimer(h, w); fillLetters(); startRefresh(); }
        else if (w == ID_TIMER_CLOSE) { KillTimer(h, w); DestroyWindow(h); }
        return 0;
    case WM_REFRESH_DONE: {
        std::unique_ptr<std::vector<DriveEntry>> v((std::vector<DriveEntry> *)l);
        g.refreshing = false;
        g.drives = std::move(*v);
        fillDevices(); showDetails();
        setStatus(g.winfsp ? (L"Found " + std::to_wstring(g.drives.size()) + L" disk(s)") : L"WinFsp is not installed - mounting is disabled");
        LOG_I("scan finished: %d disk(s)", (int)g.drives.size());
        return 0;
    }
    case WM_APFS_MOUNTED: onMounted((MountResult *)l); return 0;
    case WM_APFS_ENDED: onEnded((EndResult *)l); return 0;
    case WM_LOGLINE: drainLog(); return 0;
    case WM_CLOSE:
        if (!g.mounted.empty() && !g.closing) {
            if (MessageBoxW(h, L"Volumes are still mounted. Unmount them and exit?", L"APFSBridge", MB_YESNO | MB_ICONQUESTION) != IDYES) return 0;
            g.closing = true;
            for (auto &kv : g.mounted) { kv.second.unmounting = true; SetEvent(kv.second.stop); }
            ShowWindow(h, SW_HIDE);
            SetTimer(h, ID_TIMER_CLOSE, 10000, nullptr);   // safety net
            return 0;
        }
        if (g.mounted.empty()) DestroyWindow(h);
        return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

} // namespace

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int show) {
    INITCOMMONCONTROLSEX ic{sizeof ic, ICC_LISTVIEW_CLASSES | ICC_BAR_CLASSES}; InitCommonControlsEx(&ic);
    logSetLevel(LogLevel::Info);
    logSetSink(logSinkFn);
    if (isProcessElevated()) {
        // Drive letters made by an elevated process live in the administrator session and do not appear in the
        // normal File Explorer ("Location is not available"). Offer to restart through Explorer (normal rights).
        if (MessageBoxW(nullptr, L"APFSBridge is running as Administrator.\n\nDrives mounted this way will NOT appear in File Explorer.\n\nRestart APFSBridge with normal rights now? (Choose No only if your account always runs elevated.)",
                        L"APFSBridge", MB_YESNO | MB_ICONWARNING) == IDYES) {
            wchar_t exe[MAX_PATH * 2]; GetModuleFileNameW(nullptr, exe, (DWORD)(sizeof exe / sizeof *exe));
            std::wstring arg = std::wstring(L"\"") + exe + L"\"";
            ShellExecuteW(nullptr, L"open", L"explorer.exe", arg.c_str(), nullptr, SW_SHOWNORMAL);
            return 0;
        }
    }
    installBrokerIfNeeded();   // GUI runs as the normal user; raw disk reads go through the elevated helper
    wchar_t appData[MAX_PATH];
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, appData))) {
        std::wstring dir = std::wstring(appData) + L"\\APFSBridge";
        CreateDirectoryW(dir.c_str(), nullptr);
        logSetFile(U(dir + L"\\apfsbridge.log"));
    }
    WNDCLASSEXW wc{sizeof wc};
    wc.lpfnWndProc = wndProc; wc.hInstance = inst; wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1); wc.lpszClassName = L"APFSBridgeMain";
    wc.hIcon = LoadIcon(nullptr, IDI_APPLICATION);
    RegisterClassExW(&wc);
    HWND h = CreateWindowExW(0, wc.lpszClassName, L"APFSBridge - read-only APFS access", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                             CW_USEDEFAULT, CW_USEDEFAULT, 1000, 760, nullptr, nullptr, inst, nullptr);
    if (!h) return 1;
    g.winfsp = winfspAvailable(g.winfspDetail);
    LOG_I("APFSBridge %s started (read-only)", APFSBRIDGE_VERSION);
    if (!g.winfsp) {
        LOG_E("%s", g.winfspDetail.c_str());
        setStatus(L"WinFsp is not installed - mounting is disabled");
    } else setStatus(L"Ready");
    ShowWindow(h, show); UpdateWindow(h);
    layout();
    if (!g.winfsp)
        MessageBoxW(h, (L"WinFsp is required to create drive letters but was not found.\n\nInstall it from https://winfsp.dev/ (free), then restart APFSBridge.\n\nYou can still look at disks; mounting is disabled.\n\n" + W(g.winfspDetail)).c_str(), L"APFSBridge", MB_ICONWARNING);
    startRefresh();
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (!IsDialogMessageW(h, &msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    }
    return (int)msg.wParam;
}
