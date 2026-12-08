#include "ui/elements/button/DropdownButton.h"

#include "render/DrawCommands.h"
#include "ui/Panel.h"

#include <algorithm>

namespace wolfi::ui {
namespace {

constexpr float kTextPadding = 8.0f;
constexpr render::Color kPopupBackground{0.13f, 0.15f, 0.20f, 1.0f};
constexpr render::Color kPopupHover{0.24f, 0.28f, 0.36f, 1.0f};

}  // namespace

void DropdownButton::Draw(Panel& panel) const
{
  Button::Draw(panel);

  if (!_open) {
    return;
  }

  const Bounds popup = _PopupBounds();
  const float optionHeight = GetBounds().height;
  const size_t optionCount = std::max<size_t>(options.size(), 1);
  panel.Draw(popup.x, popup.y, popup.width, popup.height, kPopupBackground);

  for (size_t index = 0; index < optionCount; ++index) {
    const float optionY = popup.y + optionHeight * static_cast<float>(index);
    if (!options.empty() && _hoveredOption == static_cast<int>(index)) {
      panel.Draw(popup.x, optionY, popup.width, optionHeight, kPopupHover);
    }

    const std::string_view text = options.empty() ? std::string_view("No renderers") : options[index];
    DrawControlLabel(panel, text, popup.x + kTextPadding, optionY + (optionHeight - kLabelSize) * 0.5f);
  }

  DrawControlBorder(panel, popup);
}

void DropdownButton::OnCursorPos(float cursorX, float cursorY)
{
  Button::OnCursorPos(cursorX, cursorY);
  _hoveredOption = _open ? _OptionIndexAt(cursorX, cursorY) : -1;
}

void DropdownButton::_OnLeftPress()
{
  if (_open && _hoveredOption >= 0) {
    const int selectedOption = _hoveredOption;
    _open = false;
    _hoveredOption = -1;
    if (onSelect) {
      onSelect(selectedOption);
    }
    return;
  }

  if (IsHovered()) {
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

bool DropdownButton::Contains(float cursorX, float cursorY) const
{
  return Button::Contains(cursorX, cursorY) || (_open && _OptionIndexAt(cursorX, cursorY) >= 0);
}

int DropdownButton::_OptionIndexAt(float cursorX, float cursorY) const
{
  const float optionHeight = GetBounds().height;
  if (options.empty() || optionHeight <= 0.0f) {
    return -1;
  }

  const Bounds popup = _PopupBounds();
  if (!popup.Contains(cursorX, cursorY)) {
    return -1;
  }

  return std::clamp(static_cast<int>((cursorY - popup.y) / optionHeight), 0, static_cast<int>(options.size()) - 1);
}

Bounds DropdownButton::_PopupBounds() const
{
  const Bounds& bounds = GetBounds();
  const size_t optionCount = std::max<size_t>(options.size(), 1);
  return {bounds.x, bounds.y + bounds.height, bounds.width, bounds.height * static_cast<float>(optionCount)};
}

}  // namespace wolfi::ui
