#pragma once

#include "geometry/Bounds.h"

namespace wolfi::ui {
class Panel;
}  // namespace wolfi::ui

namespace wolfi::ui::functions {

class PanelSearch;

// Inline search field drawn directly below a panel header. Coordinates are panel-local content units.
class SearchBar {
 public:
  static constexpr float kHeight = 26.0f;

  void Layout(float y, float width);
  void Draw(Panel& panel, const PanelSearch& search) const;
  void OnCursorPos(float cursorX, float cursorY);
  [[nodiscard]] bool Contains(float cursorX, float cursorY) const;
  [[nodiscard]] bool HitClose(float cursorX, float cursorY) const;

 private:
  [[nodiscard]] Bounds _CloseBounds() const;

  float _y = 0.0f;
  float _width = 0.0f;
  bool _closeHovered = false;
};

}  // namespace wolfi::ui::functions
