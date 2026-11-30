#include "ui/FileDialog.h"

#include <algorithm>
#include <cctype>
#include <filesystem>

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

bool IsSupportedUsdFile(const std::string& path)
{
  std::string extension = std::filesystem::path(path).extension().string();
  std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char c) {
    return static_cast<char>(std::tolower(c));
  });
  return extension == ".usd" || extension == ".usda" || extension == ".usdc";
}

std::string OpenUsdFileDialog()
{
#if defined(_WIN32)
  std::string result;

  const HRESULT hrInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
  const bool shouldUninitialize = SUCCEEDED(hrInit);

  IFileOpenDialog* pfd = nullptr;
  if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&pfd)))) {
    const COMDLG_FILTERSPEC filters[] = {
        {L"USD Files", L"*.usd;*.usda;*.usdc"},
    };
    pfd->SetFileTypes(1, filters);
    pfd->SetDefaultExtension(L"usd");

    if (SUCCEEDED(pfd->Show(nullptr))) {
      IShellItem* psi = nullptr;
      if (SUCCEEDED(pfd->GetResult(&psi))) {
        PWSTR pszPath = nullptr;
        if (SUCCEEDED(psi->GetDisplayName(SIGDN_FILESYSPATH, &pszPath))) {
          const int len = WideCharToMultiByte(CP_UTF8, 0, pszPath, -1, nullptr, 0, nullptr, nullptr);
          if (len > 1) {
            result.resize(static_cast<size_t>(len) - 1);
            WideCharToMultiByte(CP_UTF8, 0, pszPath, -1, result.data(), len, nullptr, nullptr);
          }
          CoTaskMemFree(pszPath);
        }
        psi->Release();
      }
    }
    pfd->Release();
  }

  if (shouldUninitialize) {
    CoUninitialize();
  }
  return result;
#elif defined(__linux__) || defined(__unix__)
  auto tryDialog = [](const char* cmd) -> std::string {
    FILE* pipe = popen(cmd, "r");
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
  };

  std::string path = tryDialog(
      "zenity --file-selection"
      " --title='Open USD File'"
      " --file-filter='USD Files | *.usd *.usda *.usdc'"
      " 2>/dev/null");
  if (!path.empty()) {
    return path;
  }
  return tryDialog(
      "kdialog --getopenfilename ."
      " 'USD Files (*.usd *.usda *.usdc)'"
      " --title 'Open USD File'"
      " 2>/dev/null");
#else
  return {};
#endif
}

}  // namespace wolfi::ui
