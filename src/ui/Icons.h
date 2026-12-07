#pragma once

#include "app/RuntimePaths.h"

#include <filesystem>
#include <string_view>

namespace wolfi::ui {

// Resolves a file name inside the editor's assets/icons directory.
[[nodiscard]] inline std::filesystem::path IconPath(std::string_view fileName)
{
  return app::AssetDirectory() / "icons" / std::filesystem::path(fileName);
}

}  // namespace wolfi::ui
