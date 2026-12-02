#include "app/RuntimePaths.h"

#include <string_view>
#include <system_error>
#include <vector>

#if defined(_WIN32)
#  if !defined(WIN32_LEAN_AND_MEAN)
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <Windows.h>
#elif defined(__APPLE__)
#  include <mach-o/dyld.h>
#else
#  include <unistd.h>
#endif

namespace wolfi::app {
namespace {

std::filesystem::path QueryExecutableDirectory()
{
#if defined(_WIN32)
  std::vector<char> buffer(MAX_PATH);
  for (;;) {
    const DWORD written = GetModuleFileNameA(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    if (written == 0) {
      return std::filesystem::current_path();
    }
    if (written < buffer.size() - 1) {
      return std::filesystem::path(buffer.data()).parent_path();
    }
    buffer.resize(buffer.size() * 2);
  }
#elif defined(__APPLE__)
  uint32_t size = 0;
  _NSGetExecutablePath(nullptr, &size);
  std::vector<char> buffer(size);
  if (_NSGetExecutablePath(buffer.data(), &size) == 0) {
    return std::filesystem::path(buffer.data()).parent_path();
  }
  return std::filesystem::current_path();
#else
  std::vector<char> buffer(4096);
  const ssize_t written = readlink("/proc/self/exe", buffer.data(), buffer.size() - 1);
  if (written > 0) {
    buffer[static_cast<size_t>(written)] = '\0';
    return std::filesystem::path(buffer.data()).parent_path();
  }
  return std::filesystem::current_path();
#endif
}

std::filesystem::path ResolveDirectory(std::string_view relativeName, const char* buildTreeFallback)
{
  std::error_code error;
  const std::filesystem::path deployed = ExecutableDirectory() / relativeName;
  if (std::filesystem::is_directory(deployed, error)) {
    return deployed;
  }
  if (buildTreeFallback != nullptr && buildTreeFallback[0] != '\0') {
    return buildTreeFallback;
  }
  return deployed;
}

}  // namespace

const std::filesystem::path& ExecutableDirectory()
{
  static const std::filesystem::path directory = [] {
    std::error_code error;
    std::filesystem::path path = QueryExecutableDirectory();
    std::filesystem::path canonical = std::filesystem::weakly_canonical(path, error);
    return error ? path : canonical;
  }();
  return directory;
}

const std::filesystem::path& ShaderDirectory()
{
#ifdef WOLFI_SHADER_DIR
  static const std::filesystem::path directory = ResolveDirectory("shaders", WOLFI_SHADER_DIR);
#else
  static const std::filesystem::path directory = ResolveDirectory("shaders", nullptr);
#endif
  return directory;
}

const std::filesystem::path& AssetDirectory()
{
#ifdef WOLFI_ASSET_DIR
  static const std::filesystem::path directory = ResolveDirectory("assets", WOLFI_ASSET_DIR);
#else
  static const std::filesystem::path directory = ResolveDirectory("assets", nullptr);
#endif
  return directory;
}

}  // namespace wolfi::app
