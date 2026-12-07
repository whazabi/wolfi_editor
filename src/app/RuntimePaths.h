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

}  // namespace wolfi::app
