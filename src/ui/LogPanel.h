#pragma once

#include "ui/Panel.h"

namespace wolfi::ui {

class LogPanel : public Panel {
 public:
  using Panel::Panel;

  void Draw(render::Canvas& canvas) const override;
};

}  // namespace wolfi::ui
