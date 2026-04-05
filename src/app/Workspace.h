#pragma once

#include "ui/Panel.h"
#include "ui/View.h"

#include <vector>

namespace wolfi::app {
class Workspace {
 public:
  Workspace() = default;
  ~Workspace() = default;

  void Init(int width = 0, int height = 0);

  [[nodiscard]] const std::vector<ui::Panel*>& GetActivePanels() const;
  [[nodiscard]] ui::View& GetRootView();
  [[nodiscard]] const ui::View& GetRootView() const;

  bool SplitView(const std::vector<ui::ViewChildSlot>& path, ui::SplitDirection direction, float ratio = 0.5f);
  bool CollapseView(const std::vector<ui::ViewChildSlot>& path);
  bool ResizeSplit(const std::vector<ui::ViewChildSlot>& path, float ratio);
  bool SwapViews(const std::vector<ui::ViewChildSlot>& firstPath, const std::vector<ui::ViewChildSlot>& secondPath);

 private:
  void _UpdateLayout(int width, int height);
  void _RebuildActivePanels();
  [[nodiscard]] ui::View* _FindView(const std::vector<ui::ViewChildSlot>& path);
  [[nodiscard]] const ui::View* _FindView(const std::vector<ui::ViewChildSlot>& path) const;

  std::vector<ui::Panel*> _activePanels;
  ui::PanelBounds _bounds{};
  ui::View _viewStructure;
};
}  // namespace wolfi::app
