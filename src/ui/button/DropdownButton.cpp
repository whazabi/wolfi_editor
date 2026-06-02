#include "ui/button/DropdownButton.h"

#include "render/DrawCommands.h"
#include "ui/Panel.h"

#include <GLFW/glfw3.h>

#include <algorithm>

namespace wolfi::ui {
namespace {

constexpr float kBorder = 2.0f;
constexpr float kTextPadding = 8.0f;
constexpr float kTextSize = 14.0f;
constexpr render::Color kPopupBackground{0.13f, 0.15f, 0.20f, 1.0f};
constexpr render::Color kPopupBorder{0.28f, 0.33f, 0.42f, 1.0f};
constexpr render::Color kPopupHover{0.24f, 0.28f, 0.36f, 1.0f};
constexpr render::Color kTextColor{0.95f, 0.97f, 0.98f, 1.0f};

}  // namespace

void DropdownButton::Draw(Panel& panel) const
{
  Button::Draw(panel);

  if (!_open) {
    return;
  }

  const float popupY = y + height;
  const size_t optionCount = std::max<size_t>(options.size(), 1);
  const float popupHeight = height * static_cast<float>(optionCount);
  panel.Draw(x, popupY, width, popupHeight, kPopupBackground);

  for (size_t index = 0; index < optionCount; ++index) {
    const float optionY = popupY + height * static_cast<float>(index);
    if (!options.empty() && _hoveredOption == static_cast<int>(index)) {
      panel.Draw(x, optionY, width, height, kPopupHover);
    }

    const std::string& text = options.empty() ? std::string("No renderers") : options[index];
    panel.DrawText(text, x + kTextPadding, optionY + (height - kTextSize) * 0.5f, kTextSize, kTextColor);
  }

  panel.Draw(x, popupY, width, kBorder, kPopupBorder);
  panel.Draw(x, popupY + popupHeight - kBorder, width, kBorder, kPopupBorder);
  panel.Draw(x, popupY, kBorder, popupHeight, kPopupBorder);
  panel.Draw(x + width - kBorder, popupY, kBorder, popupHeight, kPopupBorder);
}

void DropdownButton::OnCursorPos(float cursorX, float cursorY)
{
  Button::OnCursorPos(cursorX, cursorY);
  _buttonHovered = _ContainsButton(cursorX, cursorY);
  _hoveredOption = _open ? _OptionIndexAt(cursorX, cursorY) : -1;
}

void DropdownButton::OnMouseButton(int button, int action)
{
  if (button != GLFW_MOUSE_BUTTON_LEFT || action != GLFW_PRESS) {
    return;
  }

  if (_open && _hoveredOption >= 0) {
    const int selectedOption = _hoveredOption;
    _open = false;
    _hoveredOption = -1;
    if (onSelect) {
      onSelect(selectedOption);
    }
    return;
  }

  if (_buttonHovered) {
    _open = !_open;
    return;
  }

  _open = false;
  _hoveredOption = -1;
}

bool DropdownButton::IsOpen() const
{
  return _open;
}

int DropdownButton::_OptionIndexAt(float cursorX, float cursorY) const
{
  if (options.empty()) {
    return -1;
  }

  const float popupY = y + height;
  const float popupHeight = height * static_cast<float>(options.size());
  if (cursorX < x || cursorX > x + width || cursorY < popupY || cursorY > popupY + popupHeight) {
    return -1;
  }

  return std::clamp(static_cast<int>((cursorY - popupY) / height), 0, static_cast<int>(options.size()) - 1);
}

bool DropdownButton::_ContainsButton(float cursorX, float cursorY) const
{
  return cursorX >= x && cursorX <= x + width && cursorY >= y && cursorY <= y + height;
}

}  // namespace wolfi::ui
