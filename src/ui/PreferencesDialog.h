#pragma once

#include "geometry/Bounds.h"
#include "render/DrawCommands.h"

#include <array>
#include <functional>
#include <string>
#include <vector>

namespace wolfi::ui {

class Panel;

// The Edit > Preferences modal dialog: edits the user settings (settings.json) in one section per area,
// starting with General. Coordinates are content units of the full-window overlay panel it is drawn into.
class PreferencesDialog {
 public:
  // Opens centered in a boundsWidth x boundsHeight area and reads the current settings.
  void Open(float boundsWidth, float boundsHeight);
  void Close();
  [[nodiscard]] bool IsOpen() const;
  // Re-centers and re-clamps the dialog after the overlay area changed size.
  void SetBounds(float boundsWidth, float boundsHeight);

  void Draw(Panel& panel) const;
  void OnCursorPos(float cursorX, float cursorY);
  // A left press on a button or a selectable row runs it; on the close button or outside the dialog it closes
  // the dialog. Returns true while the dialog consumes the event (always, if it was open).
  bool OnMouseButton(int button, int action);
  void OnScroll(double yoffset);

 private:
  enum class SectionId { General, Viewport, Scripting, Count };

  struct RowButton {
    std::string text;
    std::function<void()> action;
  };

  struct Row {
    enum class Kind { Section, Item, Status };
    Kind kind = Kind::Item;
    std::string label;
    std::string value;
    render::Color valueColor{};
    std::vector<RowButton> buttons;
    // Rows with a radio marker select one of several choices; onSelect runs on a click on the row.
    bool radio = false;
    bool selected = false;
    std::function<void()> onSelect;
  };

  struct HitButton {
    std::size_t row;
    std::size_t button;
  };

  // Reads the settings again and rebuilds every row.
  void _Rebuild();
  void _BuildGeneral();
  void _BuildViewport();
  void _BuildScripting();
  void _AddStatus(SectionId section);
  void _SetStatus(SectionId section, std::string text, bool warning = false);

  void _OpenSettingsFile();
  void _ReloadSettings();
  void _ImportRenderer();
  void _RemoveImportedRenderer(const std::string& path);
  void _SetDefaultRenderer(const std::string& id);
  void _ChooseVenv();
  void _ResetVenv();

  void _DrawRows(Panel& panel) const;
  [[nodiscard]] float _RowHeight(const Row& row) const;
  [[nodiscard]] float _ContentHeight() const;
  // Calls visit(index, rowY) for every row lying fully inside the body; returns early when visit returns true.
  void _ForEachVisibleRow(const std::function<bool(std::size_t, float)>& visit) const;
  [[nodiscard]] Bounds _ButtonBounds(std::size_t rowIndex, std::size_t buttonIndex, float rowY) const;
  [[nodiscard]] bool _ButtonAt(float cursorX, float cursorY, HitButton& hit) const;
  [[nodiscard]] int _SelectableRowAt(float cursorX, float cursorY) const;
  [[nodiscard]] float _BodyTop() const;
  [[nodiscard]] float _BodyHeight() const;
  [[nodiscard]] float _MaxScroll() const;
  [[nodiscard]] float _ValueX() const;
  [[nodiscard]] Bounds _Bounds() const;
  [[nodiscard]] Bounds _CloseBounds() const;

  std::vector<Row> _rows;
  struct Status {
    std::string text;
    bool warning = false;
  };
  std::array<Status, static_cast<std::size_t>(SectionId::Count)> _statuses;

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
