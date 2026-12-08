#include "ui/elements/button/Checkbox.h"

#include "ui/Panel.h"

namespace wolfi::ui {

Checkbox::Checkbox() : BaseElement(60.0f, 22.0f) {}

Bounds Checkbox::GetBoxBounds() const
{
  constexpr float kBoxSize = 14.0f;
  const Bounds& bounds = GetBounds();
  return {bounds.x, bounds.y + (bounds.height - kBoxSize) * 0.5f, kBoxSize, kBoxSize};
}

void Checkbox::Draw(Panel& panel) const
{
  constexpr float kTextGap = 6.0f;
  const Bounds box = GetBoxBounds();
  DrawControlFrame(panel, box);

  if (checked) {
    constexpr float kInset = 4.0f;
    panel.Draw(box.x + kInset,
               box.y + kInset,
               box.width - 2.0f * kInset,
               box.height - 2.0f * kInset,
               render::Color{0.35f, 0.68f, 1.0f, 1.0f});
  }

  if (!text.empty()) {
    const Bounds& bounds = GetBounds();
    const float labelY = bounds.y + (bounds.height - kLabelSize) * 0.5f;
    DrawControlLabel(panel, text, box.x + box.width + kTextGap, labelY);
  }
}

void Checkbox::_OnLeftPress()
{
  if (IsHovered()) {
    checked = !checked;
    if (onToggle) {
      onToggle(checked);
    }
  }
}

}  // namespace wolfi::ui
