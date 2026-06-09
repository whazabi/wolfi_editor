#pragma once

#include "ui/Panel.h"
#include "ui/button/Button.h"
#include "ui/button/DropdownButton.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace wolfi::hydra {
class WolfiHydraEngine;
}  // namespace wolfi::hydra

namespace wolfi::ui {

class Viewport : public Panel {
 public:
  Viewport();
  ~Viewport() override;

  std::function<void(pxr::UsdStageRefPtr)> onStageLoaded;

  [[nodiscard]] PanelType GetPanelType() const override { return PanelType::Viewport; }
  void SetStage(pxr::UsdStageRefPtr stage) override;
  void ReleaseRenderResources(render::VulkanDevice& device) override;
  void OnRenderResourcesReady(render::VulkanDevice& device) override;
  void RenderContent(render::VulkanDevice& device) override;
  void RecordRenderCommands(render::VulkanDevice& device) override;
  void Draw() override;
  void OnCursorPos(double x, double y) override;
  void OnMouseButton(int button, int action) override;

 private:
  [[nodiscard]] bool _StageHasSceneLights() const;
  void _ApplyFallbackLighting();
  void _ClearFallbackLighting();
  void _ClearHydraOutput(render::VulkanDevice* device = nullptr);
  void _EnsureEngine(render::VulkanDevice* device = nullptr);
  void _RefreshRendererButtonLabel();
  void _PopulateRendererButton();
  void _LayoutControls();

  Button _openButton;
  DropdownButton _rendererButton;
  std::vector<std::string> _rendererPluginIds;
  std::unique_ptr<hydra::WolfiHydraEngine> _hydraEngine;
  VkDescriptorSet _hydraDescriptorSet = VK_NULL_HANDLE;
  VkImage _hydraImage = VK_NULL_HANDLE;
  VkImageLayout _hydraImageLayout = VK_IMAGE_LAYOUT_UNDEFINED;
  VkImageView _hydraImageView = VK_NULL_HANDLE;
  bool _aovInitialized = false;
  bool _fallbackLightingActive = false;
};

}  // namespace wolfi::ui
