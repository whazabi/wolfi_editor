#pragma once

#include "ui/elements/BaseElement.h"

#include <functional>

namespace wolfi::ui {

// Horizontal value slider: a track filled up to the current value and a draggable knob.
// Pressing on the track jumps to that value and starts a drag; the drag continues until the left button is
// released, even outside the bounds. Forward the owning panel's cursor and button events to it.
// The owner keeps the slider in sync with its model by setting value before drawing.
class Slider : public BaseElement {
 public:
  Slider();

  double minimum = 0.0;
  double maximum = 1.0;
  double value = 0.0;
  // A disabled slider is drawn dimmed and ignores input.
  bool enabled = true;
  // Called with the new value while the user presses or drags.
  std::function<void(double)> onChange;

  void Draw(Panel& panel) const override;
  void OnCursorPos(float cursorX, float cursorY) override;
  // The hit area extends a little above and below the bounds so the thin track is easy to grab.
  [[nodiscard]] bool Contains(float cursorX, float cursorY) const override;
  [[nodiscard]] bool IsDragging() const;

 private:
  void _OnLeftPress() override;
  void _OnLeftRelease() override;
  // Position of value along the track, 0..1.
  [[nodiscard]] float _Fraction() const;
  void _SetValueFromCursor(float cursorX);

  float _cursorX = 0.0f;
  bool _dragging = false;
};

}  // namespace wolfi::ui
