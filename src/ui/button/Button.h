#pragma once

#include "render/DrawCommands.h"

#include <filesystem>
#include <functional>
#include <string>

namespace wolfi::ui {

class Panel;

struct ButtonLabel {
  std::string icon;            // text glyph(s) drawn in the icon slot (ASCII only)
  std::filesystem::path image; // SVG/PNG drawn in the icon slot; takes precedence over `icon`
  render::Color imageTint{0.95f, 0.97f, 0.98f, 1.0f};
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

  void Draw(Panel& panel) const;
  void OnCursorPos(float cursorX, float cursorY);
  void OnMouseButton(int button, int action);

 private:
  bool _hovered = false;
};

}  // namespace wolfi::ui
