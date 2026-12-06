#include "log.hpp"
#include <cstdarg>
#include <cstdio>
#include <ctime>
#include <mutex>

namespace apfsbridge {
static std::mutex g_mu;
static LogLevel g_level = LogLevel::Info;
static std::function<void(LogLevel, const std::string &)> g_sink;
static FILE *g_file = nullptr;

void logSetLevel(LogLevel l) { g_level = l; }
LogLevel logLevel() { return g_level; }
void logSetSink(std::function<void(LogLevel, const std::string &)> s) { std::lock_guard<std::mutex> l(g_mu); g_sink = std::move(s); }
void logSetFile(const std::string &path) {
    std::lock_guard<std::mutex> l(g_mu);
    if (g_file) { fclose(g_file); g_file = nullptr; }
    if (!path.empty()) g_file = fopen(path.c_str(), "ab");
}
void logf(LogLevel lvl, const char *fmt, ...) {
    if (lvl > g_level) return;
    char msg[2048];
    va_list ap; va_start(ap, fmt); vsnprintf(msg, sizeof msg, fmt, ap); va_end(ap);
    static const char *names[] = {"ERROR", "WARN ", "INFO ", "DEBUG"};
    time_t t = time(nullptr); struct tm tmv;
#ifdef _WIN32
    localtime_s(&tmv, &t);
#else
    localtime_r(&t, &tmv);
#endif
    char ts[32]; strftime(ts, sizeof ts, "%Y-%m-%d %H:%M:%S", &tmv);
    std::string line = std::string(ts) + " " + names[(int)lvl] + " " + msg;
    std::lock_guard<std::mutex> l(g_mu);
    if (g_file) { fprintf(g_file, "%s\n", line.c_str()); fflush(g_file); }
    if (g_sink) g_sink(lvl, line); else fprintf(stderr, "%s\n", line.c_str());
}
}
