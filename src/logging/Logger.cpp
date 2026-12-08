#include "logging/Logger.h"
#include "app/BuildInfo.h"

#include <cstdlib>
#include <deque>
#include <fstream>
#include <iostream>
#include <mutex>
#include <string>

#ifdef _WIN32
#  include <windows.h>
#endif

namespace wolfi::logging {

namespace {

// Maximum number of entries kept in memory for the log panel. Older entries are dropped.
constexpr std::size_t kMaxRetainedEntries = 5000;

std::mutex& LogMutex()
{
  static std::mutex mutex;
  return mutex;
}

struct LogBuffer {
  std::deque<LogEntry> entries;
  std::uint64_t nextSequence = 0;
};

LogBuffer& Buffer()
{
  static LogBuffer buffer;
  return buffer;
}

std::string_view LevelPrefix(LogLevel level)
{
  switch (level) {
    case LogLevel::Warning:
      return "[warning] ";
    case LogLevel::Error:
      return "[error] ";
    case LogLevel::Info:
      break;
  }
  return {};
}

}  // namespace

void Logger::Log(std::string_view message, LogLevel level)
{
  const std::string line = std::string(LevelPrefix(level)) + std::string(message);

  {
    std::lock_guard<std::mutex> lock(LogMutex());

    std::cerr << line << '\n';

    std::ofstream stream(LogFilePath(), std::ios::app);
    if (stream) {
      stream << line << '\n';
    }

    LogBuffer& buffer = Buffer();
    buffer.entries.push_back(LogEntry{buffer.nextSequence++, level, std::string(message)});
    while (buffer.entries.size() > kMaxRetainedEntries) {
      buffer.entries.pop_front();
    }
  }

#ifdef _WIN32
  std::string withNewline = line + "\n";
  OutputDebugStringA(withNewline.c_str());
#endif
}

std::uint64_t Logger::CopyEntriesSince(std::uint64_t firstSequence, std::vector<LogEntry>& out)
{
  std::lock_guard<std::mutex> lock(LogMutex());
  const LogBuffer& buffer = Buffer();
  if (firstSequence >= buffer.nextSequence || buffer.entries.empty()) {
    return buffer.nextSequence;
  }
  const std::uint64_t oldest = buffer.entries.front().sequence;
  const std::size_t start = firstSequence > oldest ? static_cast<std::size_t>(firstSequence - oldest) : 0;
  out.insert(out.end(), buffer.entries.begin() + static_cast<std::ptrdiff_t>(start), buffer.entries.end());
  return buffer.nextSequence;
}

std::filesystem::path Logger::LogFilePath()
{
  return std::filesystem::current_path() / "/tmp" / (std::string(app::kEditorName) + ".log");
}

}  // namespace wolfi::logging
