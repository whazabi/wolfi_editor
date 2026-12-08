#pragma once

#include <string>

namespace wolfi::ui {

// True for the USD formats the editor currently supports: .usd, .usda and .usdc (case-insensitive).
[[nodiscard]] bool IsSupportedUsdFile(const std::string& path);

// Shows a native "open file" dialog filtered to the supported USD files.
// Returns the selected path, or an empty string if the dialog was cancelled or is unavailable.
[[nodiscard]] std::string OpenUsdFileDialog();

// Shows a native "save file" dialog filtered to the supported USD files (.usda by default).
// Returns the chosen path, or an empty string if the dialog was cancelled or is unavailable.
[[nodiscard]] std::string SaveUsdFileDialog();

// True for MaterialX documents (.mtlx, case-insensitive).
[[nodiscard]] bool IsMaterialXFile(const std::string& path);

// Shows a native "open file" dialog filtered to MaterialX (.mtlx) files.
// Returns the selected path, or an empty string if the dialog was cancelled or is unavailable.
[[nodiscard]] std::string OpenMaterialXFileDialog();

}  // namespace wolfi::ui
