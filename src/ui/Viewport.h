#pragma once

#include "ui/Panel.h"
#include "ui/button/Button.h"

#include <functional>

namespace wolfi::ui {

class Viewport : public Panel {
 public:
  Viewport();

  std::function<void(pxr::UsdStageRefPtr)> onStageLoaded;

  void Draw() override;
  void OnCursorPos(double x, double y) override;
  void OnMouseButton(int button, int action) override;

 private:
  Button _openButton;
};

}  // namespace wolfi::ui
