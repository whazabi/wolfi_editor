#pragma once

#include "render/VulkanDevice.h"
#include "ui/ContextMenu.h"
#include "ui/MenuBar.h"
#include "ui/Panel.h"
#include "ui/ShortcutsDialog.h"
#include "ui/View.h"
#include "ui/functions/Clipboard.h"

#include <pxr/usd/usd/stage.h>
#include <pxr/usd/usd/stageCache.h>

#include <array>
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

  std::array<ui::View*, 2> SplitView(double cursorX, double cursorY, ui::SplitDirection direction, float ratio = 0.5f);
  bool CollapseView(double cursorX, double cursorY);
  bool ResizeSplit(double cursorX, double cursorY, float ratio);
  bool SwapViews(double firstCursorX, double firstCursorY, double secondCursorX, double secondCursorY);

 private:
  void _UpdateLayout(uint32_t width, uint32_t height);
  void _BindMenuCommands();
  void _OpenStageFromDialog();
  void _ImportStageFromDialog();
  // Shows the USD file dialog; returns an empty string if cancelled or the file type is unsupported.
  [[nodiscard]] std::string _PickUsdFile(std::string_view action) const;
  // Records `change` as an undoable step and notifies the panels if it modified the stage.
  bool _RecordStageEdit(std::string label, const std::function<bool()>& change);
  bool _DeleteSelectedPrims();
  [[nodiscard]] float _ContentScale() const;
  void _RenderOverlayPanel(ui::Panel& panel);
  void _ConfigurePanel(ui::Panel& panel);
  void _ReleaseCursorCapture();
  bool _InstallRequestedPanelReplacement(ui::View& view);
  void _RefreshActivePanels();
  void _RebuildActivePanels();
  void _ReleaseActivePanelRenderResources();
  [[nodiscard]] float _ContextMenuScale() const;
  void _OpenContextMenu(std::vector<ui::ContextMenuItem> items);
  void _CloseContextMenu();
  void _UpdateContextMenuHover(double cursorX, double cursorY);
  bool _HandleContextMenuMouseButton(int button, int action);
  void _OpenShortcutsDialog();
  bool _OpenPanelContextMenu(ui::Panel& panel);
  void _ApplySplitChange(const std::function<bool()>& change);
  void _OnClipboardRestored();
  // Makes the current stage the only editor stage in UsdUtilsStageCache, where Python scripts find it
  // (UsdUtils.StageCache.Get()).
  void _PublishStageToCache();
  [[nodiscard]] ui::View* _FindView(double cursorX, double cursorY);

  std::vector<ui::Panel*> _activePanels;
  VkRect2D _bounds{};
  render::VulkanDevice _vulkanDevice;
  ui::View _viewStructure;
  // Overlay covering the whole window; the context menu is drawn into it so it lies above all panels.
  ui::Panel _contextMenuPanel;
  ui::ContextMenu _contextMenu;
  // Full-window overlay for the modal Help > Keyboard Shortcuts dialog, drawn above everything else.
  ui::Panel _dialogPanel;
  ui::ShortcutsDialog _shortcutsDialog;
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
  pxr::UsdStageCache::Id _cachedStageId;
  std::shared_ptr<scene::PlaybackState> _playbackState;
  std::shared_ptr<ui::functions::Clipboard> _clipboard = std::make_shared<ui::functions::Clipboard>();
  GLFWwindow* _window = nullptr;
};
}  // namespace wolfi::app
