#include "ui/FileDialog.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <initializer_list>
#include <string_view>
#include <system_error>
#include <vector>

#if defined(_WIN32)
#  if !defined(WIN32_LEAN_AND_MEAN)
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <Windows.h>
#  include <shellapi.h>
#  include <shobjidl.h>
#elif defined(__linux__) || defined(__unix__)
#  include <cstdio>
#  include <cstdlib>
#endif

namespace wolfi::ui {
namespace {

std::string LowercaseExtension(const std::string& path)
{
  std::string extension = std::filesystem::path(path).extension().string();
  std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char c) {
    return static_cast<char>(std::tolower(c));
  });
  return extension;
}

#if defined(_WIN32)
std::wstring Widen(const std::string& text)
{
  const int len = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, nullptr, 0);
  if (len <= 1) {
    return {};
  }
  std::wstring result(static_cast<size_t>(len) - 1, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, result.data(), len);
  return result;
}
#endif

enum class DialogKind { Open, Save, Folder };

struct DialogRequest {
  DialogKind kind = DialogKind::Open;
  std::string title;
  std::string filterName;
  std::vector<std::string> extensions;  // without the dot
  // Directory to start in; for Save also the proposed file name (a file path).
  std::string initialPath;
};

#if defined(_WIN32)
std::string Narrow(PCWSTR text)
{
  const int len = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
  if (len <= 1) {
    return {};
  }
  std::string result(static_cast<size_t>(len) - 1, '\0');
  WideCharToMultiByte(CP_UTF8, 0, text, -1, result.data(), len, nullptr, nullptr);
  return result;
}

std::string RunDialog(const DialogRequest& request)
{
  std::string result;

  const HRESULT hrInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
  const bool shouldUninitialize = SUCCEEDED(hrInit);

  IFileDialog* dialog = nullptr;
  const HRESULT created =
      request.kind == DialogKind::Save ?
          CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)) :
          CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog));
  if (SUCCEEDED(created)) {
    const std::wstring name = Widen(request.filterName);
    std::string joined;
    for (const std::string& extension : request.extensions) {
      joined += (joined.empty() ? "*." : ";*.") + extension;
    }
    const std::wstring spec = Widen(joined);
    const std::wstring wideTitle = Widen(request.title);

    if (request.kind == DialogKind::Folder) {
      FILEOPENDIALOGOPTIONS options = 0;
      dialog->GetOptions(&options);
      dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
    }
    else if (!request.extensions.empty()) {
      const COMDLG_FILTERSPEC filters[] = {{name.c_str(), spec.c_str()}};
      dialog->SetFileTypes(1, filters);
      dialog->SetDefaultExtension(Widen(request.extensions.front()).c_str());
    }
    dialog->SetTitle(wideTitle.c_str());

    if (!request.initialPath.empty()) {
      const std::filesystem::path initial(std::u8string(request.initialPath.begin(), request.initialPath.end()));
      std::error_code error;
      const std::filesystem::path folder = std::filesystem::is_directory(initial, error) ? initial :
                                                                                           initial.parent_path();
      if (request.kind == DialogKind::Save && !std::filesystem::is_directory(initial, error)) {
        dialog->SetFileName(initial.filename().wstring().c_str());
      }
      IShellItem* folderItem = nullptr;
      if (!folder.empty() &&
          SUCCEEDED(SHCreateItemFromParsingName(folder.wstring().c_str(), nullptr, IID_PPV_ARGS(&folderItem))))
      {
        dialog->SetFolder(folderItem);
        folderItem->Release();
      }
    }

    if (SUCCEEDED(dialog->Show(nullptr))) {
      IShellItem* item = nullptr;
      if (SUCCEEDED(dialog->GetResult(&item))) {
        PWSTR path = nullptr;
        if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
          result = Narrow(path);
          CoTaskMemFree(path);
        }
        item->Release();
      }
    }
    dialog->Release();
  }

  if (shouldUninitialize) {
    CoUninitialize();
  }
  return result;
}
}
#elif defined(__linux__) || defined(__unix__)
// Single-quotes `text` for /bin/sh.
std::string ShellQuote(std::string_view text)
{
  std::string quoted = "'";
  for (const char c : text) {
    if (c == '\'') {
      quoted += "'\\''";
    }
    else {
      quoted += c;
    }
  }
  quoted += "'";
  return quoted;
}

std::string RunCommand(const std::string& command)
{
  FILE* pipe = popen(command.c_str(), "r");
  if (!pipe) {
    return {};
  }
  std::string result;
  char buf[4096];
  while (fgets(buf, sizeof(buf), pipe) != nullptr) {
    result += buf;
  }
  if (pclose(pipe) != 0) {
    return {};
  }
  if (!result.empty() && result.back() == '\n') {
    result.pop_back();
  }
  return result;
}

