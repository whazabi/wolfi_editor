#pragma once

#include "render/Canvas.h"

#include <functional>
#include <string>

namespace wolfi::ui {

struct ButtonLabel {
  std::string icon;
  std::string text;
};

class Button {
 public:
  float x = 0.0f;
  float y = 0.0f;
  float width = 80.0f;
  float height = 28.0f;

  ButtonLabel label;
  std::function<void()> onClick;

  void Draw(render::Canvas& canvas) const;
  void OnCursorPos(float cursorX, float cursorY);
  void OnMouseButton(int button, int action);

 private:
  bool _hovered = false;
};

}  // namespace wolfi::ui
