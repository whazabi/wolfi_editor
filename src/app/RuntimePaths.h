#pragma once

#include <filesystem>

namespace wolfi::app {

// Directory that contains the running executable (symlinks resolved).
[[nodiscard]] const std::filesystem::path& ExecutableDirectory();

// Compiled SPIR-V shaders. Prefers <exe>/shaders (deployed layout), falls back
// to the build-tree directory baked in via WOLFI_SHADER_DIR for dev builds.
[[nodiscard]] const std::filesystem::path& ShaderDirectory();

// Fonts and icons. Prefers <exe>/assets (deployed layout), falls back to the
// source-tree directory baked in via WOLFI_ASSET_DIR for dev builds.
[[nodiscard]] const std::filesystem::path& AssetDirectory();

// Per-user directory for editor settings: $XDG_CONFIG_HOME/<app name> (~/.config/WolfiKano) on Linux,
// %APPDATA%\<app name> on Windows. Not created by this call.
[[nodiscard]] const std::filesystem::path& UserConfigDirectory();

// Per-user directory for editor data such as the default Python venv: $XDG_DATA_HOME/<app name>
// (~/.local/share/WolfiKano) on Linux, %APPDATA%\<app name> on Windows. Not created by this call.
[[nodiscard]] const std::filesystem::path& UserDataDirectory();

// Home (prefix) of the bundled Python runtime: <exe>/python in deployed builds, the vcpkg python3 install
// in dev builds (WOLFI_PYTHON_HOME).
[[nodiscard]] const std::filesystem::path& PythonHomeDirectory();

// The bundled stand-alone Python interpreter (used to create virtual environments).
[[nodiscard]] const std::filesystem::path& PythonExecutable();

// Directory that contains the pxr package (USD's Python bindings): <exe>/python/usd when deployed,
// the vcpkg usd install in dev builds (WOLFI_PXR_PYTHON_DIR).
[[nodiscard]] const std::filesystem::path& PxrPythonDirectory();

}  // namespace wolfi::app
