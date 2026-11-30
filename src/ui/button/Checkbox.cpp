#include "ui/button/Checkbox.h"

#include "ui/Panel.h"

#include <GLFW/glfw3.h>

namespace wolfi::ui {

void Checkbox::Draw(Panel& panel) const
{
  constexpr float kBoxSize = 14.0f;
  constexpr float kBorder = 2.0f;
  constexpr float kTextSize = 14.0f;
  constexpr float kTextGap = 6.0f;

  const float boxY = y + (height - kBoxSize) * 0.5f;
  const render::Color borderColor = _hovered ? render::Color{0.55f, 0.65f, 0.85f, 1.0f} :
                                               render::Color{0.28f, 0.33f, 0.42f, 1.0f};

  panel.Draw(x, boxY, kBoxSize, kBoxSize, render::Color{0.18f, 0.20f, 0.26f, 1.0f});
  panel.Draw(x, boxY, kBoxSize, kBorder, borderColor);
  panel.Draw(x, boxY + kBoxSize - kBorder, kBoxSize, kBorder, borderColor);
  panel.Draw(x, boxY, kBorder, kBoxSize, borderColor);
  panel.Draw(x + kBoxSize - kBorder, boxY, kBorder, kBoxSize, borderColor);

  if (checked) {
    constexpr float kInset = 4.0f;
    panel.Draw(x + kInset,
               boxY + kInset,
               kBoxSize - 2.0f * kInset,
               kBoxSize - 2.0f * kInset,
               render::Color{0.35f, 0.68f, 1.0f, 1.0f});
  }

  if (!text.empty()) {
    panel.DrawText(text,
                   x + kBoxSize + kTextGap,
                   y + (height - kTextSize) * 0.5f,
                   kTextSize,
                   render::Color{0.95f, 0.97f, 0.98f, 1.0f});
  }
}

bool Checkbox::Contains(float cursorX, float cursorY) const
{
  return cursorX >= x && cursorX <= x + width && cursorY >= y && cursorY <= y + height;
}

void Checkbox::OnCursorPos(float cursorX, float cursorY)
{
  _hovered = Contains(cursorX, cursorY);
}

void Checkbox::OnMouseButton(int button, int action)
{
  if (button == GLFW_MOUSE_BUTTON_LEFT && action == GLFW_PRESS && _hovered) {
    checked = !checked;
    if (onToggle) {
      onToggle(checked);
    }
  }
}

}  // namespace wolfi::ui
