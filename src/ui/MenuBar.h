#pragma once

#include "ui/Panel.h"

#include <functional>
#include <string>
#include <vector>

namespace wolfi::ui {

struct MenuItem {
  std::string label;
  std::function<void()> onClick;
};

struct Menu {
  std::string label;
  std::vector<MenuItem> items;
};

// Application menu bar drawn as an opaque strip at the top of the window.
// Its bounds cover the whole window so that open dropdowns can overlap the panels below;
// only the bar strip itself and the open dropdown are painted.
class MenuBar : public Panel {
 public:
  static constexpr float kHeight = 26.0f;  // logical pixels

  MenuBar();

  Menu& AddMenu(std::string label);

  [[nodiscard]] float GetHeight() const;
  [[nodiscard]] bool IsOpen() const;
  // Cursor coordinates are framebuffer pixels.
  [[nodiscard]] bool ContainsBar(double cursorX, double cursorY) const;

  // Returns true when the event was consumed by the menu bar.
  bool HandleCursorPos(double cursorX, double cursorY);
  // Cursor coordinates are framebuffer pixels. Returns true when consumed.
  bool HandleMouseButton(int button, int action, double cursorX, double cursorY);
  void Close();

  void Draw() override;

 private:
  [[nodiscard]] float _Scale() const;
  void _SetCursor(double cursorX, double cursorY);
  void _UpdateHover();
  void _LayoutHeaders();
  [[nodiscard]] int _HeaderAt(float localX, float localY) const;
  [[nodiscard]] int _ItemAt(float localX, float localY) const;
  [[nodiscard]] bool _PopupContains(float localX, float localY) const;

  std::vector<Menu> _menus;
  std::vector<float> _headerX;
  std::vector<float> _headerWidth;
  int _openMenu = -1;
  int _hoveredHeader = -1;
  int _hoveredItem = -1;
  float _localX = -1.0f;
  float _localY = -1.0f;
};

}  // namespace wolfi::ui
