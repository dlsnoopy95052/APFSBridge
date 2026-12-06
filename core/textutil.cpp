#include "textutil.hpp"

namespace apfsbridge {
std::string utf16ToUtf8(const char16_t *s, size_t n) {
    std::string out; out.reserve(n);
    for (size_t i = 0; i < n; i++) {
        uint32_t c = s[i];
        if (c >= 0xD800 && c <= 0xDBFF && i + 1 < n && s[i+1] >= 0xDC00 && s[i+1] <= 0xDFFF) {
            c = 0x10000 + ((c - 0xD800) << 10) + (s[i+1] - 0xDC00); i++;
        } else if (c >= 0xD800 && c <= 0xDFFF) c = 0xFFFD;
        if (c < 0x80) out += (char)c;
        else if (c < 0x800) { out += (char)(0xC0 | c >> 6); out += (char)(0x80 | (c & 0x3F)); }
        else if (c < 0x10000) { out += (char)(0xE0 | c >> 12); out += (char)(0x80 | ((c >> 6) & 0x3F)); out += (char)(0x80 | (c & 0x3F)); }
        else { out += (char)(0xF0 | c >> 18); out += (char)(0x80 | ((c >> 12) & 0x3F)); out += (char)(0x80 | ((c >> 6) & 0x3F)); out += (char)(0x80 | (c & 0x3F)); }
    }
    return out;
}
std::u16string utf8ToUtf16(const std::string &s) {
    std::u16string out; size_t i = 0, n = s.size();
    while (i < n) {
        unsigned char b = s[i]; uint32_t c; int extra;
        if (b < 0x80) { c = b; extra = 0; }
        else if ((b & 0xE0) == 0xC0) { c = b & 0x1F; extra = 1; }
        else if ((b & 0xF0) == 0xE0) { c = b & 0x0F; extra = 2; }
        else if ((b & 0xF8) == 0xF0) { c = b & 0x07; extra = 3; }
        else { out += (char16_t)0xFFFD; i++; continue; }
        bool bad = false;
        for (int k = 1; k <= extra; k++) {
            if (i + k >= n || ((unsigned char)s[i+k] & 0xC0) != 0x80) { bad = true; break; }
            c = (c << 6) | ((unsigned char)s[i+k] & 0x3F);
        }
        if (bad || c > 0x10FFFF || (c >= 0xD800 && c <= 0xDFFF)) { out += (char16_t)0xFFFD; i++; continue; }
        i += extra + 1;
        if (c >= 0x10000) { c -= 0x10000; out += (char16_t)(0xD800 + (c >> 10)); out += (char16_t)(0xDC00 + (c & 0x3FF)); }
        else out += (char16_t)c;
    }
    return out;
}
uint64_t posixNsToFiletime(int64_t ns) {
    const int64_t EPOCH_DIFF_100NS = 116444736000000000LL;
    int64_t t = ns / 100 + EPOCH_DIFF_100NS;
    return t < 0 ? 0 : (uint64_t)t;
}
std::string normalizePath(const std::string &p) {
    std::string out; bool lastSlash = false;
    for (char c : p) {
        if (c == '\\') c = '/';
        if (c == '/') { if (lastSlash) continue; lastSlash = true; } else lastSlash = false;
        out += c;
    }
    if (out.empty() || out[0] != '/') out.insert(out.begin(), '/');
    if (out.size() > 1 && out.back() == '/') out.pop_back();
    return out;
}
}
