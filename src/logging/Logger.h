#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace wolfi::logging {

enum class LogLevel { Info, Warning, Error };

struct LogEntry {
  // Monotonically increasing id of the entry, starting at 0. Stays valid after older entries were dropped.
  std::uint64_t sequence = 0;
  LogLevel level = LogLevel::Info;
  std::string message;
};

class Logger {
 public:
  static void Log(std::string_view message, LogLevel level = LogLevel::Info);
  static void Warning(std::string_view message) { Log(message, LogLevel::Warning); }
  static void Error(std::string_view message) { Log(message, LogLevel::Error); }

  // Appends all retained entries with sequence >= firstSequence to out and returns the sequence the next
  // call should pass to receive only newer entries. Thread-safe.
  static std::uint64_t CopyEntriesSince(std::uint64_t firstSequence, std::vector<LogEntry>& out);

  static std::filesystem::path LogFilePath();

 private:
  static bool _EnvEnabled(const char* name);
};

}  // namespace wolfi::logging
