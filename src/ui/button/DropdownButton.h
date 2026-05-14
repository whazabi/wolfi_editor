#pragma once

#include "ui/button/Button.h"

#include <functional>
#include <string>
#include <vector>

namespace wolfi::ui {

class DropdownButton : public Button {
 public:
  std::vector<std::string> options;
  std::function<void(int)> onSelect;

  void Draw(render::Canvas& canvas) const;
  void OnCursorPos(float cursorX, float cursorY);
  void OnMouseButton(int button, int action);
  [[nodiscard]] bool IsOpen() const;

 private:
  [[nodiscard]] int _OptionIndexAt(float cursorX, float cursorY) const;
  [[nodiscard]] bool _ContainsButton(float cursorX, float cursorY) const;

  bool _open = false;
  bool _buttonHovered = false;
  int _hoveredOption = -1;
};

}  // namespace wolfi::ui
