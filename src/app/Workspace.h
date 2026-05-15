#pragma once

#include "render/VulkanContext.h"
#include "ui/Panel.h"
#include "ui/View.h"

#include <pxr/usd/usd/stage.h>

#include <array>
#include <vector>

#define GLFW_INCLUDE_VULKAN
#include <GLFW/glfw3.h>

namespace wolfi::app {
class Workspace {
 public:
  Workspace() = default;
  ~Workspace() = default;

  void Init(GLFWwindow* window, int width = 0, int height = 0);
  void Resize(int width, int height);
  void Render();
  void ReleaseRenderResources();
  void OnCursorPos(double x, double y);
  void OnMouseButton(int button, int action);
  void OnScroll(double yoffset);

  [[nodiscard]] const std::vector<ui::Panel*>& GetActivePanels() const;
  [[nodiscard]] ui::View& GetRootView();
  [[nodiscard]] const ui::View& GetRootView() const;
  [[nodiscard]] pxr::UsdStageRefPtr GetStage() const;
  void SetStage(pxr::UsdStageRefPtr stage);

  std::array<ui::View*, 2> SplitView(double cursorX, double cursorY, ui::SplitDirection direction, float ratio = 0.5f);
  bool CollapseView(double cursorX, double cursorY);
  bool ResizeSplit(double cursorX, double cursorY, float ratio);
  bool SwapViews(double firstCursorX, double firstCursorY, double secondCursorX, double secondCursorY);

 private:
  void _UpdateLayout(int width, int height);
  void _RebuildActivePanels();
  [[nodiscard]] ui::View* _FindView(double cursorX, double cursorY);

  std::vector<ui::Panel*> _activePanels;
  ui::PanelBounds _bounds{};
  render::VulkanContext _vulkanContext;
  ui::View _viewStructure;
  ui::Panel* _pointerPanel = nullptr;
  double _cursorX = 0.0;
  double _cursorY = 0.0;

  pxr::UsdStageRefPtr _stage;
  GLFWwindow* _window = nullptr;
};
}  // namespace wolfi::app
