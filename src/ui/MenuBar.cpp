#include "ui/MenuBar.h"

#include "logging/Logger.h"
#include "render/DrawCommands.h"

#include <GLFW/glfw3.h>

#include <algorithm>
#include <utility>

namespace wolfi::ui {
namespace {

constexpr float kTextSize = 14.0f;
// No text measuring API is available; approximate the glyph advance of the UI font.
constexpr float kApproxCharWidth = 7.5f;
constexpr float kHeaderPadding = 10.0f;
constexpr float kHeaderStartX = 4.0f;
constexpr float kHeaderInset = 2.0f;
constexpr float kPopupWidth = 180.0f;
constexpr float kItemHeight = 24.0f;
constexpr float kItemTextPadding = 10.0f;
constexpr float kBorder = 2.0f;
constexpr float kBarBorder = 1.0f;

constexpr render::Color kBarBackground{0.15f, 0.18f, 0.23f, 1.0f};
constexpr render::Color kBarBorderColor{0.28f, 0.33f, 0.42f, 1.0f};
constexpr render::Color kHeaderHover{0.22f, 0.26f, 0.33f, 1.0f};
constexpr render::Color kHeaderOpen{0.24f, 0.28f, 0.36f, 1.0f};
constexpr render::Color kPopupBackground{0.13f, 0.15f, 0.20f, 1.0f};
constexpr render::Color kPopupBorder{0.28f, 0.33f, 0.42f, 1.0f};
constexpr render::Color kPopupHover{0.24f, 0.28f, 0.36f, 1.0f};
constexpr render::Color kTextColor{0.95f, 0.97f, 0.98f, 1.0f};

}  // namespace

MenuBar::MenuBar()
  : _menus{
        {"File",
         {{"New", MenuCommand::New},
          {"Open...", MenuCommand::Open},
          {"Import...", MenuCommand::Import},
          {"Save    Ctrl+S", MenuCommand::Save},
          {"Save As...    Ctrl+Shift+S", MenuCommand::SaveAs},
          {"Exit", MenuCommand::Exit}}},
        {"Edit",
         {{"Undo    Ctrl+Z", MenuCommand::Undo},
          {"Redo    Ctrl+Shift+Z", MenuCommand::Redo},
          {"Cut", MenuCommand::Cut},
          {"Copy", MenuCommand::Copy},
          {"Paste", MenuCommand::Paste}}},
        {"Panels",
         {{"Viewport", MenuCommand::ShowViewport},
          {"Log", MenuCommand::ShowLog},
          {"Properties", MenuCommand::ShowProperties},
          {"Stage Graph", MenuCommand::ShowStageGraph},
          {"Material Graph", MenuCommand::ShowMaterialGraph},
          {"Playback", MenuCommand::ShowPlayback}}},
        {"Help",
         {{"Keyboard Shortcuts", MenuCommand::KeyboardShortcuts},
          {"Documentation", MenuCommand::Documentation},
          {"About", MenuCommand::About}}},
    }
{
  _header.label = "Menu Bar";
  _LayoutHeaders();
}

void MenuBar::Bind(MenuCommand command, std::function<void()> callback)
{
  _bindings[static_cast<size_t>(command)] = std::move(callback);
}

void MenuBar::_Execute(const Menu& menu, const MenuItem& item) const
{
  const std::function<void()>& callback = _bindings[static_cast<size_t>(item.command)];
  if (callback) {
    callback();
    return;
  }
  wolfi::logging::Logger::Log("Menu: " + menu.label + " > " + item.label);
}

float MenuBar::GetHeight() const
{
  return kHeight;
}

bool MenuBar::IsOpen() const
{
  return _openMenu >= 0;
}

bool MenuBar::ContainsBar(double cursorX, double cursorY) const
{
  const float localX = ToLocalX(cursorX);
  const float localY = ToLocalY(cursorY);
  return localX >= 0.0f && localX <= GetContentWidth() && localY >= 0.0f && localY < kHeight;
}

bool MenuBar::HandleCursorPos(double cursorX, double cursorY)
{
  _SetCursor(cursorX, cursorY);
  _UpdateHover();
  return IsOpen() || ContainsBar(cursorX, cursorY);
}

bool MenuBar::HandleMouseButton(int button, int action, double cursorX, double cursorY)
{
  _SetCursor(cursorX, cursorY);
  const bool overBar = _localX >= 0.0f && _localY >= 0.0f && _localY < kHeight;

  if (action != GLFW_PRESS) {
    return IsOpen() || overBar;
  }

  _LayoutHeaders();
  const int header = _HeaderAt(_localX, _localY);

  if (IsOpen()) {
    const int item = _ItemAt(_localX, _localY);
    if (button == GLFW_MOUSE_BUTTON_LEFT && item >= 0) {
      const Menu& menu = _menus[static_cast<size_t>(_openMenu)];
      const MenuItem& clicked = menu.items[static_cast<size_t>(item)];
      Close();
      _Execute(menu, clicked);
      return true;
    }
    if (button == GLFW_MOUSE_BUTTON_LEFT && header >= 0 && header != _openMenu) {
      _openMenu = header;
      _UpdateHover();
      return true;
    }
    if (!_PopupContains(_localX, _localY)) {
      Close();
    }
    return true;
  }

  if (button == GLFW_MOUSE_BUTTON_LEFT && header >= 0) {
    _openMenu = header;
    _UpdateHover();
    return true;
  }
  return overBar;
}

void MenuBar::Close()
{
  _openMenu = -1;
  _hoveredItem = -1;
}

void MenuBar::Draw()
{
  _LayoutHeaders();
  const float width = GetContentWidth();

  // Opaque bar strip.
  Panel::Draw(0.0f, 0.0f, width, kHeight, kBarBackground);
  Panel::Draw(0.0f, kHeight - kBarBorder, width, kBarBorder, kBarBorderColor);

  for (size_t index = 0; index < _menus.size(); ++index) {
    const int menuIndex = static_cast<int>(index);
    const Bounds& header = _headers[index];
    const Bounds highlight{header.x, kHeaderInset, header.width, kHeight - kBarBorder - kHeaderInset * 2.0f};
    if (menuIndex == _openMenu) {
      Panel::Draw(highlight, kHeaderOpen);
    }
    else if (menuIndex == _hoveredHeader) {
      Panel::Draw(highlight, kHeaderHover);
    }
    DrawText(_menus[index].label, header.x + kHeaderPadding, (kHeight - kTextSize) * 0.5f, kTextSize, kTextColor);
  }

  if (!IsOpen()) {
    return;
  }

  const Menu& menu = _menus[static_cast<size_t>(_openMenu)];
  const Bounds popup = _PopupBounds();

  Panel::Draw(popup, kPopupBackground);
  for (size_t index = 0; index < menu.items.size(); ++index) {
    const float itemY = popup.y + kItemHeight * static_cast<float>(index);
    if (_hoveredItem == static_cast<int>(index)) {
      Panel::Draw(popup.x, itemY, popup.width, kItemHeight, kPopupHover);
    }
    DrawText(menu.items[index].label,
             popup.x + kItemTextPadding,
             itemY + (kItemHeight - kTextSize) * 0.5f,
             kTextSize,
             kTextColor);
  }

  DrawBorder(popup, kBorder, kPopupBorder);
}

void MenuBar::_SetCursor(double cursorX, double cursorY)
{
  _localX = ToLocalX(cursorX);
  _localY = ToLocalY(cursorY);
}

void MenuBar::_UpdateHover()
{
  _LayoutHeaders();
  _hoveredHeader = _HeaderAt(_localX, _localY);
  // Moving across the bar while a menu is open switches to the hovered menu.
  if (IsOpen() && _hoveredHeader >= 0) {
    _openMenu = _hoveredHeader;
  }
  _hoveredItem = IsOpen() ? _ItemAt(_localX, _localY) : -1;
}

void MenuBar::_LayoutHeaders()
{
  _headers.resize(_menus.size());
  float x = kHeaderStartX;
  for (size_t index = 0; index < _menus.size(); ++index) {
    const float textWidth = kApproxCharWidth * static_cast<float>(_menus[index].label.size());
    _headers[index] = Bounds{x, 0.0f, textWidth + kHeaderPadding * 2.0f, kHeight};
    x += _headers[index].width;
  }
}

int MenuBar::_HeaderAt(float localX, float localY) const
{
  // Right and bottom edges are exclusive so a click on the boundary between adjacent headers hits only one.
  for (size_t index = 0; index < _menus.size() && index < _headers.size(); ++index) {
    const Bounds& header = _headers[index];
    if (localX >= header.x && localX < header.x + header.width && localY >= header.y &&
        localY < header.y + header.height) {
      return static_cast<int>(index);
    }
  }
  return -1;
}

int MenuBar::_ItemAt(float localX, float localY) const
{
  if (!IsOpen() || !_PopupContains(localX, localY)) {
    return -1;
  }
  const Menu& menu = _menus[static_cast<size_t>(_openMenu)];
  if (menu.items.empty()) {
    return -1;
  }
  return std::clamp(
      static_cast<int>((localY - _PopupBounds().y) / kItemHeight), 0, static_cast<int>(menu.items.size()) - 1);
}

bool MenuBar::_PopupContains(float localX, float localY) const
{
  if (!IsOpen() || static_cast<size_t>(_openMenu) >= _headers.size()) {
    return false;
  }
  return _PopupBounds().Contains(localX, localY);
}

Bounds MenuBar::_PopupBounds() const
{
  const Menu& menu = _menus[static_cast<size_t>(_openMenu)];
  const float height = kItemHeight * static_cast<float>(std::max<size_t>(menu.items.size(), 1));
  return {_headers[static_cast<size_t>(_openMenu)].x, kHeight, kPopupWidth, height};
}

}  // namespace wolfi::ui
