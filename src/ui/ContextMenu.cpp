#include "ui/ContextMenu.h"

#include "render/DrawCommands.h"
#include "ui/Panel.h"

#include <GLFW/glfw3.h>

#include <algorithm>
#include <utility>

namespace wolfi::ui {

namespace {

constexpr float kWidth = 132.0f;
constexpr float kItemHeight = 26.0f;
constexpr float kBorder = 2.0f;
constexpr float kTextPadding = 10.0f;
constexpr float kTextSize = 14.0f;
constexpr render::Color kBackground{0.13f, 0.15f, 0.20f, 1.0f};
constexpr render::Color kBorderColor{0.28f, 0.33f, 0.42f, 1.0f};
constexpr render::Color kHover{0.24f, 0.28f, 0.36f, 1.0f};
constexpr render::Color kTextColor{0.95f, 0.97f, 0.98f, 1.0f};
constexpr render::Color kDisabledTextColor{0.45f, 0.50f, 0.58f, 1.0f};

}  // namespace

void ContextMenu::Open(std::vector<ContextMenuItem> items, float x, float y, float boundsWidth, float boundsHeight)
{
  _items = std::move(items);
  _open = !_items.empty();
  _hoveredItem = -1;

  const float height = _Height();
  _x = std::clamp(x, 0.0f, std::max(0.0f, boundsWidth - kWidth));
  _y = std::clamp(y, 0.0f, std::max(0.0f, boundsHeight - height));
  OnCursorPos(x, y);
}

void ContextMenu::Close()
{
  _open = false;
  _hoveredItem = -1;
  _items.clear();
}

bool ContextMenu::IsOpen() const
{
  return _open;
}

void ContextMenu::Draw(Panel& panel) const
{
  if (!_open) {
    return;
  }

  const float height = _Height();
  panel.Draw(_x, _y, kWidth, height, kBackground);

  for (std::size_t index = 0; index < _items.size(); ++index) {
    const ContextMenuItem& item = _items[index];
    const float itemY = _y + kItemHeight * static_cast<float>(index);
    if (_hoveredItem == static_cast<int>(index) && item.enabled) {
      panel.Draw(_x, itemY, kWidth, kItemHeight, kHover);
    }

    panel.DrawText(item.label,
                   _x + kTextPadding,
                   itemY + (kItemHeight - kTextSize) * 0.5f,
                   kTextSize,
                   item.enabled ? kTextColor : kDisabledTextColor);
  }

  panel.Draw(_x, _y, kWidth, kBorder, kBorderColor);
  panel.Draw(_x, _y + height - kBorder, kWidth, kBorder, kBorderColor);
  panel.Draw(_x, _y, kBorder, height, kBorderColor);
  panel.Draw(_x + kWidth - kBorder, _y, kBorder, height, kBorderColor);
}

void ContextMenu::OnCursorPos(float cursorX, float cursorY)
{
  _hoveredItem = _open ? _ItemAt(cursorX, cursorY) : -1;
}

bool ContextMenu::OnMouseButton(int button, int action)
{
  if (!_open) {
    return false;
  }
  if (action != GLFW_PRESS) {
    return true;
  }

  if (button == GLFW_MOUSE_BUTTON_LEFT && _hoveredItem >= 0) {
    ContextMenuItem item = _items[static_cast<std::size_t>(_hoveredItem)];
    if (!item.enabled) {
      return true;
    }
    // Close first so the callback may safely reopen a menu or replace the owning panel.
    Close();
    if (item.onSelect) {
      item.onSelect();
    }
    return true;
  }

  Close();
  return true;
}

bool ContextMenu::Contains(float cursorX, float cursorY) const
{
  return _open && cursorX >= _x && cursorX <= _x + kWidth && cursorY >= _y && cursorY <= _y + _Height();
}

int ContextMenu::_ItemAt(float cursorX, float cursorY) const
{
  if (!Contains(cursorX, cursorY)) {
    return -1;
  }

  return std::clamp(static_cast<int>((cursorY - _y) / kItemHeight), 0, static_cast<int>(_items.size()) - 1);
}

float ContextMenu::_Height() const
{
  return kItemHeight * static_cast<float>(_items.size());
}

}  // namespace wolfi::ui
