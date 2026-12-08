#pragma once

#include "ui/Panel.h"

#include <memory>
#include <string_view>
#include <vector>

namespace wolfi::ui {

struct PanelTypeOption {
  PanelType type;
  std::string_view label;
};

// The only place that knows every concrete panel type. Panel and Workspace create panels through it,
// so neither depends on a specific panel.

// Panel types offered in the panel header dropdown, in display order.
[[nodiscard]] const std::vector<PanelTypeOption>& GetAvailablePanelTypes();

// Creates a new panel of the given type; nullptr for an unknown type.
[[nodiscard]] std::unique_ptr<Panel> CreatePanel(PanelType type);

}  // namespace wolfi::ui
