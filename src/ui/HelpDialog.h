#pragma once

#include "geometry/Bounds.h"

namespace wolfi::ui {

class Panel;

// The Help menu's modal dialog.
// Coordinates are content units of the full-window overlay panel it is drawn into.
class HelpDialog {
 public:
  enum class Page { Shortcuts, About };

  // Opens centered in a boundsWidth x boundsHeight area.
  void Open(Page page, float boundsWidth, float boundsHeight);
  void Close();
  [[nodiscard]] bool IsOpen() const;
  // Re-centers and re-clamps the dialog after the overlay area changed size.
  void SetBounds(float boundsWidth, float boundsHeight);

  void Draw(Panel& panel) const;
  void OnCursorPos(float cursorX, float cursorY);
  // A left press on the close button or outside the dialog closes it.
  // Returns true while the dialog consumes the event (always, if it was open).
  bool OnMouseButton(int button, int action);
  void OnScroll(double yoffset);

 private:
  void _DrawShortcuts(Panel& panel) const;
  void _DrawAbout(Panel& panel) const;
  [[nodiscard]] float _BodyTop() const;
  [[nodiscard]] float _BodyHeight() const;
  [[nodiscard]] float _MaxScroll() const;
  [[nodiscard]] bool _Contains(float cursorX, float cursorY) const;
  [[nodiscard]] bool _OverCloseButton(float cursorX, float cursorY) const;
  [[nodiscard]] Bounds _Bounds() const;
  [[nodiscard]] Bounds _CloseBounds() const;

  float _boundsWidth = 0.0f;
  float _boundsHeight = 0.0f;
  float _x = 0.0f;
  float _y = 0.0f;
  float _width = 0.0f;
  float _height = 0.0f;
  float _scroll = 0.0f;
  float _cursorX = -1.0f;
  float _cursorY = -1.0f;
  bool _closeHovered = false;
  bool _open = false;
  Page _page = Page::Shortcuts;
};

}  // namespace wolfi::ui
