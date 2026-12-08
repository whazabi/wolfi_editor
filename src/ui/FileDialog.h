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

// Native "open file" dialog for Python scripts (.py), starting in initialDirectory if given.
[[nodiscard]] std::string OpenPythonFileDialog(const std::string& initialDirectory = {});

// Native "save file" dialog for Python scripts. initialPath proposes a directory and file name. Asks before
// overwriting. Adds ".py" when the chosen name has no extension. Empty when cancelled.
[[nodiscard]] std::string SavePythonFileDialog(const std::string& initialPath = {});

// Native folder picker. Empty when cancelled.
[[nodiscard]] std::string SelectDirectoryDialog(const std::string& title, const std::string& initialDirectory = {});

// Opens a file or folder (UTF-8 path) with the application the operating system associates with it.
// Returns false when nothing could be started.
bool OpenWithSystem(const std::string& path);

}  // namespace wolfi::ui
