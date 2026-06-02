#include "ui/Viewport.h"
#include "logging/Logger.h"
#include "render/VulkanDevice.h"
#include "render/hydra/HydraEngine.h"
#include "render/hydra/renderParams.h"

#include <pxr/imaging/hd/tokens.h>
#include <pxr/imaging/hgi/texture.h>
#include <pxr/imaging/hgiVulkan/device.h>
#include <pxr/imaging/hgiVulkan/texture.h>

#if defined(_WIN32)
#  if !defined(WIN32_LEAN_AND_MEAN)
#    define WIN32_LEAN_AND_MEAN
#  endif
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
  wolfi::logging::Logger::Log("Setting stage in viewport");
  _stage = std::move(stage);
}

void Viewport::ReleaseRenderResources(render::VulkanDevice& device)
{
  if (_hydraDescriptorSet != VK_NULL_HANDLE) {
    device.FreeDescriptorSet(_hydraDescriptorSet);
    _hydraDescriptorSet = VK_NULL_HANDLE;
  }
  _hydraImage = VK_NULL_HANDLE;
  _hydraImageLayout = VK_IMAGE_LAYOUT_UNDEFINED;
  _hydraImageView = VK_NULL_HANDLE;
  _hydraEngine.reset();
  Panel::ReleaseRenderResources(device);
}

void Viewport::OnRenderResourcesReady(render::VulkanDevice& device)
{
  wolfi::logging::Logger::Log("Viewport render resources are ready");
  _EnsureEngine(&device);
  if (_hydraEngine != nullptr) {
    _hydraEngine->SetRenderBufferSize(pxr::GfVec2i(static_cast<int>(std::max(_bounds.extent.width, 1u)),
                                                   static_cast<int>(std::max(_bounds.extent.height, 1u))));
  }
}

void Viewport::RenderContent(render::VulkanDevice& device)
{
  _EnsureEngine(&device);
  if (_hydraEngine == nullptr || _stage == nullptr || device.GetHgi() == nullptr) {
    return;
  }

  const uint32_t width = std::max(_bounds.extent.width, 1u);
  const uint32_t height = std::max(_bounds.extent.height, 1u);

  _hydraEngine->SetRenderBufferSize(pxr::GfVec2i(static_cast<int>(width), static_cast<int>(height)));
  _hydraEngine->SetCameraState(pxr::GfMatrix4d(1.0), pxr::GfMatrix4d(1.0));

  hydra::WolfiHydraRenderParams params;
  params.clearColor = pxr::GfVec4f(0.08f, 0.09f, 0.12f, 1.0f);
  _hydraEngine->Render(_stage->GetPseudoRoot(), params);
  device.GetHgiVulkan()->GetPrimaryDevice()->WaitForIdle();

  pxr::HgiTextureHandle texture = _hydraEngine->GetAovTexture(pxr::HdAovTokens->color);
  if (!texture) {
    return;
  }

  const auto* vulkanTexture = dynamic_cast<const pxr::HgiVulkanTexture*>(texture.Get());
  if (vulkanTexture == nullptr) {
    return;
  }

  _hydraImage = vulkanTexture->GetImage();
  _hydraImageLayout = vulkanTexture->GetImageLayout();
  _hydraImageView = vulkanTexture->GetImageView();

  if (_hydraDescriptorSet == VK_NULL_HANDLE) {
    _hydraDescriptorSet = device.AllocateSampledImageDescriptorSet();
  }
  device.UpdateSampledImageDescriptor(_hydraDescriptorSet, _hydraImageView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
  device.RecordImageBarrier(_hydraImage, _hydraImageLayout, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
  _hydraImageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
}

void Viewport::RecordRenderCommands(render::VulkanDevice& device)
{
  if (_hydraDescriptorSet != VK_NULL_HANDLE && _hydraImage != VK_NULL_HANDLE) {
    device.RecordBlitImage(GetCommandBuffer(),
                           _hydraDescriptorSet,
                           static_cast<float>(std::max(_bounds.extent.width, 1u)),
                           static_cast<float>(std::max(_bounds.extent.height, 1u)));
  }

  Panel::RecordRenderCommands(device);
}

void Viewport::Draw()
{
  Panel::Draw();

  _LayoutControls();
  _openButton.Draw(*this);
  _rendererButton.Draw(*this);
}

void Viewport::OnCursorPos(double x, double y)
{
  const float scale = std::max(GetContentScale(), 1.0f);
  const float localX = (static_cast<float>(x) - static_cast<float>(_bounds.offset.x)) / scale;
  const float localY = (static_cast<float>(y) - static_cast<float>(_bounds.offset.y)) / scale;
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

void Viewport::_EnsureEngine(render::VulkanDevice* device)
{
  if (_hydraEngine != nullptr) {
    return;
  }
  if (device == nullptr || device->GetHgi() == nullptr) {
    return;
  }

  wolfi::logging::Logger::Log("Creating Hydra engine");
  _hydraEngine = std::make_unique<hydra::WolfiHydraEngine>(
      pxr::TfToken(), device->GetHgi());
  wolfi::logging::Logger::Log("Populating renderer plugin list");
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
  const float width = GetContentWidth();
  _rendererButton.x = std::max(12.0f, width - _rendererButton.width - 12.0f);
  _rendererButton.y = 3.0f;
}

}  // namespace wolfi::ui
