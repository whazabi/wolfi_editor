#pragma once

#include "app/RendererSettings.h"
#include "render/DrawCommands.h"
#include "ui/FileDialog.h"
#include "ui/ModalDialog.h"

#include <array>
#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace wolfi::ui {

// The Edit > Preferences modal dialog: edits the user settings (settings.json) in one section per area,
// starting with General. The Viewport section also lists the render settings each renderer used in this session
// publishes (see app/RendererSettings.h): flags toggle on a click, settings
// with fixed choices open a dropdown list, other values are edited inline.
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
  // Commits a render setting still being edited.
  void _OnClose() override;
  // While a render setting is edited: Enter commits, Escape cancels, Backspace deletes. Escape also closes an open
  // dropdown list.
  bool _OnKey(int key, int action, int mods) override;
  void _OnChar(unsigned int codepoint) override;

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
    // Rows with a check box show a flag; selected holds its state.
    bool checkbox = false;
    // Render setting rows give the label more room, as their values are short.
    bool wideLabel = false;
    // The render setting value this row shows is being edited; the value column shows the edit text.
    bool editing = false;
    // Render settings with fixed choices show value as a dropdown; onChoose runs with the index of the clicked choice.
    std::vector<std::string> choices;
    bool choicesOpen = false;
    std::function<void(std::size_t)> onChoose;
    std::function<void()> onSelect;
  };

  // The render setting value being edited inline.
  struct Edit {
    bool active = false;
    pxr::TfToken renderer;
    app::renderer_settings::Setting setting;
    std::string text;
  };

  // The render setting whose dropdown list is open.
  struct OpenChoices {
    bool active = false;
    pxr::TfToken renderer;
    pxr::TfToken key;
  };

  // The open dropdown list: its row in _rows and where it is drawn.
  struct ChoiceList {
    std::size_t row;
    Bounds bounds;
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
  void _BuildRendererSettings(const pxr::TfToken& renderer);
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
  void _ToggleRendererSetting(const pxr::TfToken& renderer, const app::renderer_settings::Setting& setting);
  void _OpenChoiceList(const pxr::TfToken& renderer, const pxr::TfToken& key);
  void _CloseChoiceList();
  void _ChooseRendererSetting(const pxr::TfToken& renderer,
                              const app::renderer_settings::Setting& setting,
                              const std::string& choice);
  void _BeginEdit(const pxr::TfToken& renderer, const app::renderer_settings::Setting& setting);
  // Stores the edit text. Returns false, leaving the edit open, when the text is not a valid value.
  bool _CommitEdit();
  void _CancelEdit();
  void _ResetRendererSetting(const pxr::TfToken& renderer, const pxr::TfToken& key);
  void _ResetRendererSettings(const pxr::TfToken& renderer);

  [[nodiscard]] static float _RowHeight(const Row& row);
  // Calls visit(index, rowY) for every row lying fully inside the body; returns early when visit returns true.
  void _ForEachVisibleRow(const std::function<bool(std::size_t, float)>& visit) const;
  [[nodiscard]] Bounds _ButtonBounds(std::size_t rowIndex, std::size_t buttonIndex, float rowY) const;
  [[nodiscard]] bool _ButtonAt(float cursorX, float cursorY, HitButton& hit) const;
  // The dropdown of a row with choices: the frame around its value.
  [[nodiscard]] Bounds _ChoiceFieldBounds(std::size_t rowIndex, float rowY) const;
  // The open dropdown list, below its row or above it when the dialog ends there; nullopt when none is open or its
  // row is scrolled out of view.
  [[nodiscard]] std::optional<ChoiceList> _OpenChoiceListBounds() const;
  void _DrawChoiceList(Panel& panel, const ChoiceList& list) const;
  [[nodiscard]] int _SelectableRowAt(float cursorX, float cursorY) const;
  [[nodiscard]] float _ValueX() const;
  [[nodiscard]] float _ValueX(const Row& row) const;

  std::vector<Row> _rows;
  std::array<Status, static_cast<std::size_t>(SectionId::Count)> _statuses;
  Edit _edit;
  OpenChoices _openChoices;
  // Drops the callbacks of a file dialog still open when this object is destroyed.
  FileDialogOwner _fileDialogs;
};

}  // namespace wolfi::ui
