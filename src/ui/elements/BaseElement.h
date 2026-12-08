#pragma once

#include "geometry/Bounds.h"

#include <string_view>

namespace wolfi::ui {

class Panel;

class BaseElement {
 public:
  virtual ~BaseElement() = default;

  void SetBounds(Bounds bounds);
  void SetPosition(float x, float y);
  void SetSize(float width, float height);
  [[nodiscard]] const Bounds& GetBounds() const;
  [[nodiscard]] virtual bool Contains(float cursorX, float cursorY) const;

  virtual void Draw(Panel& panel) const = 0;
  virtual void OnCursorPos(float cursorX, float cursorY);
  void OnMouseButton(int button, int action);

 protected:
  static constexpr float kLabelSize = 14.0f;

  BaseElement(float width, float height);
  [[nodiscard]] bool IsHovered() const;
  void DrawControlFrame(Panel& panel, const Bounds& bounds) const;
  static void DrawControlBorder(Panel& panel, const Bounds& bounds, bool highlighted = false);
  static void DrawControlLabel(Panel& panel, std::string_view text, float x, float y);

 private:
  virtual void _OnLeftPress() = 0;
  // Optional: elements that track a drag (e.g. Slider) end it here.
  virtual void _OnLeftRelease() {}

  Bounds _bounds;
  bool _hovered = false;
};

}  // namespace wolfi::ui
