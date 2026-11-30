#include "ui/button/Button.h"

#include "ui/Panel.h"

#include <GLFW/glfw3.h>

namespace wolfi::ui {

void Button::Draw(Panel& panel) const
{
  constexpr float kBorder = 2.0f;
  constexpr float kTextPadding = 8.0f;
  constexpr float kTextSize = 14.0f;

  // Background
  panel.Draw(x, y, width, height, render::Color{0.18f, 0.20f, 0.26f, 1.0f});

  // Border — highlighted on hover
  const render::Color borderColor = _hovered ? render::Color{0.55f, 0.65f, 0.85f, 1.0f} :
                                               render::Color{0.28f, 0.33f, 0.42f, 1.0f};

  panel.Draw(x, y, width, kBorder, borderColor);                     // top
  panel.Draw(x, y + height - kBorder, width, kBorder, borderColor);  // bottom
  panel.Draw(x, y, kBorder, height, borderColor);                    // left
  panel.Draw(x + width - kBorder, y, kBorder, height, borderColor);  // right

  // Label — icon followed by text, or just one of them
  const float textY = y + (height - kTextSize) * 0.5f;
  constexpr render::Color kTextColor{0.95f, 0.97f, 0.98f, 1.0f};

  const bool hasImage = !label.image.empty();
  if (hasImage) {
    panel.DrawImage(label.image, x + kTextPadding, textY, kTextSize, kTextSize, label.imageTint);
    if (!label.text.empty()) {
      panel.DrawText(label.text, x + kTextPadding + kTextSize + 4.0f, textY, kTextSize, kTextColor);
    }
  }
  else if (!label.icon.empty() && !label.text.empty()) {
    panel.DrawText(label.icon, x + kTextPadding, textY, kTextSize, kTextColor);
    panel.DrawText(label.text, x + kTextPadding + kTextSize + 4.0f, textY, kTextSize, kTextColor);
  }
  else if (!label.icon.empty()) {
    panel.DrawText(label.icon, x + kTextPadding, textY, kTextSize, kTextColor);
  }
  else if (!label.text.empty()) {
    panel.DrawText(label.text, x + kTextPadding, textY, kTextSize, kTextColor);
  }
}

void Button::OnCursorPos(float cursorX, float cursorY)
{
  _hovered = cursorX >= x && cursorX <= x + width && cursorY >= y && cursorY <= y + height;
}

void Button::OnMouseButton(int button, int action)
{
  if (button == GLFW_MOUSE_BUTTON_LEFT && action == GLFW_PRESS && _hovered && onClick) {
    onClick();
  }
}

}  // namespace wolfi::ui
