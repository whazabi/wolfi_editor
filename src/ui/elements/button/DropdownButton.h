#pragma once

#include "ui/elements/button/Button.h"

#include <functional>
#include <string>
#include <vector>

namespace wolfi::ui {

class DropdownButton : public Button {
 public:
  std::vector<std::string> options;
  std::function<void(int)> onSelect;

  void Draw(Panel& panel) const override;
  void OnCursorPos(float cursorX, float cursorY) override;
  [[nodiscard]] bool Contains(float cursorX, float cursorY) const override;
  [[nodiscard]] bool IsOpen() const;

 private:
  void _OnLeftPress() override;
  [[nodiscard]] int _OptionIndexAt(float cursorX, float cursorY) const;
  [[nodiscard]] Bounds _PopupBounds() const;

  bool _open = false;
  int _hoveredOption = -1;
};

}  // namespace wolfi::ui
