#pragma once

#include "ui/Panel.h"

#include <array>
#include <cstddef>
#include <functional>
#include <string>
#include <vector>

namespace wolfi::ui {

// Identifies a menu entry independently of its label, so functionality can be bound from outside.
enum class MenuCommand {
  New,
  Open,
  Import,
  Save,
  SaveAs,
  Exit,
  Undo,
  Redo,
  Cut,
  Copy,
  Paste,
  ShowViewport,
  ShowLog,
  ShowProperties,
  ShowStageGraph,
  ShowMaterialGraph,
  ShowPlayback,
  ShowScripting,
  KeyboardShortcuts,
  Documentation,
  About,
  Count
};

// Application menu bar drawn as an opaque strip at the top of the window.
// Its bounds cover the whole window so that open dropdowns can overlap the panels below;
// only the bar strip itself and the open dropdown are painted.
class MenuBar : public Panel {
 public:
  static constexpr float kHeight = 26.0f;  // logical pixels

  // Builds the static menu structure. Entries without a bound command only log their selection.
  MenuBar();

  // Assigns the functionality executed when an entry with the given command is clicked.
  void Bind(MenuCommand command, std::function<void()> callback);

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
  struct MenuItem {
    std::string label;
    MenuCommand command;
  };

  struct Menu {
    std::string label;
    std::vector<MenuItem> items;
  };

  void _Execute(const Menu& menu, const MenuItem& item) const;
  [[nodiscard]] float _Scale() const;
  void _SetCursor(double cursorX, double cursorY);
  void _UpdateHover();
  void _LayoutHeaders();
  [[nodiscard]] int _HeaderAt(float localX, float localY) const;
  [[nodiscard]] int _ItemAt(float localX, float localY) const;
  [[nodiscard]] bool _PopupContains(float localX, float localY) const;

  std::array<std::function<void()>, static_cast<size_t>(MenuCommand::Count)> _bindings;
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
