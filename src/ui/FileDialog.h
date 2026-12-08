#pragma once

#include <functional>
#include <memory>
#include <string>

namespace wolfi::ui {

// Native file dialogs (zenity/kdialog on Linux, IFileDialog on Windows).
//
// The dialogs are asynchronous: a request shows the dialog on a worker thread and returns at once, so the
// editor keeps drawing while it is open. When the user chooses a path, PollFileDialogs() passes it to the
// request's callback on the main thread. A cancelled dialog calls nothing.
//
// Only one dialog is open at a time; a request made while one is open is ignored with a warning.
// Every request names a FileDialogOwner: when the owner is destroyed before the dialog finishes, its callback
// is dropped, so callbacks may capture the owner's `this`.

// Make one a member of each object that requests dialogs.
class FileDialogOwner {
 public:
  FileDialogOwner() = default;
  FileDialogOwner(const FileDialogOwner&) = delete;
  FileDialogOwner& operator=(const FileDialogOwner&) = delete;

  [[nodiscard]] std::weak_ptr<const void> Token() const
  {
    return _alive;
  }

 private:
  std::shared_ptr<const void> _alive = std::make_shared<char>();
};

// Receives the chosen path (UTF-8, never empty).
using FileDialogCallback = std::function<void(const std::string& path)>;

// True while a native dialog is open.
[[nodiscard]] bool IsFileDialogOpen();
// Call once per frame on the main thread: runs the callback of a dialog that finished.
void PollFileDialogs();
// Call at shutdown: closes a dialog that is still open (where the platform allows it) and drops its callback.
void CancelFileDialogs();

// True for the USD formats the editor currently supports: .usd, .usda and .usdc (case-insensitive).
[[nodiscard]] bool IsSupportedUsdFile(const std::string& path);

// "Open file" dialog filtered to the supported USD files.
void OpenUsdFileDialog(const FileDialogOwner& owner, FileDialogCallback onChosen);

// "Save file" dialog filtered to the supported USD files (.usda by default).
void SaveUsdFileDialog(const FileDialogOwner& owner, FileDialogCallback onChosen);

// True for MaterialX documents (.mtlx, case-insensitive).
[[nodiscard]] bool IsMaterialXFile(const std::string& path);

// "Open file" dialog filtered to MaterialX (.mtlx) files.
void OpenMaterialXFileDialog(const FileDialogOwner& owner, FileDialogCallback onChosen);

// "Open file" dialog for Python scripts (.py), starting in initialDirectory if given.
void OpenPythonFileDialog(const FileDialogOwner& owner,
                          const std::string& initialDirectory,
                          FileDialogCallback onChosen);

// "Save file" dialog for Python scripts. initialPath proposes a directory and file name. Asks before
// overwriting. Adds ".py" when the chosen name has no extension.
void SavePythonFileDialog(const FileDialogOwner& owner, const std::string& initialPath, FileDialogCallback onChosen);

// Native folder picker.
void SelectDirectoryDialog(const FileDialogOwner& owner,
                           const std::string& title,
                           const std::string& initialDirectory,
                           FileDialogCallback onChosen);

// Opens a file or folder (UTF-8 path) with the application the operating system associates with it.
// Returns false when nothing could be started. Does not wait for the application.
bool OpenWithSystem(const std::string& path);

}  // namespace wolfi::ui
