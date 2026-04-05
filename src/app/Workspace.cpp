#include "Workspace.h"

namespace wolfi::app {

void Workspace::Init(int width, int height)
{
  _viewStructure = std::move(ui::View());
  _UpdateLayout(width, height);
  _RebuildActivePanels();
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

bool Workspace::SplitView(const std::vector<ui::ViewChildSlot>& path, ui::SplitDirection direction, float ratio)
{
  ui::View* view = _FindView(path);
  if (view == nullptr || !view->Split(direction, ratio)) {
    return false;
  }

  _viewStructure.UpdateLayout(_bounds);
  _RebuildActivePanels();
  return true;
}

bool Workspace::CollapseView(const std::vector<ui::ViewChildSlot>& path)
{
  ui::View* view = _FindView(path);
  if (view == nullptr || !view->CollapseToLeaf()) {
    return false;
  }

  _viewStructure.UpdateLayout(_bounds);
  _RebuildActivePanels();
  return true;
}

bool Workspace::ResizeSplit(const std::vector<ui::ViewChildSlot>& path, float ratio)
{
  ui::View* view = _FindView(path);
  if (view == nullptr || !view->SetSplitRatio(ratio)) {
    return false;
  }

  _viewStructure.UpdateLayout(_bounds);
  return true;
}

bool Workspace::SwapViews(const std::vector<ui::ViewChildSlot>& firstPath,
                          const std::vector<ui::ViewChildSlot>& secondPath)
{
  ui::View* firstView = _FindView(firstPath);
  ui::View* secondView = _FindView(secondPath);
  if (firstView == nullptr || secondView == nullptr || firstView == secondView) {
    return false;
  }

  firstView->SwapWith(*secondView);
  _viewStructure.UpdateLayout(_bounds);
  _RebuildActivePanels();
  return true;
}

ui::View* Workspace::_FindView(const std::vector<ui::ViewChildSlot>& path)
{
  ui::View* current = &_viewStructure;

  for (ui::ViewChildSlot slot : path) {
    if (current == nullptr) {
      return nullptr;
    }

    current = current->GetChild(slot);
  }

  return current;
}

const ui::View* Workspace::_FindView(const std::vector<ui::ViewChildSlot>& path) const
{
  const ui::View* current = &_viewStructure;

  for (ui::ViewChildSlot slot : path) {
    if (current == nullptr) {
      return nullptr;
    }

    current = current->GetChild(slot);
  }

  return current;
}

}  // namespace wolfi::app
