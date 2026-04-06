#include "Workspace.h"
#include "render/VulkanContext.h"
#include "ui/LogPanel.h"
#include "ui/PropertiesPanel.h"
#include "ui/Viewport.h"

#include <filesystem>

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

void Workspace::Init(int width, int height)
{
  _viewStructure = ui::View();
  _UpdateLayout(width, height);
  _RebuildActivePanels();

  std::array<ui::View*, 2> splitViews = SplitView(width * 0.5, height * 0.5, ui::SplitDirection::Horizontal, 0.8f);
  if (splitViews[0] != nullptr) {
    splitViews[0]->SetPanelType<ui::Viewport>();
  }
  if (splitViews[1] != nullptr) {
    splitViews[1]->SetPanelType<ui::LogPanel>();
  }

  splitViews = SplitView(width * 0.5, height * 0.5, ui::SplitDirection::Vertical, 0.7f);
  if (splitViews[1] != nullptr) {
    splitViews[1]->SetPanelType<ui::PropertiesPanel>();
  }

  _UpdateLayout(width, height);
  _RebuildActivePanels();

  _vulkanContext.Initialize(_window,
                            kShaderDirectory,
                            kFontPath,
                            static_cast<uint32_t>(framebufferWidth),
                            static_cast<uint32_t>(framebufferHeight));
}

void Workspace::Resize(int width, int height)
{
  _UpdateLayout(width, height);
  _vulkanContext.Resize(static_cast<uint32_t>(framebufferWidth), static_cast<uint32_t>(framebufferHeight));
}

void Workspace::Render()
{
  if (!_vulkanContext.BeginFrame()) {
    return;
  }

  for (ui::Panel* panel : _activePanels) {
    if (panel == nullptr) {
      continue;
    }

    render::Canvas& canvas = panel->EnsureCanvas(_vulkanContext);
    canvas.Reset();
    panel->Draw(canvas);
    _vulkanContext.RenderCanvas(canvas);
  }

  _vulkanContext.BeginCompositePass();
  for (ui::Panel* panel : _activePanels) {
    if (panel == nullptr || panel->GetCanvas() == nullptr) {
      continue;
    }

    _vulkanContext.ComposeCanvas(*panel->GetCanvas(), panel->GetBounds());
  }
  _vulkanContext.EndFrame();
}

void Workspace::ReleaseRenderResources()
{
  for (ui::Panel* panel : _activePanels) {
    if (panel != nullptr) {
      panel->ReleaseCanvas();
    }
  }

  _vulkanContext.Shutdown();
}

void Workspace::_UpdateLayout(int width, int height)
{
  _bounds = ui::PanelBounds{0, 0, width, height};
  _viewStructure.UpdateLayout(_bounds);
}

void Workspace::_RebuildActivePanels()
{
  _activePanels.clear();
  _viewStructure.CollectActivePanels(_activePanels);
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

std::array<ui::View*, 2> Workspace::SplitView(double cursorX, double cursorY, ui::SplitDirection direction, float ratio)
{
  ui::View* view = _FindView(cursorX, cursorY);
  if (view == nullptr) {
    return {nullptr, nullptr};
  }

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
  if (view == nullptr || !view->CollapseToLeaf()) {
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

  firstView->SwapWith(*secondView);
  _viewStructure.UpdateLayout(_bounds);
  _RebuildActivePanels();
  return true;
}

ui::View* Workspace::_FindView(double cursorX, double cursorY)
{
  return _viewStructure.FindViewAt(cursorX, cursorY);
}

}  // namespace wolfi::app
