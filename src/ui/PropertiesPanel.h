#pragma once

#include "Panel.h"

namespace wolfi::ui {
class PropertiesPanel : public Panel {
 public:
  PropertiesPanel()
  {
    _header.label = "Properties";
  }
};
}  // namespace wolfi::ui
