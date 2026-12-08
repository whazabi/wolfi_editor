#pragma once

#include <filesystem>
#include <string>

namespace wolfi::scripting {

// Settings key holding the path of a user-chosen venv. Empty selects the default venv.
inline constexpr const char* kVenvSettingKey = "python.venv";

// A Python virtual environment the Scripting panel takes its site-packages from.
struct VenvInfo {
  std::filesystem::path root;
  std::filesystem::path sitePackages;
  // The venv's interpreter (bin/python or Scripts\python.exe), used as sys.executable so subprocesses
  // such as `python -m pip` run inside the venv.
  std::filesystem::path executable;
  std::filesystem::path binDirectory;
};

// The editor's own venv: <UserDataDirectory>/python/venv-<major>.<minor>. One per Python version, so an
// editor update to a newer Python never reuses incompatible packages.
[[nodiscard]] std::filesystem::path DefaultVenvDirectory();

// The venv chosen in the settings, or DefaultVenvDirectory() when none is set.
[[nodiscard]] std::filesystem::path ConfiguredVenvDirectory();
[[nodiscard]] bool IsDefaultVenvConfigured();

// Fills `info` for the venv at `root`. Returns false with a readable reason in `error` when `root` is not
// a venv (no pyvenv.cfg) or was created for a different Python major.minor version than the embedded one:
// compiled packages would not load.
[[nodiscard]] bool InspectVenv(const std::filesystem::path& root, VenvInfo& info, std::string& error);

// Stores the venv at `utf8Path` in the settings after InspectVenv accepted it. Returns false with a readable
// reason in `error` and leaves the settings unchanged otherwise. Takes effect after an editor restart.
[[nodiscard]] bool ChooseVenv(const std::string& utf8Path, std::string& error);
// Selects the default venv again. Takes effect after an editor restart.
void ResetVenv();
// True after ChooseVenv or ResetVenv changed the venv during this run.
[[nodiscard]] bool IsVenvChangePending();

// "3.14": the embedded Python's major.minor version.
[[nodiscard]] std::string EmbeddedPythonVersion();

}  // namespace wolfi::scripting
