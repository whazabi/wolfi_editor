#pragma once

#include "Panel.h"

#include <memory>
#include <vector>

namespace wolfi::ui {

enum class SplitDirection { Horizontal, Vertical, None };

// This class will recursively store the structure of the views in the window.
class ViewStructure {
 public:
  ViewStructure();
  ~ViewStructure() = default;

  std::vector<Panel*> GetActivePanels();

 private:
  std::unique_ptr<ui::Panel> _panel = nullptr;
  SplitDirection _splitDirection = SplitDirection::None;
  std::unique_ptr<ViewStructure> _firstChild;
  std::unique_ptr<ViewStructure> _secondChild;
};
}  // namespace wolfi::ui
