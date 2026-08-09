#include "logging/Logger.h"

#include <cstdlib>
#include <fstream>
#include <iostream>
#include <mutex>
#include <string>

#ifdef _WIN32
#  include <windows.h>
#endif

namespace wolfi::logging {

namespace {

std::mutex& LogMutex()
{
  static std::mutex mutex;
  return mutex;
}

}  // namespace

void Logger::Log(std::string_view message)
{

  const std::string line(message);

  {
    std::lock_guard<std::mutex> lock(LogMutex());

    std::cerr << line << '\n';

    std::ofstream stream(LogFilePath(), std::ios::app);
    if (stream) {
      stream << line << '\n';
    }
  }

#ifdef _WIN32
  std::string withNewline = line + "\n";
  OutputDebugStringA(withNewline.c_str());
#endif
}

std::filesystem::path Logger::LogFilePath()
{
  return std::filesystem::current_path() / "/tmp/wolfikano.log";
}

}  // namespace wolfi::logging
