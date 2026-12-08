#pragma once

#include <filesystem>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace wolfi::app {

// Small persistent key/value store for user preferences, saved as JSON in
// UserConfigDirectory()/settings.json. Values are strings or string lists. Every Set* call writes the file.
//
// Keys in use:
//   python.venv             path of a user-chosen Python venv; empty selects the editor's default venv
//   scripting.openFiles     script files that were open in the Scripting panel
//   scripting.lastDirectory directory of the last opened/saved script
//   viewport.defaultRenderer Hydra renderer plugin id the Viewport starts with; empty selects the built-in fallback
//   viewport.rendererPluginPaths folders of user-imported Hydra renderer plugins, registered at startup
class Settings {
 public:
  // The process-wide settings, loaded from disk on first use.
  [[nodiscard]] static Settings& Get();

  [[nodiscard]] std::string GetString(std::string_view key, std::string_view fallback = {}) const;
  void SetString(std::string_view key, std::string value);

  [[nodiscard]] std::vector<std::string> GetStringList(std::string_view key) const;
  void SetStringList(std::string_view key, std::vector<std::string> values);

  [[nodiscard]] const std::filesystem::path& GetFilePath() const { return _filePath; }

  // Discards the values in memory and reads the file again, e.g. after it was edited outside the editor.
  void Reload();

 private:
  using Value = std::variant<std::string, std::vector<std::string>>;

  explicit Settings(std::filesystem::path filePath);
  void _Load();
  void _Save() const;

  std::filesystem::path _filePath;
  mutable std::mutex _mutex;
  std::map<std::string, Value, std::less<>> _values;
};

}  // namespace wolfi::app
