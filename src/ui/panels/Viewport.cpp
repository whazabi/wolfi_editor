#include "ui/panels/Viewport.h"
#include "logging/Logger.h"
#include "render/VulkanDevice.h"
#include "render/hydra/HydraEngine.h"
#include "render/hydra/renderParams.h"

#include <pxr/imaging/hd/tokens.h>
#include <pxr/imaging/hgi/texture.h>
#include <pxr/imaging/hgiVulkan/device.h>
#include <pxr/imaging/hgiVulkan/texture.h>

#include <pxr/base/gf/frustum.h>
#include <pxr/base/gf/rect2i.h>
#include <pxr/imaging/cameraUtil/conformWindow.h>
#include <pxr/imaging/cameraUtil/framing.h>
#include <pxr/usd/usd/primRange.h>
#include <pxr/usd/usdGeom/bboxCache.h>
#include <pxr/usd/usdGeom/metrics.h>
#include <pxr/usd/usdGeom/tokens.h>
#include <pxr/usd/usdLux/lightAPI.h>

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
  _ClearHydraOutput(_device);
  _hydraEngine.reset();
}

void Viewport::ReleaseRenderResources(render::VulkanDevice& device)
{
  _ClearHydraOutput(&device);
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
  static int frameCount = 0;
  if (frameCount < 3) {
    wolfi::logging::Logger::Log("RenderContent frame " + std::to_string(frameCount));
  }
  ++frameCount;

  _EnsureEngine(&device);
  if (_hydraEngine == nullptr || _stage == nullptr || device.GetHgi() == nullptr) {
    if (_hydraEngine == nullptr) {
      wolfi::logging::Logger::Log("RenderContent: hydra engine is null");
    }
    if (_stage == nullptr) {
      wolfi::logging::Logger::Log("RenderContent: stage is null");
    }
    return;
  }

  const uint32_t width = std::max(_bounds.extent.width, 1u);
  const uint32_t height = std::max(_bounds.extent.height, 1u);

  _hydraEngine->SetRenderBufferSize(pxr::GfVec2i(static_cast<int>(width), static_cast<int>(height)));

  if (!_aovInitialized) {
    _hydraEngine->SetRendererAov(pxr::HdAovTokens->color);
    _aovInitialized = true;
    wolfi::logging::Logger::Log("AOV color initialized (" + std::to_string(width) + "x" + std::to_string(height) + ")");
  }

  // Set up framing to cover the full render buffer.
  const pxr::GfRect2i dataWindow(pxr::GfVec2i(0, 0), pxr::GfVec2i(static_cast<int>(width), static_cast<int>(height)));
  _hydraEngine->SetFraming(pxr::CameraUtilFraming(dataWindow));
  _hydraEngine->SetWindowPolicy(pxr::CameraUtilConformWindowPolicy::CameraUtilMatchVertically);

  // Compute scene bounding box to frame the camera.
  const pxr::TfTokenVector purposes = {pxr::UsdGeomTokens->default_, pxr::UsdGeomTokens->render};
  pxr::UsdGeomBBoxCache bboxCache(pxr::UsdTimeCode::Default(), purposes, true);
  const pxr::GfBBox3d sceneBBox = bboxCache.ComputeWorldBound(_stage->GetPseudoRoot());
  const pxr::GfRange3d range = sceneBBox.ComputeAlignedRange();

  pxr::GfVec3d center = range.IsEmpty() ? pxr::GfVec3d(0.0) : range.GetMidpoint();
  double sceneSize = range.IsEmpty() ? 10.0 : range.GetSize().GetLength();
  if (sceneSize < 1e-6) {
    sceneSize = 10.0;
  }

  // Position camera to look at center from a reasonable distance.
  const double distance = sceneSize * 1.5;
  const pxr::GfVec3d eye = center + pxr::GfVec3d(distance * 0.5, distance * 0.3, distance * 0.5);
  const pxr::GfVec3d up(0.0, 1.0, 0.0);

  pxr::GfMatrix4d viewMatrix;
  viewMatrix.SetLookAt(eye, center, up);

  const double aspect = static_cast<double>(width) / static_cast<double>(height);
  const double nearPlane = distance * 0.01;
  const double farPlane = distance * 10.0;
  pxr::GfFrustum frustum;
  frustum.SetPerspective(45.0, aspect, nearPlane, farPlane);
  const pxr::GfMatrix4d projMatrix = frustum.ComputeProjectionMatrix();

  _hydraEngine->SetCameraState(viewMatrix, projMatrix);
  if (_StageHasSceneLights()) {
    _ClearFallbackLighting();
  }
  else {
    _ApplyFallbackLighting();
  }

  hydra::WolfiHydraRenderParams params;
  params.clearColor = pxr::GfVec4f(0.08f, 0.09f, 0.12f, 1.0f);
  wolfi::logging::Logger::Log("RenderContent: calling Render()");
  device.GetHgi()->StartFrame();
  _hydraEngine->Render(_stage->GetPseudoRoot(), params);
  device.GetHgi()->EndFrame();
  wolfi::logging::Logger::Log("RenderContent: Render() returned");

  pxr::HgiTextureHandle texture = _hydraEngine->GetAovTexture(pxr::HdAovTokens->color);
  if (!texture) {
    wolfi::logging::Logger::Log("RenderContent: GetAovTexture returned null");
    return;
  }

  const auto* vulkanTexture = dynamic_cast<const pxr::HgiVulkanTexture*>(texture.Get());
  if (vulkanTexture == nullptr) {
    wolfi::logging::Logger::Log("RenderContent: vulkanTexture cast failed");
    return;
  }

  _hydraImage = vulkanTexture->GetImage();
  _hydraImageLayout = vulkanTexture->GetImageLayout();
  _hydraImageView = vulkanTexture->GetImageView();

  wolfi::logging::Logger::Log("RenderContent: got hydra image, layout=" +
                              std::to_string(static_cast<int>(_hydraImageLayout)) +
                              " view=" + std::to_string(reinterpret_cast<uintptr_t>(_hydraImageView)));

  if (_hydraDescriptorSet == VK_NULL_HANDLE) {
    _hydraDescriptorSet = device.AllocateSampledImageDescriptorSet();
  }
  device.UpdateSampledImageDescriptor(_hydraDescriptorSet, _hydraImageView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

void Viewport::RecordRenderCommands(render::VulkanDevice& device)
{
  if (_hydraDescriptorSet != VK_NULL_HANDLE && _hydraImage != VK_NULL_HANDLE) {
    device.RecordImageBarrier(
        GetCommandBuffer(), _hydraImage, _hydraImageLayout, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    _hydraImageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    device.RecordBlitImage(GetCommandBuffer(),
                           _hydraDescriptorSet,
                           static_cast<float>(std::max(_bounds.extent.width, 1u)),
                           static_cast<float>(std::max(_bounds.extent.height, 1u)));
  }

  Panel::RecordRenderCommands(device);
}

void Viewport::Draw()
{
  const float width = GetContentWidth();
  const float height = GetContentHeight();
  const float border = 2.0f;

  if (_hydraImage == VK_NULL_HANDLE) {
    Panel::Draw(0.0f, 0.0f, width, height, render::Color{0.11f, 0.12f, 0.15f, 1.0f});
  }
  Panel::Draw(0.0f, 0.0f, width, border, render::Color{0.28f, 0.33f, 0.42f, 1.0f});
  Panel::Draw(0.0f, 0.0f, border, height, render::Color{0.28f, 0.33f, 0.42f, 1.0f});

  if (!_header.label.empty()) {
    Panel::Draw(0.0f, 0.0f, width, _header.size, render::Color{0.15f, 0.18f, 0.23f, 1.0f});
    DrawText(_header.label.c_str(), 12.0f, 6.0f, 18.0f, render::Color{0.95f, 0.97f, 0.98f, 1.0f});
  }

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

bool Viewport::_StageHasSceneLights() const
{
  if (_stage == nullptr) {
    return false;
  }

  for (const pxr::UsdPrim& prim : _stage->Traverse()) {
    if (prim.HasAPI<pxr::UsdLuxLightAPI>()) {
      return true;
    }
  }
  return false;
}

void Viewport::_ApplyFallbackLighting()
{
  if (_hydraEngine == nullptr || _fallbackLightingActive) {
    return;
  }

  pxr::GlfSimpleLight light(pxr::GfVec4f(0.0f, 0.0f, 1.0f, 0.0f));
  light.SetAmbient(pxr::GfVec4f(0.08f, 0.08f, 0.08f, 1.0f));
  light.SetDiffuse(pxr::GfVec4f(0.85f, 0.85f, 0.82f, 1.0f));
  light.SetSpecular(pxr::GfVec4f(0.15f, 0.15f, 0.15f, 1.0f));
  light.SetIsCameraSpaceLight(true);

  pxr::GlfSimpleMaterial material;
  material.SetAmbient(pxr::GfVec4f(0.2f, 0.2f, 0.2f, 1.0f));
  material.SetDiffuse(pxr::GfVec4f(0.8f, 0.8f, 0.8f, 1.0f));
  material.SetSpecular(pxr::GfVec4f(0.1f, 0.1f, 0.1f, 1.0f));
  material.SetShininess(16.0);

  _hydraEngine->SetLightingState({light}, material, pxr::GfVec4f(0.04f, 0.04f, 0.04f, 1.0f));
  _fallbackLightingActive = true;
}

void Viewport::_ClearFallbackLighting()
{
  if (_hydraEngine == nullptr || !_fallbackLightingActive) {
    return;
  }

  _hydraEngine->SetLightingState(pxr::GlfSimpleLightVector(), pxr::GlfSimpleMaterial(), pxr::GfVec4f(0.0f));
  _fallbackLightingActive = false;
}

void Viewport::_ClearHydraOutput(render::VulkanDevice* device)
{
  _ClearFallbackLighting();
  if (device != nullptr && _hydraDescriptorSet != VK_NULL_HANDLE) {
    device->FreeDescriptorSet(_hydraDescriptorSet);
  }
  _hydraDescriptorSet = VK_NULL_HANDLE;
  _hydraImage = VK_NULL_HANDLE;
  _hydraImageLayout = VK_IMAGE_LAYOUT_UNDEFINED;
  _hydraImageView = VK_NULL_HANDLE;
  _aovInitialized = false;
  _fallbackLightingActive = false;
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
  const pxr::TfToken stormRendererPlugin("HdStormRendererPlugin");
  const pxr::TfTokenVector plugins = hydra::WolfiHydraEngine::GetRendererPlugins();
  const bool stormAvailable = std::find(plugins.begin(), plugins.end(), stormRendererPlugin) != plugins.end();
  if (!stormAvailable) {
    wolfi::logging::Logger::Log("Storm renderer not found. Check PXR_PLUGINPATH_NAME.");
  }

  _hydraEngine = std::make_unique<hydra::WolfiHydraEngine>(stormAvailable ? stormRendererPlugin : pxr::TfToken(),
                                                           device->GetHgi());
  _hydraEngine->SetEnablePresentation(false);
  wolfi::logging::Logger::Log("Populating renderer plugin list");
  _PopulateRendererButton();
  if (_hydraEngine != nullptr) {
    wolfi::logging::Logger::Log("Active Hydra renderer: " + _hydraEngine->GetCurrentRendererId().GetString());
  }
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
      _ClearHydraOutput(_device);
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
