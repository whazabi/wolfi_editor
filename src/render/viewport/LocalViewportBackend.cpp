#include "render/viewport/LocalViewportBackend.h"

#include "logging/Logger.h"
#include "render/VulkanDevice.h"
#include "render/hydra/HydraEngine.h"
#include "render/hydra/renderParams.h"
#include "render/viewport/ViewportBackendRegistry.h"

#include <pxr/base/gf/rect2i.h>
#include <pxr/base/gf/vec2i.h>
#include <pxr/base/tf/errorMark.h>
#include <pxr/imaging/cameraUtil/conformWindow.h>
#include <pxr/imaging/cameraUtil/framing.h>
#include <pxr/imaging/hd/tokens.h>
#include <pxr/imaging/hdx/pickTask.h>
#include <pxr/imaging/hdx/tokens.h>
#include <pxr/imaging/hgi/hgi.h>
#include <pxr/imaging/hgi/texture.h>

#include <exception>
#include <utility>

namespace wolfi::render {

void RegisterLocalViewportBackends(ViewportBackendRegistry& registry)
{
  for (const pxr::TfToken& plugin : hydra::WolfiHydraEngine::GetRendererPlugins()) {
    registry.Register({plugin,
                       hydra::WolfiHydraEngine::GetRendererDisplayName(plugin),
                       [plugin](VulkanDevice& device, std::string& error) -> std::unique_ptr<ViewportBackend> {
                         return LocalViewportBackend::Create(plugin, device, error);
                       }});
  }
}

std::unique_ptr<LocalViewportBackend> LocalViewportBackend::Create(const pxr::TfToken& pluginId,
                                                                   VulkanDevice& device,
                                                                   std::string& error)
{
  pxr::TfErrorMark errors;
  std::unique_ptr<hydra::WolfiHydraEngine> engine;
  error = "Renderer creation failed";
  try {
    engine = std::make_unique<hydra::WolfiHydraEngine>(pluginId, device.GetHgi());
  }
  catch (const std::exception& exception) {
    error = exception.what();
  }
  if (!engine || engine->GetCurrentRendererId().IsEmpty()) {
    for (const auto& tfError : errors) {
      error += "\n" + tfError.GetCommentary();
    }
    errors.Clear();
    return nullptr;
  }

  error.clear();
  engine->SetEnablePresentation(false);
  engine->SetRendererAov(pxr::HdAovTokens->color);
  return std::unique_ptr<LocalViewportBackend>(new LocalViewportBackend(std::move(engine)));
}

LocalViewportBackend::LocalViewportBackend(std::unique_ptr<hydra::WolfiHydraEngine> engine) : _engine(std::move(engine))
{
}

LocalViewportBackend::~LocalViewportBackend() = default;

pxr::TfToken LocalViewportBackend::GetId() const
{
  return _engine->GetCurrentRendererId();
}

bool LocalViewportBackend::SetStage(const pxr::UsdStageRefPtr& stage)
{
  if (_stage != nullptr && _stage != stage) {
    return false;
  }
  _stage = stage;
  return true;
}

ViewportFrame LocalViewportBackend::Render(VulkanDevice& device, const ViewportViewState& state)
{
  if (_stage == nullptr || device.GetHgi() == nullptr) {
    return {};
  }

  // The framing covers the full render buffer.
  const pxr::GfVec2i size(static_cast<int>(state.width), static_cast<int>(state.height));
  _engine->SetRenderBufferSize(size);
  _engine->SetFraming(pxr::CameraUtilFraming(pxr::GfRect2i(pxr::GfVec2i(0, 0), size)));
  _engine->SetWindowPolicy(pxr::CameraUtilConformWindowPolicy::CameraUtilMatchVertically);
  _engine->SetViewportGuide(state.guideSize, true);
  _engine->SetCameraState(state.viewMatrix, state.projectionMatrix);
  _ApplySelection(state.selectedPaths);
  if (state.cameraLight.has_value()) {
    _engine->SetCameraLight(*state.cameraLight, true);
  }
  else {
    _engine->SetCameraLightVisible(false);
  }

  _clearColor = state.clearColor;
  hydra::WolfiHydraRenderParams params;
  params.clearColor = state.clearColor;
  // Hydra renders into a linear color AOV; convert it to sRGB for display. The swapchain is a UNORM
  // format (no hardware sRGB encoding) and the composite pass samples the AOV unchanged.
  params.colorCorrectionMode = pxr::HdxColorCorrectionTokens->sRGB;
  params.showGuides = true;
  params.highlight = !state.selectedPaths.empty();
  params.frame = state.time;

  ViewportFrame frame;
  frame.viewMatrix = state.viewMatrix;
  frame.projectionMatrix = state.projectionMatrix;
  device.GetHgi()->StartFrame();
  _engine->Render(_stage->GetPseudoRoot(), params);
  frame.color = device.PrepareHydraTexture(_engine->GetAovTexture(pxr::HdAovTokens->color));
  if (frame.color != VK_NULL_HANDLE) {
    frame.depth = device.PrepareHydraTexture(_engine->GetAovTexture(pxr::HdAovTokens->depth));
    if (frame.depth == VK_NULL_HANDLE && !_loggedMissingDepthAov) {
      logging::Logger::Warning("Viewport: renderer provides no depth AOV; ground grid disabled");
      _loggedMissingDepthAov = true;
    }
  }
  device.GetHgi()->EndFrame();
  return frame;
}

void LocalViewportBackend::Pick(const ViewportPickRequest& request, ViewportPickCallback callback)
{
  pxr::SdfPathVector paths;
  if (_stage != nullptr) {
    hydra::WolfiHydraRenderParams params;
    params.clearColor = _clearColor;
    const hydra::WolfiHydraEngine::PickParams pickParams{request.allPrims ? pxr::HdxPickTokens->resolveDeep :
                                                                            pxr::HdxPickTokens->resolveNearestToCenter};
    hydra::WolfiHydraEngine::IntersectionResultVector results;

    // The guide axis is not part of the stage.
    _engine->SetViewportGuideVisible(false);
    const bool hit = _engine->TestIntersection(
        pickParams, request.viewMatrix, request.projectionMatrix, _stage->GetPseudoRoot(), params, &results);
    _engine->SetViewportGuideVisible(true);
    // The nearest-prim mode finds exactly one prim; anything else counts as a miss.
    if (hit && (request.allPrims || results.size() == 1)) {
      for (const hydra::WolfiHydraEngine::IntersectionResult& result : results) {
        paths.push_back(result.hitPrimPath);
      }
    }
  }
  if (callback) {
    callback(paths);
  }
}

hydra::WolfiHydraRendererSettingsList LocalViewportBackend::GetSettings() const
{
  return _engine->GetRendererSettingsList();
}

pxr::VtValue LocalViewportBackend::GetSetting(const pxr::TfToken& key) const
{
  return _engine->GetRendererSetting(key);
}

void LocalViewportBackend::SetSetting(const pxr::TfToken& key, const pxr::VtValue& value)
{
  _engine->SetRendererSetting(key, value);
}

void LocalViewportBackend::_ApplySelection(const pxr::SdfPathVector& paths)
{
  if (paths == _selectedPaths) {
    return;
  }
  _selectedPaths = paths;
  if (_selectedPaths.empty()) {
    _engine->ClearSelected();
  }
  else {
    _engine->SetSelected(_selectedPaths);
  }
}

}  // namespace wolfi::render
