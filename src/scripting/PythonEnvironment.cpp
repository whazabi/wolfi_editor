#include "scripting/PythonEnvironment.h"

#include "app/RuntimePaths.h"
#include "app/Settings.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <string_view>
#include <system_error>

namespace wolfi::scripting {
namespace {

bool g_venvChangePending = false;

std::string Trim(std::string_view text)
{
  const auto notSpace = [](unsigned char c) { return std::isspace(c) == 0; };
  const auto begin = std::find_if(text.begin(), text.end(), notSpace);
  const auto end = std::find_if(text.rbegin(), text.rend(), notSpace).base();
  return begin < end ? std::string(begin, end) : std::string();
}

// "3.14.4" -> "3.14"
std::string MajorMinor(std::string_view version)
{
  const size_t firstDot = version.find('.');
  if (firstDot == std::string_view::npos) {
    return std::string(version);
  }
  const size_t secondDot = version.find('.', firstDot + 1);
  return std::string(version.substr(0, secondDot));
}

// Reads `key = value` from pyvenv.cfg. Returns an empty string when the key is missing.
std::string ReadVenvConfigValue(const std::filesystem::path& configPath, std::string_view key)
{
  std::ifstream file(configPath);
  std::string line;
  while (std::getline(file, line)) {
    const size_t separator = line.find('=');
    if (separator == std::string::npos) {
      continue;
    }
    if (Trim(std::string_view(line).substr(0, separator)) == key) {
      return Trim(std::string_view(line).substr(separator + 1));
    }
  }
  return {};
}

}  // namespace

std::string EmbeddedPythonVersion()
{
  return std::to_string(WOLFI_PYTHON_VERSION_MAJOR) + "." + std::to_string(WOLFI_PYTHON_VERSION_MINOR);
}

std::filesystem::path DefaultVenvDirectory()
{
  return app::UserDataDirectory() / "python" / ("venv-" + EmbeddedPythonVersion());
}

std::filesystem::path ConfiguredVenvDirectory()
{
  const std::string configured = app::Settings::Get().GetString(kVenvSettingKey);
  return configured.empty() ? DefaultVenvDirectory() : std::filesystem::path(configured);
}

bool ChooseVenv(const std::string& utf8Path, std::string& error)
{
  VenvInfo info;
  if (!InspectVenv(std::filesystem::path(std::u8string(utf8Path.begin(), utf8Path.end())), info, error)) {
    return false;
  }
  app::Settings::Get().SetString(kVenvSettingKey, utf8Path);
  g_venvChangePending = true;
  return true;
}

void ResetVenv()
{
  app::Settings::Get().SetString(kVenvSettingKey, "");
  g_venvChangePending = true;
}

bool IsVenvChangePending()
{
  return g_venvChangePending;
}

bool IsDefaultVenvConfigured()
{
  return app::Settings::Get().GetString(kVenvSettingKey).empty();
}

bool InspectVenv(const std::filesystem::path& root, VenvInfo& info, std::string& error)
{
  std::error_code ec;
  const std::filesystem::path configPath = root / "pyvenv.cfg";
  if (!std::filesystem::is_regular_file(configPath, ec)) {
    error = "'" + root.string() + "' is not a Python virtual environment (no pyvenv.cfg)";
    return false;
  }

  // Python 3.11+ writes "version"; older venvs (and virtualenv) use "version_info".
  std::string version = ReadVenvConfigValue(configPath, "version");
  if (version.empty()) {
    version = ReadVenvConfigValue(configPath, "version_info");
  }
  const std::string expected = EmbeddedPythonVersion();
  if (!version.empty() && MajorMinor(version) != expected) {
    error = "venv '" + root.string() + "' uses Python " + version + ", but the editor embeds Python " + expected;
    return false;
  }

  info = VenvInfo{};
  info.root = root;
#if defined(_WIN32)
  info.binDirectory = root / "Scripts";
  info.executable = info.binDirectory / "python.exe";
  info.sitePackages = root / "Lib" / "site-packages";
#else
  info.binDirectory = root / "bin";
  info.executable = info.binDirectory / "python";
  info.sitePackages = root / "lib" / ("python" + expected) / "site-packages";
#endif

  if (!std::filesystem::is_directory(info.sitePackages, ec)) {
    error = "venv '" + root.string() + "' has no " + info.sitePackages.string() +
            (version.empty() ? " (is it a Python " + expected + " venv?)" : std::string());
    return false;
  }
  return true;
}

}  // namespace wolfi::scripting
