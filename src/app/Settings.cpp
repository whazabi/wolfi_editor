#include "app/Settings.h"

#include "app/RuntimePaths.h"
#include "logging/Logger.h"

#include <pxr/base/js/json.h>

#include <fstream>
#include <sstream>
#include <system_error>
#include <utility>

namespace wolfi::app {

Settings& Settings::Get()
{
  static Settings settings(UserConfigDirectory() / "settings.json");
  return settings;
}

Settings::Settings(std::filesystem::path filePath) : _filePath(std::move(filePath))
{
  _Load();
}

std::string Settings::GetString(std::string_view key, std::string_view fallback) const
{
  std::lock_guard lock(_mutex);
  if (const auto it = _values.find(key); it != _values.end()) {
    if (const auto* value = std::get_if<std::string>(&it->second)) {
      return *value;
    }
  }
  return std::string(fallback);
}

void Settings::SetString(std::string_view key, std::string value)
{
  std::lock_guard lock(_mutex);
  _values.insert_or_assign(std::string(key), Value(std::move(value)));
  ++_revision;
  _Save();
}

std::vector<std::string> Settings::GetStringList(std::string_view key) const
{
  std::lock_guard lock(_mutex);
  if (const auto it = _values.find(key); it != _values.end()) {
    if (const auto* values = std::get_if<std::vector<std::string>>(&it->second)) {
      return *values;
    }
  }
  return {};
}

void Settings::SetStringList(std::string_view key, std::vector<std::string> values)
{
  std::lock_guard lock(_mutex);
  _values.insert_or_assign(std::string(key), Value(std::move(values)));
  ++_revision;
  _Save();
}

void Settings::Reload()
{
  std::lock_guard lock(_mutex);
  _values.clear();
  _Load();
  ++_revision;
}

void Settings::_Load()
{
  std::error_code error;
  if (!std::filesystem::exists(_filePath, error)) {
    return;
  }

  std::ifstream file(_filePath, std::ios::binary);
  std::stringstream contents;
  contents << file.rdbuf();

  pxr::JsParseError parseError;
  const pxr::JsValue root = pxr::JsParseString(contents.str(), &parseError);
  if (!root.IsObject()) {
    logging::Logger::Warning("Settings: ignoring unreadable " + _filePath.string() + " (line " +
                             std::to_string(parseError.line) + ": " + parseError.reason + ")");
    return;
  }

  for (const auto& [key, value] : root.GetJsObject()) {
    if (value.IsString()) {
      _values.insert_or_assign(key, Value(value.GetString()));
    }
    else if (value.IsArrayOf<std::string>()) {
      _values.insert_or_assign(key, Value(value.GetArrayOf<std::string>()));
    }
  }
}

void Settings::_Save() const
{
  pxr::JsObject root;
  for (const auto& [key, value] : _values) {
    if (const auto* text = std::get_if<std::string>(&value)) {
      root[key] = pxr::JsValue(*text);
    }
    else if (const auto* list = std::get_if<std::vector<std::string>>(&value)) {
      pxr::JsArray array;
      for (const std::string& entry : *list) {
        array.emplace_back(entry);
      }
      root[key] = pxr::JsValue(array);
    }
  }

  std::error_code error;
  std::filesystem::create_directories(_filePath.parent_path(), error);
  // Write to a temporary file first so a crash never leaves a truncated settings file behind.
  const std::filesystem::path tempPath = _filePath.string() + ".tmp";
  {
    std::ofstream file(tempPath, std::ios::binary | std::ios::trunc);
    if (!file) {
      logging::Logger::Warning("Settings: cannot write " + tempPath.string());
      return;
    }
    file << pxr::JsWriteToString(pxr::JsValue(root)) << '\n';
  }
  std::filesystem::rename(tempPath, _filePath, error);
  if (error) {
    logging::Logger::Warning("Settings: cannot replace " + _filePath.string() + ": " + error.message());
  }
}

}  // namespace wolfi::app
