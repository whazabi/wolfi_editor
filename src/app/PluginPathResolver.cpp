#include "app/PluginPathResolver.h"

#include "app/RuntimePaths.h"
#include "app/Settings.h"

#include "logging/Logger.h"

#include <pxr/base/js/json.h>
#include <pxr/base/plug/registry.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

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

std::filesystem::path PathFromUtf8(const std::string& text)
{
  return std::filesystem::path(std::u8string(text.begin(), text.end()));
}

// Reads a plugInfo.json. USD allows '#' comment lines in these files, which the JSON parser does not.
pxr::JsValue ReadPlugInfo(const std::filesystem::path& path, std::string& error)
{
  std::ifstream file(path, std::ios::binary);
  if (!file) {
    error = "cannot read " + path.string();
    return {};
  }
  std::string contents;
  std::string line;
  while (std::getline(file, line)) {
    const size_t first = line.find_first_not_of(" \t");
    if (first != std::string::npos && line[first] == '#') {
      continue;
    }
    contents += line;
    contents += '\n';
  }
  pxr::JsParseError parseError;
  pxr::JsValue root = pxr::JsParseString(contents, &parseError);
  if (!root.IsObject()) {
    error = path.string() + " is not valid JSON (line " + std::to_string(parseError.line) + ": " + parseError.reason +
            ")";
  }
  return root;
}

const pxr::JsValue* FindMember(const pxr::JsObject& object, const char* key)
{
  const auto it = object.find(key);
  return it == object.end() ? nullptr : &it->second;
}

// Appends the names of the types in `plugInfo` that list HdRendererPlugin among their bases.
void CollectRendererTypes(const pxr::JsValue& plugInfo, std::vector<std::string>& types)
{
  if (!plugInfo.IsObject()) {
    return;
  }
  const pxr::JsValue* plugins = FindMember(plugInfo.GetJsObject(), "Plugins");
  if (plugins == nullptr || !plugins->IsArray()) {
    return;
  }
  for (const pxr::JsValue& plugin : plugins->GetJsArray()) {
    if (!plugin.IsObject()) {
      continue;
    }
    const pxr::JsValue* info = FindMember(plugin.GetJsObject(), "Info");
    if (info == nullptr || !info->IsObject()) {
      continue;
    }
    const pxr::JsValue* typeMap = FindMember(info->GetJsObject(), "Types");
    if (typeMap == nullptr || !typeMap->IsObject()) {
      continue;
    }
    for (const auto& [typeName, type] : typeMap->GetJsObject()) {
      if (!type.IsObject()) {
        continue;
      }
      const pxr::JsValue* bases = FindMember(type.GetJsObject(), "bases");
      if (bases != nullptr && bases->IsArrayOf<std::string>()) {
        const std::vector<std::string> baseNames = bases->GetArrayOf<std::string>();
        if (std::find(baseNames.begin(), baseNames.end(), "HdRendererPlugin") != baseNames.end()) {
          types.push_back(typeName);
        }
      }
    }
  }
}

}  // namespace

std::vector<std::string> PluginPathResolver::FindRendererPluginTypes(const std::filesystem::path& directory,
                                                                     std::string& error)
{
  std::vector<std::filesystem::path> plugInfoFiles;
  if (!DirectoryContainsPlugInfo(directory, plugInfoFiles)) {
    error = "no plugInfo.json found in " + directory.string();
    return {};
  }

  std::vector<std::string> types;
  std::string parseError;
  for (const std::filesystem::path& plugInfoFile : plugInfoFiles) {
    CollectRendererTypes(ReadPlugInfo(plugInfoFile, parseError), types);
  }
  if (types.empty()) {
    error = parseError.empty() ? "no Hydra renderer plugin (a type based on HdRendererPlugin) found in " +
                                     directory.string()
                               : parseError;
  }
  return types;
}

void PluginPathResolver::Initialize()
{
  static bool initialized = false;
  if (initialized) {
    return;
  }
  initialized = true;

  const std::filesystem::path exeDirectory = ExecutableDirectory();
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

  for (const std::string& imported : Settings::Get().GetStringList(kRendererPluginPathsSettingKey)) {
    const std::filesystem::path directory = PathFromUtf8(imported);
    std::vector<std::filesystem::path> directoryPlugInfos;
    if (DirectoryContainsPlugInfo(directory, directoryPlugInfos)) {
      AppendUniquePath(pluginPaths, directory);
      for (const std::filesystem::path& plugInfo : directoryPlugInfos) {
        if (!ContainsPath(discoveredPlugInfos, plugInfo)) {
          discoveredPlugInfos.push_back(plugInfo);
        }
      }
    }
    else {
      logging::Logger::Warning("Imported renderer plugin folder has no plugInfo.json: " + imported);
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
