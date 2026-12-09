#pragma once

#include "geometry/Bounds.h"

#include <string_view>

namespace wolfi::ui {

class Panel;

// Base of the editor's modal dialogs (Help, Preferences). It is drawn into a full-window overlay panel and,
// while open, takes all input. Coordinates are content units of that panel.
//
// The base draws the darkened backdrop, the frame, the title bar with its close button and the scrollbar,
// centers the dialog and clamps it to the window, scrolls the body and closes the dialog on a click on the
// close button or outside it. A subclass supplies the title, size and body.
//
// Layout from top to bottom: title bar, an optional fixed header (_HeaderHeight), the scrollable body and
// a bottom padding (_BottomPadding).
class ModalDialog {
 public:
  virtual ~ModalDialog() = default;

  // Opens centered in a boundsWidth x boundsHeight area, scrolled to the top.
  void Open(float boundsWidth, float boundsHeight);
  void Close();
  [[nodiscard]] bool IsOpen() const;
  // Re-centers and re-clamps the dialog after the overlay area changed size.
  void SetBounds(float boundsWidth, float boundsHeight);

  void Draw(Panel& panel) const;
  void OnCursorPos(float cursorX, float cursorY);
  // A left press on the close button or outside the dialog closes it; any other left press inside goes to
  // _OnClick. Returns true while the dialog consumes the event (always, if it was open).
  bool OnMouseButton(int button, int action);
  void OnScroll(double yoffset);
  // Keyboard input while open. Returns true when the dialog used the key; the caller then skips its own
  // handling of it (e.g. Escape closing the dialog).
  bool OnKey(int key, int action, int mods);
  void OnChar(unsigned int codepoint);

 protected:
  [[nodiscard]] virtual std::string_view _Title() const = 0;
  // Width the dialog takes when the window is wide enough.
  [[nodiscard]] virtual float _PreferredWidth() const = 0;
  // Full height of the body content; the body scrolls when it does not fit.
  [[nodiscard]] virtual float _ContentHeight() const = 0;
  // Draws the body. Nothing is clipped: draw only what lies inside _BodyBounds() (see _IsInBody).
  virtual void _DrawBody(Panel& panel) const = 0;

  // Fixed area between the title bar and the body, e.g. column headers; drawn by _DrawHeader.
  [[nodiscard]] virtual float _HeaderHeight() const
  {
    return 0.0f;
  }
  virtual void _DrawHeader(Panel& /*panel*/, const Bounds& /*header*/) const {}
  [[nodiscard]] virtual float _BottomPadding() const;
  // False for dialogs that fit their body into the available space instead of scrolling it.
  [[nodiscard]] virtual bool _IsScrollable() const
  {
    return true;
  }
  // A left press inside the dialog that is not on the close button.
  virtual void _OnClick(float /*cursorX*/, float /*cursorY*/) {}
  // Called by Open before the layout is computed, e.g. to read the data the dialog shows.
  virtual void _OnOpen() {}
  // Called by Close while the dialog is still open.
  virtual void _OnClose() {}
  // Keyboard input while open; return true to consume the key.
  virtual bool _OnKey(int /*key*/, int /*action*/, int /*mods*/)
  {
    return false;
  }
  virtual void _OnChar(unsigned int /*codepoint*/) {}

  // Lays the dialog out again after _ContentHeight changed.
  void _Relayout();

  [[nodiscard]] Bounds _DialogBounds() const;
  [[nodiscard]] Bounds _BodyBounds() const;
  // True when a row starting at rowY lies fully inside the body.
  [[nodiscard]] bool _IsInBody(float rowY, float rowHeight) const;
  // Y of the top of the content, i.e. the body top minus the scroll offset.
  [[nodiscard]] float _ContentTop() const;
  [[nodiscard]] float _CursorX() const
  {
    return _cursorX;
  }
  [[nodiscard]] float _CursorY() const
  {
    return _cursorY;
  }

 private:
  [[nodiscard]] float _MaxScroll() const;
  [[nodiscard]] Bounds _CloseBounds() const;
  void _DrawScrollbar(Panel& panel) const;

  float _boundsWidth = 0.0f;
  float _boundsHeight = 0.0f;
  float _x = 0.0f;
  float _y = 0.0f;
  float _width = 0.0f;
  float _height = 0.0f;
  float _scroll = 0.0f;
  float _cursorX = -1.0f;
  float _cursorY = -1.0f;
  bool _open = false;
};

}  // namespace wolfi::ui
