#pragma once

#include "ui/Panel.h"
#include "ui/ViewStructure.h"

#include <vector>

namespace wolfi::app {
class Workspace {
 public:
  Workspace() = default;
  ~Workspace() = default;

  void Init(int width = 0, int height = 0);

 private:
  std::vector<ui::Panel> _activePanels;
  ui::ViewStructure _viewStructure;
};
}  // namespace wolfi::app
