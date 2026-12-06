// Tiny thread-safe logger. Sinks: stderr (CLI), in-memory ring + callback (GUI), file.
#pragma once
#include <functional>
#include <string>

namespace apfsbridge {
enum class LogLevel { Error = 0, Warn = 1, Info = 2, Debug = 3 };
void logSetLevel(LogLevel l);
LogLevel logLevel();
void logSetSink(std::function<void(LogLevel, const std::string &)> sink);  // replaces default stderr sink
void logSetFile(const std::string &path);                                  // also append to a file
void logf(LogLevel l, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
#define LOG_E(...) ::apfsbridge::logf(::apfsbridge::LogLevel::Error, __VA_ARGS__)
#define LOG_W(...) ::apfsbridge::logf(::apfsbridge::LogLevel::Warn, __VA_ARGS__)
#define LOG_I(...) ::apfsbridge::logf(::apfsbridge::LogLevel::Info, __VA_ARGS__)
#define LOG_D(...) ::apfsbridge::logf(::apfsbridge::LogLevel::Debug, __VA_ARGS__)
}
