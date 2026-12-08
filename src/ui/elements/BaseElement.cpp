#include "ui/elements/BaseElement.h"

#include "ui/Panel.h"

#include <GLFW/glfw3.h>

namespace wolfi::ui {

BaseElement::BaseElement(float width, float height) : _bounds{0.0f, 0.0f, width, height} {}

void BaseElement::SetBounds(Bounds bounds)
{
  _bounds = bounds;
}

void BaseElement::SetPosition(float x, float y)
{
  _bounds.x = x;
  _bounds.y = y;
}

void BaseElement::SetSize(float width, float height)
{
  _bounds.width = width;
  _bounds.height = height;
}

const Bounds& BaseElement::GetBounds() const
{
  return _bounds;
}

bool BaseElement::Contains(float cursorX, float cursorY) const
{
  return _bounds.Contains(cursorX, cursorY);
}

void BaseElement::OnCursorPos(float cursorX, float cursorY)
{
  _hovered = _bounds.Contains(cursorX, cursorY);
}

void BaseElement::OnMouseButton(int button, int action)
{
  if (button != GLFW_MOUSE_BUTTON_LEFT) {
    return;
  }
  if (action == GLFW_PRESS) {
    _OnLeftPress();
  }
  else if (action == GLFW_RELEASE) {
    _OnLeftRelease();
  }
}

bool BaseElement::IsHovered() const
{
  return _hovered;
}

void BaseElement::DrawControlFrame(Panel& panel, const Bounds& bounds) const
{
  panel.Draw(bounds, render::Color{0.18f, 0.20f, 0.26f, 1.0f});
  DrawControlBorder(panel, bounds, IsHovered());
}

void BaseElement::DrawControlBorder(Panel& panel, const Bounds& bounds, bool highlighted)
{
  constexpr float kBorder = 2.0f;
  const render::Color color = highlighted ? render::Color{0.55f, 0.65f, 0.85f, 1.0f} :
                                            render::Color{0.28f, 0.33f, 0.42f, 1.0f};
  panel.DrawBorder(bounds, kBorder, color);
}

void BaseElement::DrawControlLabel(Panel& panel, std::string_view text, float x, float y)
{
  panel.DrawText(text, x, y, kLabelSize, render::Color{0.95f, 0.97f, 0.98f, 1.0f});
}

}  // namespace wolfi::ui
