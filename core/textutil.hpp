// Portable text/time helpers shared by the Windows adapter and macOS tests.
#pragma once
#include <cstdint>
#include <string>

namespace apfsbridge {
// UTF-16 (wchar_t-agnostic) <-> UTF-8. Invalid input (lone surrogates) becomes U+FFFD.
std::string utf16ToUtf8(const char16_t *s, size_t len);
std::u16string utf8ToUtf16(const std::string &s);
// Windows FILETIME (100ns ticks since 1601) from POSIX nanoseconds; clamps to >= 0.
uint64_t posixNsToFiletime(int64_t ns);
// WinFsp passes "\dir\file"; produce "/dir/file" (no trailing slash except root "/").
std::string normalizePath(const std::string &utf8WinPath);
}