std::string RunDialog(const DialogRequest& request)
{
  std::string patterns;
  for (const std::string& extension : request.extensions) {
    patterns += (patterns.empty() ? "*." : " *.") + extension;
  }

  // zenity selects a directory (and the file name, when saving) from --filename; a directory needs the
  // trailing slash.
  std::string zenityInitial = request.initialPath;
  std::error_code error;
  if (!zenityInitial.empty() && std::filesystem::is_directory(zenityInitial, error) && zenityInitial.back() != '/') {
    zenityInitial += '/';
  }

  std::string zenity = "zenity --file-selection --title=" + ShellQuote(request.title);
  switch (request.kind) {
    case DialogKind::Open:
      break;
    case DialogKind::Save:
      zenity += " --save --confirm-overwrite";
      break;
    case DialogKind::Folder:
      zenity += " --directory";
      break;
  }
  if (!zenityInitial.empty()) {
    zenity += " --filename=" + ShellQuote(zenityInitial);
  }
  if (request.kind != DialogKind::Folder && !patterns.empty()) {
    zenity += " --file-filter=" + ShellQuote(request.filterName + " | " + patterns);
  }
  zenity += " 2>/dev/null";
  if (std::string path = RunCommand(zenity); !path.empty()) {
    return path;
  }

  const std::string start = request.initialPath.empty() ? std::string(".") : request.initialPath;
  std::string kdialog = "kdialog";
  switch (request.kind) {
    case DialogKind::Open:
      kdialog += " --getopenfilename " + ShellQuote(start) + " " +
                 ShellQuote(request.filterName + " (" + patterns + ")");
      break;
    case DialogKind::Save:
      kdialog += " --getsavefilename " + ShellQuote(start) + " " +
                 ShellQuote(request.filterName + " (" + patterns + ")");
      break;
    case DialogKind::Folder:
      kdialog += " --getexistingdirectory " + ShellQuote(start);
      break;
  }
  kdialog += " --title " + ShellQuote(request.title) + " 2>/dev/null";
  return RunCommand(kdialog);
}
#else
std::string RunDialog(const DialogRequest&)
{
  return {};
}
#endif

// Shows a native "open file" dialog that only offers files with the given extensions (without the dot).
// Returns the selected path, or an empty string if the dialog was cancelled or is unavailable.
std::string OpenFileDialog(const std::string& title,
                           const std::string& filterName,
                           std::initializer_list<std::string_view> extensions)
{
  DialogRequest request;
  request.kind = DialogKind::Open;
  request.title = title;
  request.filterName = filterName;
  for (const std::string_view extension : extensions) {
    request.extensions.emplace_back(extension);
  }
  return RunDialog(request);
}

// Shows a native "save file" dialog offering the given extensions (without the dot); the first one is the
// default. Returns the chosen path, or an empty string if the dialog was cancelled or is unavailable.
std::string SaveFileDialog(const std::string& title,
                           const std::string& filterName,
                           std::initializer_list<std::string_view> extensions)
{
  DialogRequest request;
  request.kind = DialogKind::Save;
  request.title = title;
  request.filterName = filterName;
  for (const std::string_view extension : extensions) {
    request.extensions.emplace_back(extension);
  }
  return RunDialog(request);
}

}  // namespace

bool IsSupportedUsdFile(const std::string& path)
{
  const std::string extension = LowercaseExtension(path);
  return extension == ".usd" || extension == ".usda" || extension == ".usdc";
}

std::string OpenUsdFileDialog()
{
  return OpenFileDialog("Open USD File", "USD Files", {"usd", "usda", "usdc"});
}

std::string SaveUsdFileDialog()
{
  return SaveFileDialog("Save USD File", "USD Files", {"usda", "usdc", "usd"});
}

bool IsMaterialXFile(const std::string& path)
{
  return LowercaseExtension(path) == ".mtlx";
}

std::string OpenMaterialXFileDialog()
{
  return OpenFileDialog("Import MaterialX File", "MaterialX Files", {"mtlx"});
}

std::string OpenPythonFileDialog(const std::string& initialDirectory)
{
  DialogRequest request;
  request.kind = DialogKind::Open;
  request.title = "Open Python Script";
  request.filterName = "Python Scripts";
  request.extensions = {"py"};
  request.initialPath = initialDirectory;
  return RunDialog(request);
}

std::string SavePythonFileDialog(const std::string& initialPath)
{
  DialogRequest request;
  request.kind = DialogKind::Save;
  request.title = "Save Python Script";
  request.filterName = "Python Scripts";
  request.extensions = {"py"};
  request.initialPath = initialPath;
  std::string path = RunDialog(request);
  if (!path.empty() && std::filesystem::path(path).extension().empty()) {
    path += ".py";
  }
  return path;
}

std::string SelectDirectoryDialog(const std::string& title, const std::string& initialDirectory)
{
  DialogRequest request;
  request.kind = DialogKind::Folder;
  request.title = title;
  request.initialPath = initialDirectory;
  return RunDialog(request);
}

bool OpenWithSystem(const std::string& path)
{
#if defined(_WIN32)
  const std::wstring widePath = Widen(path);
  const auto result = reinterpret_cast<INT_PTR>(
      ShellExecuteW(nullptr, L"open", widePath.c_str(), nullptr, nullptr, SW_SHOWNORMAL));
  return result > 32;
#elif defined(__linux__) || defined(__unix__)
  // Detached, so the editor does not wait for the application to exit.
  const std::string command = "xdg-open " + ShellQuote(path) + " >/dev/null 2>&1 &";
  return std::system(command.c_str()) == 0;
#else
  (void)path;
  return false;
#endif
}

}  // namespace wolfi::ui
