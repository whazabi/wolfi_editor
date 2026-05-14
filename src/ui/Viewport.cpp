#include "ui/Viewport.h"

#include "render/Canvas.h"

#if defined(_WIN32)
#  define WIN32_LEAN_AND_MEAN
#  include <Windows.h>
#  include <shobjidl.h>
#endif

#include <string>

namespace {

std::string OpenUsdFileDialog()
{
#if defined(_WIN32)
  std::string result;

  const HRESULT hrInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
  const bool shouldUninitialize = SUCCEEDED(hrInit);

  IFileOpenDialog* pfd = nullptr;
  if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&pfd)))) {
    const COMDLG_FILTERSPEC filters[] = {
        {L"USD Files", L"*.usd;*.usda;*.usdc;*.usdz"},
        {L"All Files", L"*.*"},
    };
    pfd->SetFileTypes(2, filters);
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
#else
  return {};
#endif
}

}  // namespace

namespace wolfi::ui {

Viewport::Viewport()
{
  _header.label = "Viewport";

  _openButton.x = 12.0f;
  _openButton.y = _header.size + 12.0f;
  _openButton.width = 80.0f;
  _openButton.height = 24.0f;
  _openButton.label.text = "Open";

  _openButton.onClick = [this] {
    const std::string path = OpenUsdFileDialog();
    if (!path.empty() && onStageLoaded) {
      pxr::UsdStageRefPtr newStage = pxr::UsdStage::Open(path);
      if (newStage) {
        onStageLoaded(std::move(newStage));
      }
    }
  };
}

void Viewport::Draw()
{
  Panel::Draw();

  if (_canvas == nullptr) {
    return;
  }

  _openButton.Draw(*_canvas);
}

void Viewport::OnCursorPos(double x, double y)
{
  _openButton.OnCursorPos(static_cast<float>(x) - _bounds.x,
                          static_cast<float>(y) - _bounds.y - _header.size);
}

void Viewport::OnMouseButton(int button, int action)
{
  _openButton.OnMouseButton(button, action);
}

}  // namespace wolfi::ui
