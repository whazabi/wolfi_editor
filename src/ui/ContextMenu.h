#pragma once

#include "geometry/Bounds.h"

#include <functional>
#include <string>
#include <vector>

namespace wolfi::ui {

class Panel;

struct ContextMenuItem {
  std::string label;
  std::function<void()> onSelect;
  bool enabled = true;
};

// Generic right-click popup menu. Coordinates are content units of the panel it is drawn into.
class ContextMenu {
 public:
  // Opens at (x, y), clamped so the menu stays inside a boundsWidth x boundsHeight area.
  void Open(std::vector<ContextMenuItem> items, float x, float y, float boundsWidth, float boundsHeight);
  void Close();
  [[nodiscard]] bool IsOpen() const;

  void Draw(Panel& panel) const;
  void OnCursorPos(float cursorX, float cursorY);
  // Left press on an item closes the menu and then runs the item. A press anywhere else closes the menu.
  // Returns true while the menu consumes the event (always, if it was open).
  bool OnMouseButton(int button, int action);
  [[nodiscard]] bool Contains(float cursorX, float cursorY) const;

 private:
  [[nodiscard]] int _ItemAt(float cursorX, float cursorY) const;
  [[nodiscard]] float _Height() const;
  [[nodiscard]] Bounds _Bounds() const;

  std::vector<ContextMenuItem> _items;
  float _x = 0.0f;
  float _y = 0.0f;
  int _hoveredItem = -1;
  bool _open = false;
};

}  // namespace wolfi::ui
