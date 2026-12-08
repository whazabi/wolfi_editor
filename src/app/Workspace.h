#pragma once

#include "render/VulkanDevice.h"
#include "scene/StageEditing.h"
#include "ui/ContextMenu.h"
#include "ui/FileDialog.h"
#include "ui/HelpDialog.h"
#include "ui/PreferencesDialog.h"
#include "ui/MenuBar.h"
#include "ui/Panel.h"
#include "ui/View.h"
#include "ui/functions/Clipboard.h"

#include <pxr/usd/usd/stage.h>

#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#define GLFW_INCLUDE_VULKAN
#include <GLFW/glfw3.h>

namespace wolfi::scene {
class PlaybackState;
}  // namespace wolfi::scene

namespace wolfi::app {
class Workspace {
 public:
  Workspace() = default;
  ~Workspace() = default;

  void Init(GLFWwindow* window, uint32_t width = 0, uint32_t height = 0);
  void Resize(uint32_t width, uint32_t height);
  void Render();
  void ReleaseRenderResources();
  void OnCursorPos(double x, double y);
  void OnMouseButton(int button, int action, int mods);
  void OnScroll(double yoffset);
  void OnKey(int key, int action, int mods);
  void OnChar(unsigned int codepoint);

  [[nodiscard]] const std::vector<ui::Panel*>& GetActivePanels() const;
  [[nodiscard]] ui::View& GetRootView();
  [[nodiscard]] const ui::View& GetRootView() const;
  [[nodiscard]] pxr::UsdStageRefPtr GetStage() const;
  void SetStage(pxr::UsdStageRefPtr stage);
  // Tells the active panels that the current stage was modified in place.
  void NotifyStageContentsChanged();

  // Undo/redo history of scene changes (see ui::functions::Clipboard).
  [[nodiscard]] ui::functions::Clipboard& GetClipboard();
  bool Undo();
  bool Redo();

  bool SwapViews(double firstCursorX, double firstCursorY, double secondCursorX, double secondCursorY);

 private:
  void _UpdateLayout(uint32_t width, uint32_t height);
  void _BindMenuCommands();
  void _OpenStageFromDialog();
  void _ImportStageFromDialog();
  // Writes the stage to the current save path, or asks for one (Save As) if there is none yet.
  void _SaveStage();
  // Asks for a file to save the stage to and makes it the current save path on success.
  void _SaveStageAsFromDialog();
  // Exports the stage's root layer (not the session layer) to `path`. Returns false on failure.
  bool _WriteStage(const std::string& path);
  void _Exit();
  // Shows the USD file dialog; returns an empty string if cancelled or the file type is unsupported.
  // Shows the native USD file dialog; calls onPicked with a supported file the user chose.
  void _PickUsdFile(std::string action, std::function<void(const std::string&)> onPicked);
  void _OpenStage(const std::string& path);
  void _ImportStage(const std::string& path);
  void _SaveStageAs(std::string path);
  // Records `change` as an undoable step and notifies the panels if it modified the stage.
  bool _RecordStageEdit(std::string label, const std::function<bool()>& change);
  bool _DeleteSelectedPrims();
  // Copies the selected prims. Returns false when nothing is selected.
  bool _CopySelectedPrims();
  // Pastes the copied prims as an undoable step and selects them. Returns false when nothing was copied.
  bool _PastePrims();
  [[nodiscard]] float _ContentScale() const;
  void _RenderOverlayPanel(ui::Panel& panel);
  void _ConfigurePanel(ui::Panel& panel);
  void _ReleaseCursorCapture();
  bool _InstallRequestedPanelReplacement(ui::View& view);
  void _RefreshActivePanels();
  void _RebuildActivePanels();
  void _ReleaseActivePanelRenderResources();
  void _OpenContextMenu(std::vector<ui::ContextMenuItem> items);
  void _CloseContextMenu();
  void _UpdateContextMenuHover(double cursorX, double cursorY);
  bool _HandleContextMenuMouseButton(int button, int action);
  // Closes any open dialog, cancels pointer interaction and opens `dialog`.
  void _OpenDialog(ui::ModalDialog& dialog);
  // The open modal dialog, or nullptr.
  [[nodiscard]] ui::ModalDialog* _OpenModalDialog() const;
  bool _OpenPanelContextMenu(ui::Panel& panel);
  void _ApplySplitChange(const std::function<bool()>& change);
  void _OnClipboardRestored();
  // Updates the active stage and its entry in UsdUtilsStageCache for Python scripts.
  void _SetStageAndUpdateCache(pxr::UsdStageRefPtr stage);
  [[nodiscard]] ui::View* _FindView(double cursorX, double cursorY);

  std::vector<ui::Panel*> _activePanels;
  VkRect2D _bounds{};
  render::VulkanDevice _vulkanDevice;
  ui::View _viewStructure;
  // Overlay covering the whole window; the context menu is drawn into it so it lies above all panels.
  ui::Panel _contextMenuPanel;
  ui::ContextMenu _contextMenu;
  // Full-window overlay for the modal dialogs (Help, Preferences), drawn above everything else.
  // At most one of them is open at a time: _activeDialog, the one opened last.
  ui::Panel _dialogPanel;
  ui::ShortcutsDialog _shortcutsDialog;
  ui::AboutDialog _aboutDialog;
  ui::PreferencesDialog _preferencesDialog;
  ui::ModalDialog* _activeDialog = nullptr;
  // Laid out above the panel area; its bounds cover the whole window so dropdowns can overlap the panels.
  ui::MenuBar _menuBar;
  ui::Panel* _pointerPanel = nullptr;
  ui::Panel* _focusedPanel = nullptr;
  ui::Panel* _capturedPanel = nullptr;
  ui::View* _hoveredSplit = nullptr;
  ui::View* _draggingSplit = nullptr;
  GLFWcursor* _hResizeCursor = nullptr;
  GLFWcursor* _vResizeCursor = nullptr;
  double _cursorX = 0.0;
  double _cursorY = 0.0;
  double _lastFrameTime = 0.0;

  pxr::UsdStageRefPtr _stage;
  // File the stage was last saved to with Save As. Empty for new stages and after Open, so that Save never
  // overwrites the opened file (the editor stage references it, so that would create a reference cycle).
  std::string _savePath;
  // Prims copied with Edit > Copy (Ctrl+C); kept across Open so they can be pasted into another stage.
  scene::CopiedPrims _copiedPrims;
  std::shared_ptr<scene::PlaybackState> _playbackState;
  std::shared_ptr<ui::functions::Clipboard> _clipboard = std::make_shared<ui::functions::Clipboard>();
  GLFWwindow* _window = nullptr;
  // Drops the callbacks of a file dialog still open when this object is destroyed.
  ui::FileDialogOwner _fileDialogs;
};
}  // namespace wolfi::app
