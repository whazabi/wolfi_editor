#pragma once

#include <functional>
#include <string>

namespace wolfi::ui {

class Panel;

class Checkbox {
 public:
  static constexpr float kBoxSize = 14.0f;

  float x = 0.0f;
  float y = 0.0f;
  float width = 60.0f;
  float height = 22.0f;

  std::string text;
  bool checked = false;
  std::function<void(bool)> onToggle;

  void Draw(Panel& panel) const;
  void OnCursorPos(float cursorX, float cursorY);
  void OnMouseButton(int button, int action);
  [[nodiscard]] bool Contains(float cursorX, float cursorY) const;

 private:
  bool _hovered = false;
};

}  // namespace wolfi::ui
