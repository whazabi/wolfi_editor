#pragma once

#include "render/DrawCommands.h"
#include "ui/FileDialog.h"
#include "ui/ModalDialog.h"

#include <array>
#include <cstddef>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace wolfi::ui {

// The Edit > Preferences modal dialog: edits the user settings (settings.json) in one section per area,
// starting with General.
class PreferencesDialog final : public ModalDialog {
 protected:
  [[nodiscard]] std::string_view _Title() const override;
  [[nodiscard]] float _PreferredWidth() const override;
  [[nodiscard]] float _ContentHeight() const override;
  void _DrawBody(Panel& panel) const override;
  // Runs the button or selectable row under the cursor.
  void _OnClick(float cursorX, float cursorY) override;
  // Clears the status lines and reads the current settings.
  void _OnOpen() override;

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

  struct Status {
    std::string text;
    bool warning = false;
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
  void _ImportRendererFolder(const std::string& folder);
  void _RemoveImportedRenderer(const std::string& path);
  void _SetDefaultRenderer(const std::string& id);
  void _ChooseVenv();
  void _ApplyVenv(const std::string& folder);
  void _ResetVenv();

  [[nodiscard]] static float _RowHeight(const Row& row);
  // Calls visit(index, rowY) for every row lying fully inside the body; returns early when visit returns true.
  void _ForEachVisibleRow(const std::function<bool(std::size_t, float)>& visit) const;
  [[nodiscard]] Bounds _ButtonBounds(std::size_t rowIndex, std::size_t buttonIndex, float rowY) const;
  [[nodiscard]] bool _ButtonAt(float cursorX, float cursorY, HitButton& hit) const;
  [[nodiscard]] int _SelectableRowAt(float cursorX, float cursorY) const;
  [[nodiscard]] float _ValueX() const;

  std::vector<Row> _rows;
  std::array<Status, static_cast<std::size_t>(SectionId::Count)> _statuses;
  // Drops the callbacks of a file dialog still open when this object is destroyed.
  FileDialogOwner _fileDialogs;
};

}  // namespace wolfi::ui
