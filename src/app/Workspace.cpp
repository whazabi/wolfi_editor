#include "Workspace.h"
#include "ui/panels/LogPanel.h"
#include "ui/panels/PropertiesPanel.h"
#include "ui/panels/Viewport.h"

#include <pxr/usd/usdGeom/sphere.h>
#include <pxr/usd/usdGeom/xform.h>

#include <algorithm>
#include <filesystem>
#include <memory>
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

}  // namespace

void Workspace::Init(GLFWwindow* window, uint32_t width, uint32_t height)
{
  _window = window;
  _stage = _CreateDefaultScene();
  _viewStructure = ui::View();
  // Update size of workspace and the layout of the view. Needs to be done everytime the window is resized.
  _UpdateLayout(width, height);
  _RebuildActivePanels();

  std::array<ui::View*, 2> splitViews = SplitView(width * 0.5, height * 0.5, ui::SplitDirection::Horizontal, 0.8f);
  if (splitViews[0] != nullptr) {
    splitViews[0]->SetPanel(std::make_unique<ui::Viewport>());
  }
  if (splitViews[1] != nullptr) {
    splitViews[1]->SetPanel(std::make_unique<ui::LogPanel>());
  }

  splitViews = SplitView(width * 0.5, height * 0.5, ui::SplitDirection::Vertical, 0.7f);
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

  _vulkanDevice.Initialize(_window, kShaderDirectory, kFontPath, width, height);
}

void Workspace::Resize(uint32_t width, uint32_t height)
{
  _UpdateLayout(width, height);
  _vulkanDevice.Resize(width, height);
}

void Workspace::Render()
{
  for (ui::Panel* panel : _activePanels) {
    if (panel != nullptr) {
      panel->EnsureRenderResources(_vulkanDevice);
    }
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
  _vulkanDevice.EndRendering();
  _vulkanDevice.EndFrame();
}

void Workspace::ReleaseRenderResources()
{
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

void Workspace::OnMouseButton(int button, int action)
{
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
    }
  }

  if (_pointerPanel != nullptr) {
    _pointerPanel->OnMouseButton(button, action);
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

void Workspace::_UpdateLayout(uint32_t width, uint32_t height)
{
  _bounds = VkRect2D{{0, 0}, {width, height}};
  _viewStructure.UpdateLayout(_bounds);
}

void Workspace::_ConfigurePanel(ui::Panel& panel)
{
  panel.SetStage(_stage);

  if (auto* viewport = dynamic_cast<ui::Viewport*>(&panel); viewport != nullptr) {
    viewport->onStageLoaded = [this](pxr::UsdStageRefPtr newStage) { SetStage(std::move(newStage)); };
  }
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
  if (!view.SetPanel(std::move(replacement))) {
    return false;
  }

  _viewStructure.UpdateLayout(_bounds);
  _RebuildActivePanels();
  return true;
}

void Workspace::_RebuildActivePanels()
{
  _activePanels.clear();
  _viewStructure.CollectActivePanels(_activePanels);

  for (ui::Panel* panel : _activePanels) {
    if (panel != nullptr) {
      _ConfigurePanel(*panel);
    }
  }
}

void Workspace::_ReleaseActivePanelRenderResources()
{
  std::vector<ui::Panel*> panels;
  _viewStructure.CollectActivePanels(panels);

  for (ui::Panel* panel : panels) {
    if (panel != nullptr) {
      panel->ReleaseRenderResources(_vulkanDevice);
    }
  }
}

void Workspace::SetStage(pxr::UsdStageRefPtr stage)
{
  _stage = std::move(stage);
  _RebuildActivePanels();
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
  pxr::UsdGeomXform::Define(stage, pxr::SdfPath("/World"));
  pxr::UsdGeomSphere sphere = pxr::UsdGeomSphere::Define(stage, pxr::SdfPath("/World/Sphere"));
  sphere.GetRadiusAttr().Set(1.0);
  return stage;
}

}  // namespace wolfi::app
