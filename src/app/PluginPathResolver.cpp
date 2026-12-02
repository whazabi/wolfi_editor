#include "app/PluginPathResolver.h"

#include "logging/Logger.h"

#include <pxr/base/plug/registry.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <sstream>
#include <string>
#include <string_view>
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

constexpr std::string_view kPluginPathEnv = "PXR_PLUGINPATH_NAME";

#if defined(_WIN32)
constexpr char kPathListSeparator = ';';
#else
constexpr char kPathListSeparator = ':';
#endif

std::filesystem::path ResolveExistingPath(const std::filesystem::path& path)
{
  std::error_code error;
  std::filesystem::path resolved = std::filesystem::weakly_canonical(path, error);
  if (error) {
    resolved = std::filesystem::absolute(path, error);
  }
  return error ? path : resolved;
}

std::filesystem::path GetExecutableDirectory()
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

bool DirectoryContainsPlugInfo(const std::filesystem::path& directory, std::vector<std::filesystem::path>& plugInfoFiles)
{
  std::error_code error;
  if (!std::filesystem::is_directory(directory, error)) {
    return false;
  }

  std::filesystem::recursive_directory_iterator iterator(
      directory, std::filesystem::directory_options::skip_permission_denied, error);
  std::filesystem::recursive_directory_iterator end;
  for (; !error && iterator != end; iterator.increment(error)) {
    if (!iterator->is_regular_file(error)) {
      continue;
    }
    if (iterator->path().filename() == "plugInfo.json") {
      plugInfoFiles.push_back(ResolveExistingPath(iterator->path()));
    }
  }

  return !plugInfoFiles.empty();
}

bool ContainsPath(const std::vector<std::filesystem::path>& paths, const std::filesystem::path& path)
{
  return std::any_of(paths.begin(), paths.end(), [&path](const std::filesystem::path& existing) {
    return existing == path;
  });
}

void AppendUniquePath(std::vector<std::filesystem::path>& paths, const std::filesystem::path& path)
{
  const std::filesystem::path resolved = ResolveExistingPath(path);
  if (!resolved.empty() && !ContainsPath(paths, resolved)) {
    paths.push_back(resolved);
  }
}

std::vector<std::filesystem::path> SplitPathList(const std::string& pathList)
{
  std::vector<std::filesystem::path> paths;
  std::stringstream stream(pathList);
  std::string entry;
  while (std::getline(stream, entry, kPathListSeparator)) {
    if (!entry.empty()) {
      AppendUniquePath(paths, std::filesystem::path(entry));
    }
  }
  return paths;
}

std::string JoinPathList(const std::vector<std::filesystem::path>& paths)
{
  std::string result;
  for (const std::filesystem::path& path : paths) {
    if (!result.empty()) {
      result.push_back(kPathListSeparator);
    }
    result += path.string();
  }
  return result;
}

void SetEnvironmentVariableValue(const std::string& name, const std::string& value)
{
#if defined(_WIN32)
  _putenv_s(name.c_str(), value.c_str());
#else
  setenv(name.c_str(), value.c_str(), 1);
#endif
}

}  // namespace

void PluginPathResolver::Initialize()
{
  static bool initialized = false;
  if (initialized) {
    return;
  }
  initialized = true;

  const std::filesystem::path exeDirectory = ResolveExistingPath(GetExecutableDirectory());
  const std::vector<std::filesystem::path> managedDirectories = {
      exeDirectory / "usd",
      exeDirectory / "plugins",
  };

  std::vector<std::filesystem::path> pluginPaths;
  std::vector<std::filesystem::path> discoveredPlugInfos;

  for (const std::filesystem::path& directory : managedDirectories) {
    std::vector<std::filesystem::path> directoryPlugInfos;
    if (DirectoryContainsPlugInfo(directory, directoryPlugInfos)) {
      AppendUniquePath(pluginPaths, directory);
      discoveredPlugInfos.insert(discoveredPlugInfos.end(), directoryPlugInfos.begin(), directoryPlugInfos.end());
    }
    else {
      logging::Logger::Warning("USD plugin scan skipped empty path: " + ResolveExistingPath(directory).string());
    }
  }

  if (const char* existingEnv = std::getenv(kPluginPathEnv.data()); existingEnv != nullptr && existingEnv[0] != '\0') {
    for (const std::filesystem::path& existingPath : SplitPathList(existingEnv)) {
      AppendUniquePath(pluginPaths, existingPath);
    }
  }

  const std::string pluginPathValue = JoinPathList(pluginPaths);
  SetEnvironmentVariableValue(std::string(kPluginPathEnv), pluginPathValue);

  logging::Logger::Log("USD plugin search path: " + (pluginPathValue.empty() ? std::string("<empty>") : pluginPathValue));
  std::vector<std::string> plugInfoPaths;
  plugInfoPaths.reserve(discoveredPlugInfos.size());
  for (const std::filesystem::path& plugInfo : discoveredPlugInfos) {
    logging::Logger::Log("Discovered USD plugInfo: " + plugInfo.string());
    plugInfoPaths.push_back(plugInfo.string());
  }

  if (!plugInfoPaths.empty()) {
    const pxr::PlugPluginPtrVector registeredPlugins = pxr::PlugRegistry::GetInstance().RegisterPlugins(plugInfoPaths);
    logging::Logger::Log("Registered USD plugins: " + std::to_string(registeredPlugins.size()));
  }
}

}  // namespace wolfi::app
