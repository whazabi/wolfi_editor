#include "Workspace.h"
#include "scene/PlaybackState.h"
#include "ui/panels/PlaybackPanel.h"
#include "ui/panels/PropertiesPanel.h"
#include "ui/panels/Viewport.h"

#include <pxr/usd/usdGeom/metrics.h>
#include <pxr/usd/usdGeom/sphere.h>
#include <pxr/usd/usdGeom/xform.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <memory>
#include <string_view>
#include <utility>

namespace wolfi::app {

namespace {

const std::filesystem::path kShaderDirectory =
#ifdef WOLFI_SHADER_DIR
    WOLFI_SHADER_DIR;
#else
    "shaders";
#endif

const std::filesystem::path kFontPath =
#ifdef WOLFI_ASSET_DIR
    std::filesystem::path(WOLFI_ASSET_DIR) / "fonts" / "SourceSans3-Regular.ttf";
#else
    std::filesystem::path("assets") / "fonts" / "SourceSans3-Regular.ttf";
#endif

constexpr float kSplitContextMenuWidth = 132.0f;
constexpr float kSplitContextMenuItemHeight = 26.0f;
constexpr float kSplitContextMenuBorder = 2.0f;
constexpr float kSplitContextMenuTextPadding = 10.0f;
constexpr float kSplitContextMenuTextSize = 14.0f;
constexpr std::array<std::string_view, 2> kSplitContextMenuItems = {"Split", "Unify"};
constexpr render::Color kSplitContextMenuBackground{0.13f, 0.15f, 0.20f, 1.0f};
constexpr render::Color kSplitContextMenuBorderColor{0.28f, 0.33f, 0.42f, 1.0f};
constexpr render::Color kSplitContextMenuHover{0.24f, 0.28f, 0.36f, 1.0f};
constexpr render::Color kSplitContextMenuTextColor{0.95f, 0.97f, 0.98f, 1.0f};

}  // namespace

void Workspace::Init(GLFWwindow* window, uint32_t width, uint32_t height)
{
  _window = window;
  _playbackState = std::make_shared<scene::PlaybackState>();
  _stage = _CreateDefaultScene();
  _playbackState->SetStage(_stage);
  _viewStructure = ui::View();
  // Update size of workspace and the layout of the view. Needs to be done everytime the window is resized.
  _UpdateLayout(width, height);
  _RebuildActivePanels();

  // Construct initial workspace
  // TODO: move in own function/structure in the future
  const double centerX = static_cast<double>(_bounds.offset.x) + static_cast<double>(_bounds.extent.width) * 0.5;
  const double centerY = static_cast<double>(_bounds.offset.y) + static_cast<double>(_bounds.extent.height) * 0.5;
  std::array<ui::View*, 2> splitViews = SplitView(centerX, centerY, ui::SplitDirection::Horizontal, 0.8f);
  if (splitViews[0] != nullptr) {
    splitViews[0]->SetPanel(std::make_unique<ui::Viewport>());
  }
  if (splitViews[1] != nullptr) {
    splitViews[1]->SetPanel(std::make_unique<ui::PlaybackPanel>());
  }

  splitViews = SplitView(centerX, centerY, ui::SplitDirection::Vertical, 0.7f);
  if (splitViews[0] != nullptr) {
    splitViews[0]->SetPanel(std::make_unique<ui::Viewport>());
  }
  if (splitViews[1] != nullptr) {
    splitViews[1]->SetPanel(std::make_unique<ui::PropertiesPanel>());
  }

  _UpdateLayout(width, height);
  _RebuildActivePanels();

  _hResizeCursor = glfwCreateStandardCursor(GLFW_HRESIZE_CURSOR);
  _vResizeCursor = glfwCreateStandardCursor(GLFW_VRESIZE_CURSOR);
  _lastFrameTime = glfwGetTime();

  _vulkanDevice.Initialize(_window, kShaderDirectory, kFontPath, width, height);
}

void Workspace::Resize(uint32_t width, uint32_t height)
{
  _UpdateLayout(width, height);
  _vulkanDevice.Resize(width, height);
}

void Workspace::Render()
{
  const double now = glfwGetTime();
  const double deltaSeconds = _lastFrameTime > 0.0 ? std::max(0.0, now - _lastFrameTime) : 0.0;
  _lastFrameTime = now;

  if (_playbackState != nullptr) {
    _playbackState->Tick(deltaSeconds);
  }

  for (ui::Panel* panel : _activePanels) {
    if (panel != nullptr) {
      panel->OnTick(deltaSeconds);
    }
  }

  for (ui::Panel* panel : _activePanels) {
    if (panel != nullptr) {
      panel->EnsureRenderResources(_vulkanDevice);
    }
  }
  if (_menuBar != nullptr) {
    _menuBar->EnsureRenderResources(_vulkanDevice);
  }
  if (_splitContextMenuOpen) {
    _splitContextMenuPanel.EnsureRenderResources(_vulkanDevice);
  }

  // Render off-screen content (e.g. Hydra) before acquiring the swapchain image,
  // to avoid conflicts with Storm's internal Vulkan submissions.
  for (ui::Panel* panel : _activePanels) {
    if (panel == nullptr || panel->GetCommandBuffer() == VK_NULL_HANDLE) {
      continue;
    }
    panel->RenderContent(_vulkanDevice);
  }

  if (!_vulkanDevice.BeginFrame()) {
    return;
  }

  for (ui::Panel* panel : _activePanels) {
    if (panel == nullptr || panel->GetCommandBuffer() == VK_NULL_HANDLE) {
      continue;
    }

    panel->ResetCommands();
    panel->Draw();
  }

  _vulkanDevice.BeginRendering();
  for (ui::Panel* panel : _activePanels) {
    if (panel == nullptr || panel->GetCommandBuffer() == VK_NULL_HANDLE) {
      continue;
    }

    _vulkanDevice.BeginSecondaryCommandBuffer(panel->GetCommandBuffer());
    panel->RecordRenderCommands(_vulkanDevice);
    _vulkanDevice.EndSecondaryCommandBuffer(panel->GetCommandBuffer());
    _vulkanDevice.ExecuteSecondaryCommandBuffer(panel->GetCommandBuffer());
  }
  // Overlays are drawn after the panels so their popups appear on top.
  if (_menuBar != nullptr && _menuBar->GetCommandBuffer() != VK_NULL_HANDLE) {
    _menuBar->ResetCommands();
    _menuBar->Draw();
    _RenderOverlayPanel(*_menuBar);
  }
  if (_splitContextMenuOpen && _splitContextMenuPanel.GetCommandBuffer() != VK_NULL_HANDLE) {
    _splitContextMenuPanel.ResetCommands();
    _DrawSplitContextMenu();
    _RenderOverlayPanel(_splitContextMenuPanel);
  }
  _vulkanDevice.EndRendering();
  _vulkanDevice.EndFrame();
}

void Workspace::ReleaseRenderResources()
{
  _ReleaseCursorCapture();
  _CloseSplitContextMenu();
  _splitContextMenuPanel.ReleaseRenderResources(_vulkanDevice);
  if (_menuBar != nullptr) {
    _menuBar->Close();
    _menuBar->ReleaseRenderResources(_vulkanDevice);
  }
  _ReleaseActivePanelRenderResources();
  _vulkanDevice.Shutdown();

  if (_hResizeCursor != nullptr) {
    glfwDestroyCursor(_hResizeCursor);
    _hResizeCursor = nullptr;
  }
  if (_vResizeCursor != nullptr) {
    glfwDestroyCursor(_vResizeCursor);
    _vResizeCursor = nullptr;
  }
}

void Workspace::OnCursorPos(double x, double y)
{
  _cursorX = x;
  _cursorY = y;

  if (_capturedPanel != nullptr) {
    _capturedPanel->OnCursorPos(x, y);
    return;
  }

  if (_splitContextMenuOpen) {
    _UpdateSplitContextMenuHover(x, y);
    return;
  }

  // Skipped while a split drag or a panel drag (button held inside a panel) is in progress.
  if (_menuBar != nullptr && _draggingSplit == nullptr && _pointerPanel == nullptr && _menuBar->HandleCursorPos(x, y)) {
    if (_hoveredSplit != nullptr) {
      _hoveredSplit = nullptr;
      glfwSetCursor(_window, nullptr);
    }
    return;
  }

  // While dragging a split border, recompute the ratio from the cursor position.
  if (_draggingSplit != nullptr) {
    const VkRect2D& bounds = _draggingSplit->GetBounds();
    float newRatio = 0.5f;
    if (_draggingSplit->GetSplitDirection() == ui::SplitDirection::Vertical) {
      if (bounds.extent.width > 0) {
        newRatio = static_cast<float>(x - static_cast<double>(bounds.offset.x)) /
                   static_cast<float>(bounds.extent.width);
      }
    }
    else {
      if (bounds.extent.height > 0) {
        newRatio = static_cast<float>(y - static_cast<double>(bounds.offset.y)) /
                   static_cast<float>(bounds.extent.height);
      }
    }
    _draggingSplit->SetSplitRatio(newRatio);
    _viewStructure.UpdateLayout(_bounds);
    return;
  }

  // Hover: detect whether cursor is over a split border and update cursor shape.
  ui::View* splitHit = _viewStructure.FindSplitAt(x, y);
  if (splitHit != _hoveredSplit) {
    _hoveredSplit = splitHit;
    if (splitHit == nullptr) {
      glfwSetCursor(_window, nullptr);
    }
    else if (splitHit->GetSplitDirection() == ui::SplitDirection::Vertical) {
      glfwSetCursor(_window, _hResizeCursor);
    }
    else {
      glfwSetCursor(_window, _vResizeCursor);
    }
  }

  if (_pointerPanel != nullptr) {
    _pointerPanel->OnCursorPos(x, y);
    return;
  }

  if (ui::View* view = _FindView(x, y); view != nullptr && view->GetPanel() != nullptr) {
    view->GetPanel()->OnCursorPos(x, y);
  }
}

void Workspace::OnMouseButton(int button, int action, int mods)
{
  if (_HandleSplitContextMenuMouseButton(button, action)) {
    return;
  }

  if (_menuBar != nullptr && _capturedPanel == nullptr && _draggingSplit == nullptr && _pointerPanel == nullptr &&
      _menuBar->HandleMouseButton(button, action, _cursorX, _cursorY))
  {
    _pointerPanel = nullptr;
    return;
  }

  if (button == GLFW_MOUSE_BUTTON_LEFT) {
    if (action == GLFW_PRESS && _hoveredSplit != nullptr) {
      _draggingSplit = _hoveredSplit;
      return;
    }
    if (action == GLFW_RELEASE && _draggingSplit != nullptr) {
      _draggingSplit = nullptr;
      return;
    }
  }

  if (action == GLFW_PRESS) {
    _pointerPanel = nullptr;
    if (ui::View* view = _FindView(_cursorX, _cursorY); view != nullptr) {
      _pointerPanel = view->GetPanel();
      _focusedPanel = _pointerPanel;
    }
  }

  if (_pointerPanel != nullptr) {
    _pointerPanel->OnMouseButton(button, action, mods);
  }

  if (ui::View* view = _FindView(_cursorX, _cursorY); view != nullptr && _InstallRequestedPanelReplacement(*view)) {
    _pointerPanel = nullptr;
  }

  if (action == GLFW_RELEASE) {
    _pointerPanel = nullptr;
  }
}

void Workspace::OnScroll(double yoffset)
{
  if (ui::View* view = _FindView(_cursorX, _cursorY); view != nullptr && view->GetPanel() != nullptr) {
    view->GetPanel()->OnScroll(yoffset);
  }
}

void Workspace::OnKey(int key, int action, int mods)
{
  if (_menuBar != nullptr && _menuBar->IsOpen()) {
    if (key == GLFW_KEY_ESCAPE && action == GLFW_PRESS) {
      _menuBar->Close();
    }
    return;
  }

  if (_focusedPanel != nullptr) {
    _focusedPanel->OnKey(key, action, mods);
  }
}

void Workspace::SetMenuBar(ui::MenuBar* menuBar)
{
  _menuBar = menuBar;
}

void Workspace::_UpdateLayout(uint32_t width, uint32_t height)
{
  const VkRect2D windowBounds{{0, 0}, {width, height}};

  uint32_t top = 0;
  if (_menuBar != nullptr) {
    top = std::min(height, static_cast<uint32_t>(std::ceil(_menuBar->GetHeight() * _ContentScale())));
    // The menu bar spans the whole window so its dropdowns can overlap the panels.
    _menuBar->SetBounds(windowBounds);
  }

  // Panels are laid out in the area below the menu bar.
  _bounds = VkRect2D{{0, static_cast<int32_t>(top)}, {width, height - top}};
  _viewStructure.UpdateLayout(_bounds);
  // The split context menu draws at window-space cursor positions, so it keeps the full window.
  _splitContextMenuPanel.SetBounds(windowBounds);
}

float Workspace::_ContentScale() const
{
  if (_window == nullptr) {
    return 1.0f;
  }
  float scaleX = 1.0f;
  float scaleY = 1.0f;
  glfwGetWindowContentScale(_window, &scaleX, &scaleY);
  return std::max({scaleX, scaleY, 1.0f});
}

void Workspace::_RenderOverlayPanel(ui::Panel& panel)
{
  _vulkanDevice.BeginSecondaryCommandBuffer(panel.GetCommandBuffer());
  panel.RecordRenderCommands(_vulkanDevice);
  _vulkanDevice.EndSecondaryCommandBuffer(panel.GetCommandBuffer());
  _vulkanDevice.ExecuteSecondaryCommandBuffer(panel.GetCommandBuffer());
}

void Workspace::_ConfigurePanel(ui::Panel& panel)
{
  if (panel.GetStage() != _stage) {
    panel.SetStage(_stage);
  }
  panel.SetPlaybackState(_playbackState);

  if (auto* viewport = dynamic_cast<ui::Viewport*>(&panel); viewport != nullptr) {
    viewport->onCursorCaptureChanged = [this, viewport](bool captured) {
      if (_window == nullptr) {
        return;
      }

      if (captured) {
        _capturedPanel = viewport;
        _focusedPanel = viewport;
        glfwSetInputMode(_window, GLFW_CURSOR, GLFW_CURSOR_DISABLED);
        glfwSetCursor(_window, nullptr);
      }
      else if (_capturedPanel == viewport) {
        _capturedPanel = nullptr;
        glfwSetInputMode(_window, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
      }
    };
  }
}

void Workspace::_ReleaseCursorCapture()
{
  if (_capturedPanel == nullptr || _window == nullptr) {
    _capturedPanel = nullptr;
    return;
  }

  _capturedPanel = nullptr;
  glfwSetInputMode(_window, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
}

bool Workspace::_InstallRequestedPanelReplacement(ui::View& view)
{
  ui::Panel* currentPanel = view.GetPanel();
  if (currentPanel == nullptr) {
    return false;
  }

  std::unique_ptr<ui::Panel> replacement = currentPanel->TakeRequestedPanelReplacement();
  if (replacement == nullptr) {
    return false;
  }

  currentPanel->ReleaseRenderResources(_vulkanDevice);
  if (_capturedPanel == currentPanel) {
    _ReleaseCursorCapture();
  }
  if (_focusedPanel == currentPanel) {
    _focusedPanel = nullptr;
  }
  if (_pointerPanel == currentPanel) {
    _pointerPanel = nullptr;
  }
  if (!view.SetPanel(std::move(replacement))) {
    return false;
  }

  _viewStructure.UpdateLayout(_bounds);
  _RefreshActivePanels();
  if (ui::Panel* newPanel = view.GetPanel(); newPanel != nullptr) {
    _ConfigurePanel(*newPanel);
  }
  return true;
}

void Workspace::_RefreshActivePanels()
{
  _activePanels.clear();
  _viewStructure.CollectActivePanels(_activePanels);
}

void Workspace::_RebuildActivePanels()
{
  _RefreshActivePanels();

  for (ui::Panel* panel : _activePanels) {
    if (panel != nullptr) {
      _ConfigurePanel(*panel);
    }
  }
}

void Workspace::_ReleaseActivePanelRenderResources()
{
  _ReleaseCursorCapture();
  _focusedPanel = nullptr;
  _pointerPanel = nullptr;

  std::vector<ui::Panel*> panels;
  _viewStructure.CollectActivePanels(panels);

  for (ui::Panel* panel : panels) {
    if (panel != nullptr) {
      panel->ReleaseRenderResources(_vulkanDevice);
    }
  }
}

void Workspace::_DrawSplitContextMenu()
{
  const float menuHeight = kSplitContextMenuItemHeight * static_cast<float>(kSplitContextMenuItems.size());
  _splitContextMenuPanel.Draw(
      _splitContextMenuX, _splitContextMenuY, kSplitContextMenuWidth, menuHeight, kSplitContextMenuBackground);

  for (size_t index = 0; index < kSplitContextMenuItems.size(); ++index) {
    const float itemY = _splitContextMenuY + kSplitContextMenuItemHeight * static_cast<float>(index);
    if (_splitContextMenuHoveredOption == static_cast<int>(index)) {
      _splitContextMenuPanel.Draw(
          _splitContextMenuX, itemY, kSplitContextMenuWidth, kSplitContextMenuItemHeight, kSplitContextMenuHover);
    }

    _splitContextMenuPanel.DrawText(kSplitContextMenuItems[index],
                                    _splitContextMenuX + kSplitContextMenuTextPadding,
                                    itemY + (kSplitContextMenuItemHeight - kSplitContextMenuTextSize) * 0.5f,
                                    kSplitContextMenuTextSize,
                                    kSplitContextMenuTextColor);
  }

  _splitContextMenuPanel.Draw(_splitContextMenuX,
                              _splitContextMenuY,
                              kSplitContextMenuWidth,
                              kSplitContextMenuBorder,
                              kSplitContextMenuBorderColor);
  _splitContextMenuPanel.Draw(_splitContextMenuX,
                              _splitContextMenuY + menuHeight - kSplitContextMenuBorder,
                              kSplitContextMenuWidth,
                              kSplitContextMenuBorder,
                              kSplitContextMenuBorderColor);
  _splitContextMenuPanel.Draw(
      _splitContextMenuX, _splitContextMenuY, kSplitContextMenuBorder, menuHeight, kSplitContextMenuBorderColor);
  _splitContextMenuPanel.Draw(_splitContextMenuX + kSplitContextMenuWidth - kSplitContextMenuBorder,
                              _splitContextMenuY,
                              kSplitContextMenuBorder,
                              menuHeight,
                              kSplitContextMenuBorderColor);
}

void Workspace::_OpenSplitContextMenu(ui::View& split, double cursorX, double cursorY)
{
  _splitContextMenuTarget = &split;
  _splitContextMenuOpen = true;
  _pointerPanel = nullptr;
  _draggingSplit = nullptr;

  const float menuHeight = kSplitContextMenuItemHeight * static_cast<float>(kSplitContextMenuItems.size());
  const float contentWidth = std::max(_splitContextMenuPanel.GetContentWidth(), kSplitContextMenuWidth);
  const float contentHeight = std::max(_splitContextMenuPanel.GetContentHeight(), menuHeight);
  _splitContextMenuX = std::clamp(static_cast<float>(cursorX), 0.0f, contentWidth - kSplitContextMenuWidth);
  _splitContextMenuY = std::clamp(static_cast<float>(cursorY), 0.0f, contentHeight - menuHeight);
  _UpdateSplitContextMenuHover(cursorX, cursorY);
}

void Workspace::_CloseSplitContextMenu()
{
  _splitContextMenuOpen = false;
  _splitContextMenuTarget = nullptr;
  _splitContextMenuHoveredOption = -1;
}

void Workspace::_UpdateSplitContextMenuHover(double cursorX, double cursorY)
{
  _splitContextMenuHoveredOption = _SplitContextMenuOptionAt(cursorX, cursorY);
}

bool Workspace::_HandleSplitContextMenuMouseButton(int button, int action)
{
  if (action != GLFW_PRESS) {
    return _splitContextMenuOpen;
  }

  if (button == GLFW_MOUSE_BUTTON_RIGHT) {
    if (ui::View* splitHit = _viewStructure.FindSplitAt(_cursorX, _cursorY); splitHit != nullptr) {
      _OpenSplitContextMenu(*splitHit, _cursorX, _cursorY);
      return true;
    }

    if (_splitContextMenuOpen) {
      _CloseSplitContextMenu();
      return true;
    }
    return false;
  }

  if (!_splitContextMenuOpen) {
    return false;
  }

  if (button == GLFW_MOUSE_BUTTON_LEFT) {
    const int option = _SplitContextMenuOptionAt(_cursorX, _cursorY);
    if (option >= 0) {
      (void)_ExecuteSplitContextMenuOption(option);
    }
    else {
      _CloseSplitContextMenu();
    }
    return true;
  }

  if (!_SplitContextMenuContains(_cursorX, _cursorY)) {
    _CloseSplitContextMenu();
  }
  return true;
}

bool Workspace::_ExecuteSplitContextMenuOption(int option)
{
  if (_splitContextMenuTarget == nullptr) {
    _CloseSplitContextMenu();
    return false;
  }

  ui::View* target = _splitContextMenuTarget;
  _ReleaseActivePanelRenderResources();

  bool changed = false;
  if (option == 0) {
    changed = target->InsertViewAtSplitBorderPreferLargerSide();
  }
  else if (option == 1) {
    changed = target->CollapseToFirstChild();
  }

  _pointerPanel = nullptr;
  _hoveredSplit = nullptr;
  _draggingSplit = nullptr;
  _CloseSplitContextMenu();

  if (!changed) {
    return false;
  }

  _viewStructure.UpdateLayout(_bounds);
  _RebuildActivePanels();
  return true;
}

int Workspace::_SplitContextMenuOptionAt(double cursorX, double cursorY) const
{
  if (!_SplitContextMenuContains(cursorX, cursorY)) {
    return -1;
  }

  return std::clamp(static_cast<int>((static_cast<float>(cursorY) - _splitContextMenuY) / kSplitContextMenuItemHeight),
                    0,
                    static_cast<int>(kSplitContextMenuItems.size()) - 1);
}

bool Workspace::_SplitContextMenuContains(double cursorX, double cursorY) const
{
  if (!_splitContextMenuOpen) {
    return false;
  }

  const float menuHeight = kSplitContextMenuItemHeight * static_cast<float>(kSplitContextMenuItems.size());
  const float x = static_cast<float>(cursorX);
  const float y = static_cast<float>(cursorY);
  return x >= _splitContextMenuX && x <= _splitContextMenuX + kSplitContextMenuWidth && y >= _splitContextMenuY &&
         y <= _splitContextMenuY + menuHeight;
}

void Workspace::SetStage(pxr::UsdStageRefPtr stage)
{
  _stage = std::move(stage);
  if (_playbackState != nullptr) {
    _playbackState->SetStage(_stage);
  }
  _RebuildActivePanels();
}

void Workspace::NotifyStageContentsChanged()
{
  for (ui::Panel* panel : _activePanels) {
    if (panel != nullptr) {
      panel->OnStageContentsChanged();
    }
  }
}

const std::vector<ui::Panel*>& Workspace::GetActivePanels() const
{
  return _activePanels;
}

ui::View& Workspace::GetRootView()
{
  return _viewStructure;
}

const ui::View& Workspace::GetRootView() const
{
  return _viewStructure;
}

pxr::UsdStageRefPtr Workspace::GetStage() const
{
  return _stage;
}

std::array<ui::View*, 2> Workspace::SplitView(double cursorX, double cursorY, ui::SplitDirection direction, float ratio)
{
  ui::View* view = _FindView(cursorX, cursorY);
  if (view == nullptr) {
    return {nullptr, nullptr};
  }

  _ReleaseActivePanelRenderResources();
  const std::array<ui::View*, 2> splitViews = view->Split(direction, ratio);
  if (splitViews[0] == nullptr || splitViews[1] == nullptr) {
    return {nullptr, nullptr};
  }

  _viewStructure.UpdateLayout(_bounds);
  _RebuildActivePanels();
  return splitViews;
}

bool Workspace::CollapseView(double cursorX, double cursorY)
{
  ui::View* view = _FindView(cursorX, cursorY);
  if (view == nullptr) {
    return false;
  }

  _ReleaseActivePanelRenderResources();
  if (!view->CollapseToLeaf()) {
    return false;
  }
  _viewStructure.UpdateLayout(_bounds);
  _RebuildActivePanels();
  return true;
}

bool Workspace::ResizeSplit(double cursorX, double cursorY, float ratio)
{
  ui::View* view = _FindView(cursorX, cursorY);
  if (view == nullptr || !view->SetSplitRatio(ratio)) {
    return false;
  }

  _viewStructure.UpdateLayout(_bounds);
  return true;
}

bool Workspace::SwapViews(double firstCursorX, double firstCursorY, double secondCursorX, double secondCursorY)
{
  ui::View* firstView = _FindView(firstCursorX, firstCursorY);
  ui::View* secondView = _FindView(secondCursorX, secondCursorY);
  if (firstView == nullptr || secondView == nullptr || firstView == secondView) {
    return false;
  }

  _ReleaseActivePanelRenderResources();
  firstView->SwapWith(*secondView);
  _viewStructure.UpdateLayout(_bounds);
  _RebuildActivePanels();
  return true;
}

ui::View* Workspace::_FindView(double cursorX, double cursorY)
{
  return _viewStructure.FindViewAt(cursorX, cursorY);
}

pxr::UsdStageRefPtr Workspace::_CreateDefaultScene()
{
  pxr::UsdStageRefPtr stage = pxr::UsdStage::CreateInMemory();
  pxr::UsdGeomSetStageUpAxis(stage, pxr::UsdGeomTokens->y);
  pxr::UsdGeomXform::Define(stage, pxr::SdfPath("/World"));
  pxr::UsdGeomSphere sphere = pxr::UsdGeomSphere::Define(stage, pxr::SdfPath("/World/Sphere"));
  sphere.GetRadiusAttr().Set(1.0);
  return stage;
}

}  // namespace wolfi::app
