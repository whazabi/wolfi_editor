#include "ui/Viewport.h"

#include "render/Canvas.h"
#include "render/hydra/HydraEngine.h"

#if defined(_WIN32)
#  define WIN32_LEAN_AND_MEAN
#  include <Windows.h>
#  include <shobjidl.h>
#elif defined(__linux__) || defined(__unix__)
#  include <cstdio>
#endif

#include <algorithm>
#include <memory>
#include <string>
#include <utility>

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
      " --file-filter='USD Files | *.usd *.usda *.usdc *.usdz'"
      " --file-filter='All Files | *'"
      " 2>/dev/null");
  if (!path.empty()) {
    return path;
  }
  return tryDialog(
      "kdialog --getopenfilename ."
      " 'USD Files (*.usd *.usda *.usdc *.usdz)'"
      " --title 'Open USD File'"
      " 2>/dev/null");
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

  _rendererButton.width = 144.0f;
  _rendererButton.height = 22.0f;
  _rendererButton.label.text = "Renderer";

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

Viewport::~Viewport() = default;

void Viewport::SetStage(pxr::UsdStageRefPtr stage)
{
  _stage = std::move(stage);
  _EnsureEngine();
}

void Viewport::ReleaseCanvas()
{
  _hydraEngine.reset();
  Panel::ReleaseCanvas();
}

void Viewport::OnCanvasReady(render::VulkanContext&)
{
  _EnsureEngine();
}

void Viewport::Draw()
{
  Panel::Draw();

  if (_canvas == nullptr) {
    return;
  }

  _LayoutControls();
  _openButton.Draw(*_canvas);
  _rendererButton.Draw(*_canvas);
}

void Viewport::OnCursorPos(double x, double y)
{
  const float canvasScale = _GetCanvasContentScale();
  const float localX = (static_cast<float>(x) - static_cast<float>(_bounds.x)) / canvasScale;
  const float localY = (static_cast<float>(y) - static_cast<float>(_bounds.y)) / canvasScale;
  _LayoutControls();
  _openButton.OnCursorPos(localX, localY);
  _rendererButton.OnCursorPos(localX, localY);
}

void Viewport::OnMouseButton(int button, int action)
{
  const bool rendererWasOpen = _rendererButton.IsOpen();
  _rendererButton.OnMouseButton(button, action);
  if (!rendererWasOpen) {
    _openButton.OnMouseButton(button, action);
  }
}

void Viewport::_EnsureEngine()
{
  if (_hydraEngine != nullptr) {
    return;
  }

  _hydraEngine = std::make_unique<hydra::WolfiHydraEngine>(pxr::TfToken());
  _PopulateRendererButton();
}

void Viewport::_RefreshRendererButtonLabel()
{
  if (_hydraEngine == nullptr) {
    _rendererButton.label.text = "Renderer";
    return;
  }

  const pxr::TfToken currentRenderer = _hydraEngine->GetCurrentRendererId();
  std::string displayName = hydra::WolfiHydraEngine::GetRendererDisplayName(currentRenderer);
  if (displayName.empty()) {
    displayName = currentRenderer.IsEmpty() ? "Renderer" : currentRenderer.GetString();
  }
  _rendererButton.label.text = std::move(displayName);
}

void Viewport::_PopulateRendererButton()
{
  _rendererPluginIds.clear();
  _rendererButton.options.clear();

  const pxr::TfTokenVector plugins = hydra::WolfiHydraEngine::GetRendererPlugins();
  _rendererPluginIds.reserve(plugins.size());
  _rendererButton.options.reserve(plugins.size());

  for (const pxr::TfToken& plugin : plugins) {
    std::string displayName = hydra::WolfiHydraEngine::GetRendererDisplayName(plugin);
    if (displayName.empty()) {
      displayName = plugin.GetString();
    }

    _rendererPluginIds.push_back(plugin.GetString());
    _rendererButton.options.push_back(std::move(displayName));
  }

  _rendererButton.onSelect = [this](int index) {
    if (_hydraEngine == nullptr || index < 0 || index >= static_cast<int>(_rendererPluginIds.size())) {
      return;
    }

    if (_hydraEngine->SetRendererPlugin(pxr::TfToken(_rendererPluginIds[static_cast<size_t>(index)]))) {
      _RefreshRendererButtonLabel();
    }
  };

  _RefreshRendererButtonLabel();
}

void Viewport::_LayoutControls()
{
  const float width = _canvas != nullptr ? static_cast<float>(_canvas->GetWidth()) : static_cast<float>(_bounds.width);
  _rendererButton.x = std::max(12.0f, width - _rendererButton.width - 12.0f);
  _rendererButton.y = 3.0f;
}

float Viewport::_GetCanvasContentScale() const
{
  if (_canvas == nullptr) {
    return 1.0f;
  }

  return std::max(_canvas->GetContentScale(), 1.0f);
}

}  // namespace wolfi::ui
