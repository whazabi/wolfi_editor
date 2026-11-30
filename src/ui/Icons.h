#pragma once

#include <filesystem>
#include <string_view>

namespace wolfi::ui {

// Resolves a file name inside the editor's assets/icons directory.
[[nodiscard]] inline std::filesystem::path IconPath(std::string_view fileName)
{
#ifdef WOLFI_ASSET_DIR
  return std::filesystem::path(WOLFI_ASSET_DIR) / "icons" / std::filesystem::path(fileName);
#else
  return std::filesystem::path("assets") / "icons" / std::filesystem::path(fileName);
#endif
}

}  // namespace wolfi::ui
