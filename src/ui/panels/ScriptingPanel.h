#pragma once

#include "ui/FileDialog.h"
#include "ui/Panel.h"
#include "ui/elements/button/Button.h"

#include <array>
#include <string>
#include <vector>

namespace wolfi::ui {

// Python scripting, similar to Blender's Scripting workspace: a tabbed code editor for .py files (new, open,
// save, run) with an output pane below it.
//
// Scripts run in the editor's embedded Python (scripting::PythonHost) with the standard library, the
// packages of the configured venv and USD's pxr modules. The open stage is in UsdUtils.StageCache. One run
// is one undo step. The open scripts belong to the editor session, so they survive switching the panel type.
class ScriptingPanel : public Panel {
 public:
  ScriptingPanel();

  using Panel::Draw;

  [[nodiscard]] PanelType GetPanelType() const override { return PanelType::Scripting; }
  void Draw() override;
  void OnCursorPos(double x, double y) override;
  bool OnMouseButton(int button, int action, int mods) override;
  void OnScroll(double yoffset) override;
  void OnKey(int key, int action, int mods) override;
  void OnChar(unsigned int codepoint) override;
  void OnTick(double deltaSeconds) override;
  [[nodiscard]] bool WantsTextInput() const override;
  bool BuildContextMenu(float localX, float localY, std::vector<ContextMenuItem>& items) override;

 protected:
  // The editor has its own text navigation; the panel search would compete for the keyboard.
  [[nodiscard]] bool SupportsSearch() const override { return false; }

 private:
  struct Rect {
    float x = 0.0f;
    float y = 0.0f;
    float width = 0.0f;
    float height = 0.0f;
    [[nodiscard]] bool Contains(float px, float py) const
    {
      return px >= x && px <= x + width && py >= y && py <= y + height;
    }
  };

  struct TabLayout {
    Rect tab;
    Rect close;
  };

  enum ToolbarButton { kNew, kOpen, kSave, kSaveAs, kRun, kPythonEnv, kButtonCount };

  void _Layout();
  void _DrawTabs();
  void _DrawOutput();
  void _DrawStatus();

  void _NewScript();
  void _OpenScript();
  void _OpenFile(const std::string& path);
  // Saves the active script; asks for a file with a dialog for Save As and for untitled scripts.
  void _SaveScript(bool saveAs);
  void _CloseScript(int index);
  void _RunScript();
  void _ChoosePythonEnv();
  void _ResetPythonEnv();

  [[nodiscard]] int _TabAt(float x, float y) const;
  [[nodiscard]] float _OutputLineHeight() const;
  [[nodiscard]] int _OutputVisibleLines() const;
  void _ClampOutputScroll();

  std::array<Button, kButtonCount> _buttons;
  Rect _toolbar;
  Rect _tabStrip;
  Rect _editorRect;
  Rect _splitter;
  Rect _outputHeader;
  Rect _outputRect;
  Rect _clearButton;
  std::vector<TabLayout> _tabs;

  float _localX = -1.0f;
  float _localY = -1.0f;
  bool _draggingSplitter = false;
  bool _editorFocused = false;
  // Tab whose close button was clicked once while it had unsaved changes; a second click discards them.
  int _confirmCloseTab = -1;
  // Drops the callbacks of a file dialog still open when this object is destroyed.
  FileDialogOwner _fileDialogs;
};

}  // namespace wolfi::ui
