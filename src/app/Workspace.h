#pragma once

#include "render/VulkanDevice.h"
#include "ui/MenuBar.h"
#include "ui/Panel.h"
#include "ui/View.h"

#include <pxr/usd/usd/stage.h>

#include <array>
#include <memory>
#include <vector>

#define GLFW_INCLUDE_VULKAN
#include <GLFW/glfw3.h>

namespace wolfi::scene {
class PlaybackState;
}  // namespace wolfi::scene

namespace wolfi::app {
class Workspace {
 public:
  Workspace() = default;
  ~Workspace() = default;

  void Init(GLFWwindow* window, uint32_t width = 0, uint32_t height = 0);
  void Resize(uint32_t width, uint32_t height);
  void Render();
  void ReleaseRenderResources();
  void OnCursorPos(double x, double y);
  void OnMouseButton(int button, int action, int mods);
  void OnScroll(double yoffset);
  void OnKey(int key, int action, int mods);
  // Non-owning. Must be set before Init(); the menu bar is laid out above the panel area.
  void SetMenuBar(ui::MenuBar* menuBar);

  [[nodiscard]] const std::vector<ui::Panel*>& GetActivePanels() const;
  [[nodiscard]] ui::View& GetRootView();
  [[nodiscard]] const ui::View& GetRootView() const;
  [[nodiscard]] pxr::UsdStageRefPtr GetStage() const;
  void SetStage(pxr::UsdStageRefPtr stage);
  // Tells the active panels that the current stage was modified in place.
  void NotifyStageContentsChanged();

  std::array<ui::View*, 2> SplitView(double cursorX, double cursorY, ui::SplitDirection direction, float ratio = 0.5f);
  bool CollapseView(double cursorX, double cursorY);
  bool ResizeSplit(double cursorX, double cursorY, float ratio);
  bool SwapViews(double firstCursorX, double firstCursorY, double secondCursorX, double secondCursorY);

 private:
  void _UpdateLayout(uint32_t width, uint32_t height);
  [[nodiscard]] float _ContentScale() const;
  void _RenderOverlayPanel(ui::Panel& panel);
  void _ConfigurePanel(ui::Panel& panel);
  void _ReleaseCursorCapture();
  bool _InstallRequestedPanelReplacement(ui::View& view);
  void _RefreshActivePanels();
  void _RebuildActivePanels();
  void _ReleaseActivePanelRenderResources();
  void _DrawSplitContextMenu();
  void _OpenSplitContextMenu(ui::View& split, double cursorX, double cursorY);
  void _CloseSplitContextMenu();
  void _UpdateSplitContextMenuHover(double cursorX, double cursorY);
  bool _HandleSplitContextMenuMouseButton(int button, int action);
  bool _ExecuteSplitContextMenuOption(int option);
  [[nodiscard]] int _SplitContextMenuOptionAt(double cursorX, double cursorY) const;
  [[nodiscard]] bool _SplitContextMenuContains(double cursorX, double cursorY) const;
  [[nodiscard]] ui::View* _FindView(double cursorX, double cursorY);
  [[nodiscard]] static pxr::UsdStageRefPtr _CreateDefaultScene();

  std::vector<ui::Panel*> _activePanels;
  VkRect2D _bounds{};
  render::VulkanDevice _vulkanDevice;
  ui::View _viewStructure;
  ui::Panel _splitContextMenuPanel;
  ui::MenuBar* _menuBar = nullptr;
  ui::Panel* _pointerPanel = nullptr;
  ui::Panel* _focusedPanel = nullptr;
  ui::Panel* _capturedPanel = nullptr;
  ui::View* _hoveredSplit = nullptr;
  ui::View* _draggingSplit = nullptr;
  ui::View* _splitContextMenuTarget = nullptr;
  GLFWcursor* _hResizeCursor = nullptr;
  GLFWcursor* _vResizeCursor = nullptr;
  double _cursorX = 0.0;
  double _cursorY = 0.0;
  float _splitContextMenuX = 0.0f;
  float _splitContextMenuY = 0.0f;
  int _splitContextMenuHoveredOption = -1;
  bool _splitContextMenuOpen = false;
  double _lastFrameTime = 0.0;

  pxr::UsdStageRefPtr _stage;
  std::shared_ptr<scene::PlaybackState> _playbackState;
  GLFWwindow* _window = nullptr;
};
}  // namespace wolfi::app
