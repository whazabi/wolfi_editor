#pragma once

#include "ui/Panel.h"

namespace wolfi::ui {

class LogPanel : public Panel {
 public:
  using Panel::Panel;

  LogPanel() { _header.label = "Log"; }

  void Draw() override;
};

}  // namespace wolfi::ui
