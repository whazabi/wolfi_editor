#include "ui/FileDialog.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <initializer_list>
#include <string_view>

#if defined(_WIN32)
#  if !defined(WIN32_LEAN_AND_MEAN)
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <Windows.h>
#  include <shobjidl.h>
#elif defined(__linux__) || defined(__unix__)
#  include <cstdio>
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

// Joins "*.<ext>" patterns for the given extensions (without the dot) with `separator`.
std::string JoinPatterns(std::initializer_list<std::string_view> extensions, std::string_view separator)
{
  std::string patterns;
  for (const std::string_view extension : extensions) {
    if (!patterns.empty()) {
      patterns += separator;
    }
    patterns += "*.";
    patterns += extension;
  }
  return patterns;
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

#if defined(_WIN32)
// Converts a UTF-16 string allocated by the shell to UTF-8 and frees it.
std::string TakeNarrowPath(PWSTR widePath)
{
  std::string result;
  const int len = WideCharToMultiByte(CP_UTF8, 0, widePath, -1, nullptr, 0, nullptr, nullptr);
  if (len > 1) {
    result.resize(static_cast<size_t>(len) - 1);
    WideCharToMultiByte(CP_UTF8, 0, widePath, -1, result.data(), len, nullptr, nullptr);
  }
  CoTaskMemFree(widePath);
  return result;
}

// Configures and shows a file open/save dialog. Returns the chosen path, or an empty string.
std::string ShowFileDialog(IFileDialog* dialog,
                           const std::string& title,
                           const std::string& filterName,
                           std::initializer_list<std::string_view> extensions)
{
  const std::wstring name = Widen(filterName);
  const std::wstring spec = Widen(JoinPatterns(extensions, ";"));
  const std::wstring wideTitle = Widen(title);
  const std::wstring defaultExtension = extensions.size() > 0 ? Widen(std::string(*extensions.begin())) : L"";
  const COMDLG_FILTERSPEC filters[] = {
      {name.c_str(), spec.c_str()},
  };
  dialog->SetFileTypes(1, filters);
  dialog->SetTitle(wideTitle.c_str());
  if (!defaultExtension.empty()) {
    dialog->SetDefaultExtension(defaultExtension.c_str());
  }

  std::string result;
  if (SUCCEEDED(dialog->Show(nullptr))) {
    IShellItem* psi = nullptr;
    if (SUCCEEDED(dialog->GetResult(&psi))) {
      PWSTR pszPath = nullptr;
      if (SUCCEEDED(psi->GetDisplayName(SIGDN_FILESYSPATH, &pszPath))) {
        result = TakeNarrowPath(pszPath);
      }
      psi->Release();
    }
  }
  return result;
}

// Creates the dialog of class `clsid`, shows it and returns the chosen path (empty if cancelled).
template<typename DialogInterface>
std::string RunFileDialog(REFCLSID clsid,
                          const std::string& title,
                          const std::string& filterName,
                          std::initializer_list<std::string_view> extensions)
{
  std::string result;
  const HRESULT hrInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
  const bool shouldUninitialize = SUCCEEDED(hrInit);

  DialogInterface* dialog = nullptr;
  if (SUCCEEDED(CoCreateInstance(clsid, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) {
    result = ShowFileDialog(dialog, title, filterName, extensions);
    dialog->Release();
  }

  if (shouldUninitialize) {
    CoUninitialize();
  }
  return result;
}
#elif defined(__linux__) || defined(__unix__)
// Runs a dialog command and returns its first output line, or an empty string if it failed or was cancelled.
std::string RunDialogCommand(const std::string& cmd)
{
  FILE* pipe = popen(cmd.c_str(), "r");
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
#endif

// Shows a native "open file" dialog that only offers files with the given extensions (without the dot).
// Returns the selected path, or an empty string if the dialog was cancelled or is unavailable.
std::string OpenFileDialog(const std::string& title,
                           const std::string& filterName,
                           std::initializer_list<std::string_view> extensions)
{
#if defined(_WIN32)
  return RunFileDialog<IFileOpenDialog>(CLSID_FileOpenDialog, title, filterName, extensions);
#elif defined(__linux__) || defined(__unix__)
  // Title and filter come from this file only (no user input), so plain single quoting is enough.
  const std::string patterns = JoinPatterns(extensions, " ");
  std::string path = RunDialogCommand(
      "zenity --file-selection"
      " --title='" +
      title +
      "'"
      " --file-filter='" +
      filterName + " | " + patterns +
      "'"
      " 2>/dev/null");
  if (!path.empty()) {
    return path;
  }
  return RunDialogCommand(
      "kdialog --getopenfilename ."
      " '" +
      filterName + " (" + patterns +
      ")'"
      " --title '" +
      title +
      "'"
      " 2>/dev/null");
#else
  (void)title;
  (void)filterName;
  (void)extensions;
  return {};
#endif
}

// Shows a native "save file" dialog offering the given extensions (without the dot); the first one is the
// default. Returns the chosen path, or an empty string if the dialog was cancelled or is unavailable.
std::string SaveFileDialog(const std::string& title,
                           const std::string& filterName,
                           std::initializer_list<std::string_view> extensions)
{
#if defined(_WIN32)
  // IFileSaveDialog asks before overwriting an existing file by default.
  return RunFileDialog<IFileSaveDialog>(CLSID_FileSaveDialog, title, filterName, extensions);
#elif defined(__linux__) || defined(__unix__)
  // Title and filter come from this file only (no user input), so plain single quoting is enough.
  const std::string patterns = JoinPatterns(extensions, " ");
  std::string path = RunDialogCommand(
      "zenity --file-selection --save --confirm-overwrite"
      " --title='" +
      title +
      "'"
      " --file-filter='" +
      filterName + " | " + patterns +
      "'"
      " 2>/dev/null");
  if (!path.empty()) {
    return path;
  }
  return RunDialogCommand(
      "kdialog --getsavefilename ."
      " '" +
      filterName + " (" + patterns +
      ")'"
      " --title '" +
      title +
      "'"
      " 2>/dev/null");
#else
  (void)title;
  (void)filterName;
  (void)extensions;
  return {};
#endif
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

}  // namespace wolfi::ui
