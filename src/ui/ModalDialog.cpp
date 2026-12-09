#include "ui/ModalDialog.h"

#include "ui/DialogStyle.h"
#include "ui/Panel.h"

#include <GLFW/glfw3.h>

#include <algorithm>

namespace wolfi::ui {

using namespace dialog_style;

void ModalDialog::Open(float boundsWidth, float boundsHeight)
{
  _open = true;
  _scroll = 0.0f;
  _OnOpen();
  SetBounds(boundsWidth, boundsHeight);
}

void ModalDialog::Close()
{
  if (_open) {
    _OnClose();
  }
  _open = false;
}

bool ModalDialog::IsOpen() const
{
  return _open;
}

void ModalDialog::SetBounds(float boundsWidth, float boundsHeight)
{
  _boundsWidth = boundsWidth;
  _boundsHeight = boundsHeight;

  const float fullHeight = kTitleHeight + _HeaderHeight() + _ContentHeight() + _BottomPadding();
  _width = std::max(0.0f, std::min(_PreferredWidth(), boundsWidth - kMargin * 2.0f));
  _height = std::max(0.0f, std::min(fullHeight, boundsHeight - kMargin * 2.0f));
  _x = std::max(0.0f, (boundsWidth - _width) * 0.5f);
  _y = std::max(0.0f, (boundsHeight - _height) * 0.5f);
  _scroll = std::clamp(_scroll, 0.0f, _MaxScroll());
}

void ModalDialog::_Relayout()
{
  if (_open) {
    SetBounds(_boundsWidth, _boundsHeight);
  }
}

void ModalDialog::Draw(Panel& panel) const
{
  if (!_open) {
    return;
  }

  panel.Draw(0.0f, 0.0f, _boundsWidth, _boundsHeight, kBackdrop);
  if (_width < kCloseSize + kTextPadding || _height < kTitleHeight) {
    return;
  }
  const Bounds dialog = _DialogBounds();
  panel.Draw(dialog, kBackground);

  // Title bar with close button.
  panel.Draw(_x, _y, _width, kTitleHeight, kTitleBackground);
  panel.DrawText(
      _Title(), _x + kTextPadding, CenteredTextY(_y, kTitleHeight, kTitleTextSize), kTitleTextSize, kTextColor);
  const Bounds close = _CloseBounds();
  if (close.Contains(_cursorX, _cursorY)) {
    panel.Draw(close, kHover);
  }
  panel.DrawText("X", close.x + 8.0f, CenteredTextY(close.y, close.height, kTextSize), kTextSize, kTextColor);

  if (const float headerHeight = _HeaderHeight(); headerHeight > 0.0f && _height >= kTitleHeight + headerHeight) {
    _DrawHeader(panel, Bounds{_x, _y + kTitleHeight, _width, headerHeight});
  }
  _DrawBody(panel);
  _DrawScrollbar(panel);
  panel.DrawBorder(dialog, kBorder, kBorderColor);
}

void ModalDialog::_DrawScrollbar(Panel& panel) const
{
  const float maxScroll = _MaxScroll();
  if (maxScroll <= 0.0f) {
    return;
  }
  const Bounds body = _BodyBounds();
  const float contentHeight = body.height + maxScroll;
  const float thumbHeight = std::max(16.0f, body.height * body.height / contentHeight);
  const float thumbY = body.y + (body.height - thumbHeight) * (_scroll / maxScroll);
  panel.Draw(_x + _width - kBorder - kScrollbarWidth - 2.0f, thumbY, kScrollbarWidth, thumbHeight, kScrollbarColor);
}

void ModalDialog::OnCursorPos(float cursorX, float cursorY)
{
  _cursorX = cursorX;
  _cursorY = cursorY;
}

bool ModalDialog::OnMouseButton(int button, int action)
{
  if (!_open) {
    return false;
  }
  if (action != GLFW_PRESS || button != GLFW_MOUSE_BUTTON_LEFT) {
    return true;
  }
  if (_CloseBounds().Contains(_cursorX, _cursorY) || !_DialogBounds().Contains(_cursorX, _cursorY)) {
    Close();
    return true;
  }
  _OnClick(_cursorX, _cursorY);
  return true;
}

bool ModalDialog::OnKey(int key, int action, int mods)
{
  return _open && _OnKey(key, action, mods);
}

void ModalDialog::OnChar(unsigned int codepoint)
{
  if (_open) {
    _OnChar(codepoint);
  }
}

void ModalDialog::OnScroll(double yoffset)
{
  if (!_open) {
    return;
  }
  _scroll = std::clamp(_scroll - static_cast<float>(yoffset) * kScrollStep, 0.0f, _MaxScroll());
}

float ModalDialog::_BottomPadding() const
{
  return kBottomPadding;
}

Bounds ModalDialog::_DialogBounds() const
{
  return {_x, _y, _width, _height};
}

Bounds ModalDialog::_BodyBounds() const
{
  const float top = _y + kTitleHeight + _HeaderHeight();
  return {_x, top, _width, std::max(0.0f, _y + _height - _BottomPadding() - top)};
}

bool ModalDialog::_IsInBody(float rowY, float rowHeight) const
{
  const Bounds body = _BodyBounds();
  return rowY >= body.y && rowY + rowHeight <= body.y + body.height;
}

float ModalDialog::_ContentTop() const
{
  return _BodyBounds().y - _scroll;
}

float ModalDialog::_MaxScroll() const
{
  if (!_IsScrollable()) {
    return 0.0f;
  }
  return std::max(0.0f, _ContentHeight() - _BodyBounds().height);
}

Bounds ModalDialog::_CloseBounds() const
{
  const float inset = (kTitleHeight - kCloseSize) * 0.5f;
  return {_x + _width - kCloseSize - inset, _y + inset, kCloseSize, kCloseSize};
}

}  // namespace wolfi::ui
