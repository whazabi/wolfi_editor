#pragma once

#include "render/viewport/ViewportBackend.h"

#include <memory>
#include <string>

namespace wolfi::hydra {
class WolfiHydraEngine;
}  // namespace wolfi::hydra

namespace wolfi::render {

class ViewportBackendRegistry;

// Registers one backend per installed Hydra renderer plugin. Must run after the plugins were registered with
// USD (see app::PluginPathResolver::Initialize).
void RegisterLocalViewportBackends(ViewportBackendRegistry& registry);

// Renders with a Hydra renderer plugin in this process, on the editor's Vulkan device.
class LocalViewportBackend final : public ViewportBackend {
 public:
  // Returns null and fills `error` when the plugin cannot be used.
  [[nodiscard]] static std::unique_ptr<LocalViewportBackend> Create(const pxr::TfToken& pluginId,
                                                                    VulkanDevice& device,
                                                                    std::string& error);
  ~LocalViewportBackend() override;

  [[nodiscard]] pxr::TfToken GetId() const override;
  // An engine renders a single stage, so only the first stage is accepted.
  [[nodiscard]] bool SetStage(const pxr::UsdStageRefPtr& stage) override;
  [[nodiscard]] ViewportFrame Render(VulkanDevice& device, const ViewportViewState& state) override;
  // Picks immediately: the callback runs before this returns.
  void Pick(const ViewportPickRequest& request, ViewportPickCallback callback) override;

  [[nodiscard]] hydra::WolfiHydraRendererSettingsList GetSettings() const override;
  [[nodiscard]] pxr::VtValue GetSetting(const pxr::TfToken& key) const override;
  void SetSetting(const pxr::TfToken& key, const pxr::VtValue& value) override;

 private:
  explicit LocalViewportBackend(std::unique_ptr<hydra::WolfiHydraEngine> engine);
  void _ApplySelection(const pxr::SdfPathVector& paths);

  std::unique_ptr<hydra::WolfiHydraEngine> _engine;
  pxr::UsdStageRefPtr _stage;
  pxr::SdfPathVector _selectedPaths;
  // Clear color of the last rendered state; picking must not change the renderer's.
  pxr::GfVec4f _clearColor{0.0f, 0.0f, 0.0f, 1.0f};
  bool _loggedMissingDepthAov = false;
};

}  // namespace wolfi::render
