#include "app/RuntimePaths.h"
#include "app/BuildInfo.h"

#include <cstdlib>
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

std::filesystem::path EnvironmentPath(const char* name)
{
#if defined(_WIN32)
  // _wgetenv keeps non-ASCII user names intact.
  std::wstring wideName;
  for (const char* c = name; *c != '\0'; ++c) {
    wideName.push_back(static_cast<wchar_t>(*c));
  }
  if (const wchar_t* value = _wgetenv(wideName.c_str()); value != nullptr && value[0] != L'\0') {
    return std::filesystem::path(value);
  }
#else
  if (const char* value = std::getenv(name); value != nullptr && value[0] != '\0') {
    return std::filesystem::path(value);
  }
#endif
  return {};
}

// Resolves a per-user base directory: the environment variable if set (and absolute), else HOME/fallback.
std::filesystem::path UserBaseDirectory([[maybe_unused]] const char* xdgVariable,
                                        [[maybe_unused]] const char* homeFallback)
{
#if defined(_WIN32)
  std::filesystem::path base = EnvironmentPath("APPDATA");
  if (base.empty()) {
    base = EnvironmentPath("USERPROFILE");
  }
#else
  std::filesystem::path base = EnvironmentPath(xdgVariable);
  if (base.empty() || !base.is_absolute()) {
    base = EnvironmentPath("HOME") / homeFallback;
  }
#endif
  if (base.empty()) {
    std::error_code error;
    base = std::filesystem::temp_directory_path(error);
  }
  return base / kEditorName;
}

// Like ResolveDirectory, but for a file below the executable directory.
std::filesystem::path ResolveFile(const std::filesystem::path& relativePath, const char* buildTreeFallback)
{
  std::error_code error;
  const std::filesystem::path deployed = ExecutableDirectory() / relativePath;
  if (std::filesystem::exists(deployed, error)) {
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

const std::filesystem::path& UserConfigDirectory()
{
  static const std::filesystem::path directory = UserBaseDirectory("XDG_CONFIG_HOME", ".config");
  return directory;
}

const std::filesystem::path& UserDataDirectory()
{
  static const std::filesystem::path directory = UserBaseDirectory("XDG_DATA_HOME", ".local/share");
  return directory;
}

const std::filesystem::path& PythonHomeDirectory()
{
#ifdef WOLFI_PYTHON_HOME
  static const std::filesystem::path directory = ResolveDirectory("python", WOLFI_PYTHON_HOME);
#else
  static const std::filesystem::path directory = ResolveDirectory("python", nullptr);
#endif
  return directory;
}

const std::filesystem::path& PythonExecutable()
{
#if defined(_WIN32)
  static const std::filesystem::path deployedRelative = std::filesystem::path("python") / "python.exe";
#else
  static const std::filesystem::path deployedRelative =
      std::filesystem::path("python") / "bin" / WOLFI_PYTHON_EXECUTABLE_NAME;
#endif
#ifdef WOLFI_PYTHON_EXECUTABLE
  static const std::filesystem::path executable = ResolveFile(deployedRelative, WOLFI_PYTHON_EXECUTABLE);
#else
  static const std::filesystem::path executable = ResolveFile(deployedRelative, nullptr);
#endif
  return executable;
}

const std::filesystem::path& PxrPythonDirectory()
{
#ifdef WOLFI_PXR_PYTHON_DIR
  static const std::filesystem::path directory =
      ResolveDirectory((std::filesystem::path("python") / "usd").string(), WOLFI_PXR_PYTHON_DIR);
#else
  static const std::filesystem::path directory =
      ResolveDirectory((std::filesystem::path("python") / "usd").string(), nullptr);
#endif
  return directory;
}

}  // namespace wolfi::app
