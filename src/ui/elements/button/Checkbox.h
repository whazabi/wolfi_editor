#pragma once

#include "ui/elements/BaseElement.h"

#include <functional>
#include <string>

namespace wolfi::ui {

class Checkbox : public BaseElement {
 public:
  Checkbox();

  std::string text;
  bool checked = false;
  std::function<void(bool)> onToggle;

  void Draw(Panel& panel) const override;
  [[nodiscard]] Bounds GetBoxBounds() const;

 private:
  void _OnLeftPress() override;
};

}  // namespace wolfi::ui
