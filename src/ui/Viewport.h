#pragma once

#include "ui/Panel.h"

namespace wolfi::ui {
class Viewport : public Panel {
 public:
  Viewport()
  {
    _header.label = "Viewport";
  }
};
}  // namespace wolfi::ui
