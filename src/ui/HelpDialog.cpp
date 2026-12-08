#include "ui/HelpDialog.h"

#include "app/BuildInfo.h"
#include "render/DrawCommands.h"
#include "ui/Icons.h"
#include "ui/KeyboardShortcuts.h"
#include "ui/Panel.h"

#include <GLFW/glfw3.h>

#include <algorithm>
#include <string>
#include <string_view>

namespace wolfi::ui {

namespace {

constexpr float kShortcutsWidth = 560.0f;
constexpr float kMargin = 24.0f;
constexpr float kTitleHeight = 32.0f;
constexpr float kColumnHeaderHeight = 24.0f;
constexpr float kSectionHeight = 26.0f;
constexpr float kRowHeight = 22.0f;
constexpr float kBottomPadding = 8.0f;
constexpr float kBorder = 2.0f;
constexpr float kTextPadding = 12.0f;
constexpr float kRowIndent = 12.0f;
constexpr float kTitleTextSize = 15.0f;
constexpr float kTextSize = 14.0f;
// Fraction of the dialog width at which the Shortcut column starts.
constexpr float kShortcutColumn = 0.58f;
constexpr float kCloseSize = 24.0f;
constexpr float kScrollStep = 40.0f;
constexpr float kScrollbarWidth = 4.0f;

constexpr float kAboutWidth = 320.0f;
constexpr float kAboutIconSize = 112.0f;
constexpr float kAboutPadding = 20.0f;
constexpr float kAboutRowHeight = 24.0f;
constexpr float kAboutRowGap = 8.0f;
constexpr float kAboutNameTextSize = 20.0f;
constexpr float kAboutBodyHeight = kAboutIconSize + 2.0f * (kAboutPadding + kAboutRowHeight + kAboutRowGap);
constexpr std::string_view kCopyright = "\xC2\xA9 2026 by Whazabi";

constexpr render::Color kBackdrop{0.0f, 0.0f, 0.0f, 0.45f};
constexpr render::Color kBackground{0.13f, 0.15f, 0.20f, 1.0f};
constexpr render::Color kTitleBackground{0.15f, 0.18f, 0.23f, 1.0f};
constexpr render::Color kSectionBackground{0.19f, 0.23f, 0.30f, 1.0f};
constexpr render::Color kStripeBackground{0.15f, 0.17f, 0.22f, 1.0f};
constexpr render::Color kBorderColor{0.28f, 0.33f, 0.42f, 1.0f};
constexpr render::Color kHover{0.24f, 0.28f, 0.36f, 1.0f};
constexpr render::Color kTextColor{0.95f, 0.97f, 0.98f, 1.0f};
constexpr render::Color kDimTextColor{0.62f, 0.67f, 0.75f, 1.0f};
constexpr render::Color kScrollbarColor{0.40f, 0.46f, 0.56f, 1.0f};

float ShortcutsContentHeight()
{
  float height = 0.0f;
  for (const ShortcutSection& section : GetKeyboardShortcuts()) {
    height += kSectionHeight + kRowHeight * static_cast<float>(section.entries.size());
  }
  return height;
}

float CenteredTextY(float rowY, float rowHeight, float textSize)
{
  return rowY + (rowHeight - textSize) * 0.5f;
}

}  // namespace

void HelpDialog::Open(Page page, float boundsWidth, float boundsHeight)
{
  _page = page;
  _open = true;
  _scroll = 0.0f;
  _closeHovered = false;
  SetBounds(boundsWidth, boundsHeight);
}

void HelpDialog::Close()
{
  _open = false;
  _closeHovered = false;
}

bool HelpDialog::IsOpen() const
{
  return _open;
}

void HelpDialog::SetBounds(float boundsWidth, float boundsHeight)
{
  _boundsWidth = boundsWidth;
  _boundsHeight = boundsHeight;

  const bool about = _page == Page::About;
  const float bodyHeight = about ? kAboutBodyHeight : kColumnHeaderHeight + ShortcutsContentHeight() + kBottomPadding;
  const float fullHeight = kTitleHeight + bodyHeight;
  const float fullWidth = about ? kAboutWidth : kShortcutsWidth;
  _width = std::max(0.0f, std::min(fullWidth, boundsWidth - kMargin * 2.0f));
  _height = std::max(0.0f, std::min(fullHeight, boundsHeight - kMargin * 2.0f));
  _x = std::max(0.0f, (boundsWidth - _width) * 0.5f);
  _y = std::max(0.0f, (boundsHeight - _height) * 0.5f);
  if (!about) {
    _scroll = std::clamp(_scroll, 0.0f, _MaxScroll());
  }
  _closeHovered = _open && _OverCloseButton(_cursorX, _cursorY);
}

void HelpDialog::Draw(Panel& panel) const
{
  if (!_open) {
    return;
  }

  panel.Draw(0.0f, 0.0f, _boundsWidth, _boundsHeight, kBackdrop);
  if (_width < kCloseSize + kTextPadding || _height < kTitleHeight) {
    return;
  }
  const Bounds dialog = _Bounds();
  panel.Draw(dialog, kBackground);

  // Title bar with close button.
  panel.Draw(_x, _y, _width, kTitleHeight, kTitleBackground);
  panel.DrawText(_page == Page::About ? "About" : "Keyboard Shortcuts",
                 _x + kTextPadding,
                 CenteredTextY(_y, kTitleHeight, kTitleTextSize),
                 kTitleTextSize,
                 kTextColor);
  const Bounds close = _CloseBounds();
  if (_closeHovered) {
    panel.Draw(close, kHover);
  }
  panel.DrawText("X", close.x + 8.0f, CenteredTextY(close.y, close.height, kTextSize), kTextSize, kTextColor);

  if (_page == Page::About) {
    _DrawAbout(panel);
  }
  else {
    _DrawShortcuts(panel);
  }
  panel.DrawBorder(dialog, kBorder, kBorderColor);
}

void HelpDialog::_DrawAbout(Panel& panel) const
{
  static const std::string nameAndVersion = std::string(app::kEditorName) + ' ' + app::kEditorVersion;
  static const auto iconPath = IconPath("app_icon.svg");
  const float contentWidth = _width - 2.0f * kTextPadding;
  const float bodyHeight = _height - kTitleHeight;
  const float scale = std::min({1.0f, contentWidth / kAboutIconSize, bodyHeight / kAboutBodyHeight});
  if (scale <= 0.0f) {
    return;
  }

  const float centerX = _x + _width * 0.5f;
  const float contentY = _y + kTitleHeight + (bodyHeight - kAboutBodyHeight * scale) * 0.5f;
  const float iconY = contentY + kAboutPadding * scale;
  const float iconSize = kAboutIconSize * scale;
  panel.DrawImage(iconPath, centerX - iconSize * 0.5f, iconY, iconSize, iconSize);

  const auto drawCentered = [&](std::string_view text, float rowY, float textSize, const render::Color& color) {
    const float rowHeight = kAboutRowHeight * scale;
    textSize *= scale;
    float width = panel.MeasureTextWidth(text, textSize);
    if (width > contentWidth) {
      textSize *= contentWidth / width;
      width = contentWidth;
    }
    panel.DrawText(text, centerX - width * 0.5f, CenteredTextY(rowY, rowHeight, textSize), textSize, color);
  };
  const float nameY = iconY + iconSize + kAboutRowGap * scale;
  drawCentered(nameAndVersion, nameY, kAboutNameTextSize, kTextColor);
  const float copyrightY = nameY + (kAboutRowHeight + kAboutRowGap) * scale;
  drawCentered(kCopyright, copyrightY, kTextSize, kDimTextColor);
}

void HelpDialog::_DrawShortcuts(Panel& panel) const
{
  // Column headers.
  const float actionX = _x + kTextPadding;
  const float shortcutX = _x + _width * kShortcutColumn;
  const float headerY = _y + kTitleHeight;
  panel.DrawText("Action", actionX, CenteredTextY(headerY, kColumnHeaderHeight, kTextSize), kTextSize, kDimTextColor);
  panel.DrawText(
      "Shortcut", shortcutX, CenteredTextY(headerY, kColumnHeaderHeight, kTextSize), kTextSize, kDimTextColor);
  panel.Draw(_x, headerY + kColumnHeaderHeight - 1.0f, _width, 1.0f, kBorderColor);

  // Table body. Rows are only drawn when they lie fully inside the body, as there is no clipping.
  const float bodyTop = _BodyTop();
  const float bodyBottom = bodyTop + _BodyHeight();
  const auto visible = [&](float rowY, float rowHeight) { return rowY >= bodyTop && rowY + rowHeight <= bodyBottom; };

  float rowY = bodyTop - _scroll;
  for (const ShortcutSection& section : GetKeyboardShortcuts()) {
    if (visible(rowY, kSectionHeight)) {
      panel.Draw(_x, rowY, _width, kSectionHeight, kSectionBackground);
      panel.DrawText(section.title, actionX, CenteredTextY(rowY, kSectionHeight, kTextSize), kTextSize, kTextColor);
    }
    rowY += kSectionHeight;

    for (std::size_t index = 0; index < section.entries.size(); ++index) {
      const ShortcutEntry& entry = section.entries[index];
      if (visible(rowY, kRowHeight)) {
        if (index % 2 == 1) {
          panel.Draw(_x, rowY, _width, kRowHeight, kStripeBackground);
        }
        const float textY = CenteredTextY(rowY, kRowHeight, kTextSize);
        panel.DrawText(entry.action, actionX + kRowIndent, textY, kTextSize, kTextColor);
        panel.DrawText(entry.keys, shortcutX, textY, kTextSize, kTextColor);
      }
      rowY += kRowHeight;
    }
  }

  // Scrollbar, only when the table does not fit.
  if (const float maxScroll = _MaxScroll(); maxScroll > 0.0f) {
    const float bodyHeight = _BodyHeight();
    const float contentHeight = bodyHeight + maxScroll;
    const float thumbHeight = std::max(16.0f, bodyHeight * bodyHeight / contentHeight);
    const float thumbY = bodyTop + (bodyHeight - thumbHeight) * (_scroll / maxScroll);
    panel.Draw(_x + _width - kBorder - kScrollbarWidth - 2.0f, thumbY, kScrollbarWidth, thumbHeight, kScrollbarColor);
  }
}

void HelpDialog::OnCursorPos(float cursorX, float cursorY)
{
  _cursorX = cursorX;
  _cursorY = cursorY;
  _closeHovered = _open && _OverCloseButton(cursorX, cursorY);
}

bool HelpDialog::OnMouseButton(int button, int action)
{
  if (!_open) {
    return false;
  }
  if (action != GLFW_PRESS || button != GLFW_MOUSE_BUTTON_LEFT) {
    return true;
  }
  if (_OverCloseButton(_cursorX, _cursorY) || !_Contains(_cursorX, _cursorY)) {
    Close();
  }
  return true;
}

void HelpDialog::OnScroll(double yoffset)
{
  if (!_open || _page != Page::Shortcuts) {
    return;
  }
  _scroll = std::clamp(_scroll - static_cast<float>(yoffset) * kScrollStep, 0.0f, _MaxScroll());
}

float HelpDialog::_BodyTop() const
{
  return _y + kTitleHeight + kColumnHeaderHeight;
}

float HelpDialog::_BodyHeight() const
{
  return std::max(0.0f, _height - kTitleHeight - kColumnHeaderHeight - kBottomPadding);
}

float HelpDialog::_MaxScroll() const
{
  return std::max(0.0f, ShortcutsContentHeight() - _BodyHeight());
}

bool HelpDialog::_Contains(float cursorX, float cursorY) const
{
  return _Bounds().Contains(cursorX, cursorY);
}

bool HelpDialog::_OverCloseButton(float cursorX, float cursorY) const
{
  return _CloseBounds().Contains(cursorX, cursorY);
}

Bounds HelpDialog::_Bounds() const
{
  return {_x, _y, _width, _height};
}

Bounds HelpDialog::_CloseBounds() const
{
  const float inset = (kTitleHeight - kCloseSize) * 0.5f;
  return {_x + _width - kCloseSize - inset, _y + inset, kCloseSize, kCloseSize};
}

}  // namespace wolfi::ui
