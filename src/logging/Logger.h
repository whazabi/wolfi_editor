#pragma once

#include <filesystem>
#include <string_view>

namespace wolfi::logging {

class Logger {
 public:
  static void Log(std::string_view message);
  static std::filesystem::path LogFilePath();

 private:
  static bool _EnvEnabled(const char* name);
};

}  // namespace wolfi::logging
