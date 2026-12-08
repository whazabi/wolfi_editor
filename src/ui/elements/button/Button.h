#pragma once

#include "render/DrawCommands.h"
#include "ui/elements/BaseElement.h"

#include <filesystem>
#include <functional>
#include <string>

namespace wolfi::ui {

struct ButtonLabel {
  std::string icon;            // text glyph(s) drawn in the icon slot (ASCII only)
  std::filesystem::path image; // SVG/PNG drawn in the icon slot; takes precedence over `icon`
  render::Color imageTint{0.95f, 0.97f, 0.98f, 1.0f};
  std::string text;
};

class Button : public BaseElement {
 public:
  Button();

  ButtonLabel label;
  std::function<void()> onClick;

  void Draw(Panel& panel) const override;

 private:
  void _OnLeftPress() override;
};

}  // namespace wolfi::ui
