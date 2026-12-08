#include "ui/elements/button/Button.h"

#include "ui/Panel.h"

namespace wolfi::ui {

Button::Button() : BaseElement(80.0f, 28.0f) {}

void Button::Draw(Panel& panel) const
{
  constexpr float kTextPadding = 8.0f;
  const Bounds& bounds = GetBounds();
  DrawControlFrame(panel, bounds);

  const float iconX = bounds.x + kTextPadding;
  const float labelY = bounds.y + (bounds.height - kLabelSize) * 0.5f;
  const bool hasImage = !label.image.empty();
  const bool hasIcon = !label.icon.empty();
  if (hasImage) {
    panel.DrawImage(label.image, iconX, labelY, kLabelSize, kLabelSize, label.imageTint);
  }
  else if (hasIcon) {
    DrawControlLabel(panel, label.icon, iconX, labelY);
  }
  if (!label.text.empty()) {
    const float labelX = hasImage || hasIcon ? iconX + kLabelSize + 4.0f : iconX;
    DrawControlLabel(panel, label.text, labelX, labelY);
  }
}

void Button::_OnLeftPress()
{
  if (IsHovered() && onClick) {
    onClick();
  }
}

}  // namespace wolfi::ui
