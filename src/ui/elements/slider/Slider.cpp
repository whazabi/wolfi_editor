#include "ui/elements/slider/Slider.h"

#include "render/DrawCommands.h"
#include "ui/Panel.h"

#include <algorithm>

namespace wolfi::ui {
namespace {

constexpr float kTrackHeight = 6.0f;
constexpr float kKnobWidth = 8.0f;
constexpr float kHitPadding = 4.0f;
constexpr render::Color kTrackColor{0.18f, 0.21f, 0.28f, 1.0f};
constexpr render::Color kTrackDisabled{0.13f, 0.15f, 0.20f, 1.0f};
constexpr render::Color kFillColor{0.34f, 0.52f, 0.80f, 1.0f};
constexpr render::Color kKnobColor{0.80f, 0.88f, 1.0f, 1.0f};
constexpr render::Color kKnobDisabled{0.42f, 0.46f, 0.54f, 1.0f};

}  // namespace

Slider::Slider() : BaseElement(120.0f, 18.0f) {}

void Slider::Draw(Panel& panel) const
{
  const Bounds& bounds = GetBounds();
  const float t = _Fraction();
  const float trackY = bounds.y + (bounds.height - kTrackHeight) * 0.5f;
  const float knobX = bounds.x + bounds.width * t;

  panel.Draw(bounds.x, trackY, bounds.width, kTrackHeight, enabled ? kTrackColor : kTrackDisabled);
  panel.Draw(bounds.x, trackY, bounds.width * t, kTrackHeight, enabled ? kFillColor : kTrackDisabled);
  panel.Draw(std::clamp(knobX - kKnobWidth * 0.5f, bounds.x, bounds.x + std::max(0.0f, bounds.width - kKnobWidth)),
             bounds.y,
             kKnobWidth,
             bounds.height,
             enabled ? kKnobColor : kKnobDisabled);
}

void Slider::OnCursorPos(float cursorX, float cursorY)
{
  BaseElement::OnCursorPos(cursorX, cursorY);
  _cursorX = cursorX;
  if (_dragging) {
    _SetValueFromCursor(cursorX);
  }
}

bool Slider::Contains(float cursorX, float cursorY) const
{
  const Bounds& bounds = GetBounds();
  const Bounds hitArea{bounds.x, bounds.y - kHitPadding, bounds.width, bounds.height + kHitPadding * 2.0f};
  return enabled && hitArea.Contains(cursorX, cursorY);
}

bool Slider::IsDragging() const
{
  return _dragging;
}

void Slider::_OnLeftPress()
{
  if (!enabled) {
    return;
  }
  _dragging = true;
  _SetValueFromCursor(_cursorX);
}

void Slider::_OnLeftRelease()
{
  _dragging = false;
}

float Slider::_Fraction() const
{
  const double range = maximum - minimum;
  if (range <= 0.0) {
    return 0.0f;
  }
  return std::clamp(static_cast<float>((value - minimum) / range), 0.0f, 1.0f);
}

void Slider::_SetValueFromCursor(float cursorX)
{
  if (!enabled) {
    _dragging = false;
    return;
  }

  const Bounds& bounds = GetBounds();
  const float t = bounds.width > 0.0f ? std::clamp((cursorX - bounds.x) / bounds.width, 0.0f, 1.0f) : 0.0f;
  value = minimum + (maximum - minimum) * static_cast<double>(t);
  if (onChange) {
    onChange(value);
  }
}

}  // namespace wolfi::ui
