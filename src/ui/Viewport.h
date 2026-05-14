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

  void SetStage(pxr::UsdStageRefPtr stage) override;
  void ReleaseCanvas() override;
  void OnCanvasReady(render::VulkanContext& context) override;
  void Draw() override;
  void OnCursorPos(double x, double y) override;
  void OnMouseButton(int button, int action) override;

 private:
  void _EnsureEngine();
  void _RefreshRendererButtonLabel();
  void _PopulateRendererButton();
  void _LayoutControls();
  [[nodiscard]] float _GetCanvasContentScale() const;

  Button _openButton;
  DropdownButton _rendererButton;
  std::vector<std::string> _rendererPluginIds;
  std::unique_ptr<hydra::WolfiHydraEngine> _hydraEngine;
};

}  // namespace wolfi::ui
