#include "Workspace.h"
#include "app/RuntimePaths.h"
#include "app/WorkspaceLayouts.h"
#include "logging/Logger.h"
#include "scene/PlaybackState.h"
#include "scene/StageEditing.h"
#include "scene/StageLoader.h"
#include "scene/StageSelection.h"
#include "ui/FileDialog.h"
#include "ui/functions/Keys.h"

#include <pxr/usd/usdUtils/stageCache.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

namespace wolfi::app {

using ui::functions::IsLayoutKey;

void Workspace::Init(GLFWwindow* window, uint32_t width, uint32_t height)
{
  _window = window;
  _playbackState = std::make_shared<scene::PlaybackState>();
  _SetStageAndUpdateCache(scene::CreateDefaultStage());
  _playbackState->SetStage(_stage);
  _clipboard->SetStage(_stage);
  _BindMenuCommands();
  _viewStructure = ui::BuildViewTree(MakeSceneLayout());
  // Update size of workspace and the layout of the view. Needs to be done everytime the window is resized.
  _UpdateLayout(width, height);
  _RebuildActivePanels();

  _hResizeCursor = glfwCreateStandardCursor(GLFW_RESIZE_EW_CURSOR);
  _vResizeCursor = glfwCreateStandardCursor(GLFW_RESIZE_NS_CURSOR);
  _lastFrameTime = glfwGetTime();

  _vulkanDevice.Initialize(
      _window, ShaderDirectory(), AssetDirectory() / "fonts", width, height);
  _dialogPanel.EnsureRenderResources(_vulkanDevice);
}

void Workspace::Resize(uint32_t width, uint32_t height)
{
  _UpdateLayout(width, height);
  _vulkanDevice.Resize(width, height);
}

void Workspace::Render()
{
  const double now = glfwGetTime();
  const double deltaSeconds = _lastFrameTime > 0.0 ? std::max(0.0, now - _lastFrameTime) : 0.0;
  _lastFrameTime = now;

  if (_playbackState != nullptr) {
    _playbackState->Tick(deltaSeconds);
  }

  bool stageEdited = false;
  for (ui::Panel* panel : _activePanels) {
    if (panel != nullptr) {
      stageEdited = panel->TakeStageEdited() || stageEdited;
    }
  }
  if (stageEdited) {
    NotifyStageContentsChanged();
  }

  for (ui::Panel* panel : _activePanels) {
    if (panel != nullptr) {
      panel->SetHasKeyboardFocus(panel == _focusedPanel);
      panel->OnTick(deltaSeconds);
    }
  }

  for (ui::Panel* panel : _activePanels) {
    if (panel != nullptr) {
      panel->EnsureRenderResources(_vulkanDevice);
    }
  }
  _menuBar.EnsureRenderResources(_vulkanDevice);
  if (_contextMenu.IsOpen()) {
    _contextMenuPanel.EnsureRenderResources(_vulkanDevice);
  }
  // Render off-screen content (e.g. Hydra) before acquiring the swapchain image,
  // to avoid conflicts with Storm's internal Vulkan submissions.
  for (ui::Panel* panel : _activePanels) {
    if (panel == nullptr || panel->GetCommandBuffer() == VK_NULL_HANDLE) {
      continue;
    }
    panel->RenderContent(_vulkanDevice);
  }

  if (!_vulkanDevice.BeginFrame()) {
    return;
  }

  for (ui::Panel* panel : _activePanels) {
    if (panel == nullptr || panel->GetCommandBuffer() == VK_NULL_HANDLE) {
      continue;
    }

    panel->ResetCommands();
    panel->Draw();
  }
  if (ui::ModalDialog* dialog = _OpenModalDialog(); dialog != nullptr) {
    _dialogPanel.ResetCommands();
    dialog->Draw(_dialogPanel);
  }

  _vulkanDevice.BeginRendering();
  for (ui::Panel* panel : _activePanels) {
    if (panel == nullptr || panel->GetCommandBuffer() == VK_NULL_HANDLE) {
      continue;
    }

    _vulkanDevice.BeginSecondaryCommandBuffer(panel->GetCommandBuffer());
    panel->RecordRenderCommands(_vulkanDevice);
    _vulkanDevice.EndSecondaryCommandBuffer(panel->GetCommandBuffer());
    _vulkanDevice.ExecuteSecondaryCommandBuffer(panel->GetCommandBuffer());
  }
  // Overlays are drawn after the panels so their popups appear on top.
  if (_menuBar.GetCommandBuffer() != VK_NULL_HANDLE) {
    _menuBar.ResetCommands();
    _menuBar.Draw();
    _RenderOverlayPanel(_menuBar);
  }
  if (_contextMenu.IsOpen() && _contextMenuPanel.GetCommandBuffer() != VK_NULL_HANDLE) {
    _contextMenuPanel.ResetCommands();
    _contextMenu.Draw(_contextMenuPanel);
    _RenderOverlayPanel(_contextMenuPanel);
  }
  if (_OpenModalDialog() != nullptr && _dialogPanel.GetCommandBuffer() != VK_NULL_HANDLE) {
    _RenderOverlayPanel(_dialogPanel);
  }
  _vulkanDevice.EndRendering();
  _vulkanDevice.EndFrame();
}

void Workspace::ReleaseRenderResources()
{
  _ReleaseCursorCapture();
  _CloseContextMenu();
  _contextMenuPanel.ReleaseRenderResources(_vulkanDevice);
  if (_activeDialog != nullptr) {
    _activeDialog->Close();
    _activeDialog = nullptr;
  }
  _dialogPanel.ReleaseRenderResources(_vulkanDevice);
  _menuBar.Close();
  _menuBar.ReleaseRenderResources(_vulkanDevice);
  _ReleaseActivePanelRenderResources();
  _vulkanDevice.Shutdown();

  if (_hResizeCursor != nullptr) {
    glfwDestroyCursor(_hResizeCursor);
    _hResizeCursor = nullptr;
  }
  if (_vResizeCursor != nullptr) {
    glfwDestroyCursor(_vResizeCursor);
    _vResizeCursor = nullptr;
  }
}

void Workspace::OnCursorPos(double x, double y)
{
  _cursorX = x;
  _cursorY = y;

  // A modal dialog blocks input to the rest of the window while open.
  if (ui::ModalDialog* dialog = _OpenModalDialog(); dialog != nullptr) {
    dialog->OnCursorPos(_dialogPanel.ToLocalX(x), _dialogPanel.ToLocalY(y));
    return;
  }

  if (_capturedPanel != nullptr) {
    _capturedPanel->DispatchCursorPos(x, y);
    return;
  }

  if (_contextMenu.IsOpen()) {
    _UpdateContextMenuHover(x, y);
    return;
  }

  // Skipped while a split drag or a panel drag (button held inside a panel) is in progress.
  if (_draggingSplit == nullptr && _pointerPanel == nullptr && _menuBar.HandleCursorPos(x, y)) {
    if (_hoveredSplit != nullptr) {
      _hoveredSplit = nullptr;
      glfwSetCursor(_window, nullptr);
    }
    return;
  }

  // While dragging a split border, recompute the ratio from the cursor position.
  if (_draggingSplit != nullptr) {
    const VkRect2D& bounds = _draggingSplit->GetBounds();
    float newRatio = 0.5f;
    if (_draggingSplit->GetSplitDirection() == ui::SplitDirection::Vertical) {
      if (bounds.extent.width > 0) {
        newRatio = static_cast<float>(x - static_cast<double>(bounds.offset.x)) /
                   static_cast<float>(bounds.extent.width);
      }
    }
    else {
      if (bounds.extent.height > 0) {
        newRatio = static_cast<float>(y - static_cast<double>(bounds.offset.y)) /
                   static_cast<float>(bounds.extent.height);
      }
    }
    _draggingSplit->SetSplitRatio(newRatio);
    _viewStructure.UpdateLayout(_bounds);
    return;
  }

  // Hover: detect whether cursor is over a split border and update cursor shape.
  ui::View* splitHit = _viewStructure.FindSplitAt(x, y);
  if (splitHit != _hoveredSplit) {
    _hoveredSplit = splitHit;
    if (splitHit == nullptr) {
      glfwSetCursor(_window, nullptr);
    }
    else if (splitHit->GetSplitDirection() == ui::SplitDirection::Vertical) {
      glfwSetCursor(_window, _hResizeCursor);
    }
    else {
      glfwSetCursor(_window, _vResizeCursor);
    }
  }

  if (_pointerPanel != nullptr) {
    _pointerPanel->DispatchCursorPos(x, y);
    return;
  }

  if (ui::View* view = _FindView(x, y); view != nullptr && view->GetPanel() != nullptr) {
    view->GetPanel()->DispatchCursorPos(x, y);
  }
}

void Workspace::OnMouseButton(int button, int action, int mods)
{
  if (ui::ModalDialog* dialog = _OpenModalDialog(); dialog != nullptr) {
    dialog->OnMouseButton(button, action);
    return;
  }

  if (_HandleContextMenuMouseButton(button, action)) {
    return;
  }

  if (_capturedPanel == nullptr && _draggingSplit == nullptr && _pointerPanel == nullptr &&
      _menuBar.HandleMouseButton(button, action, _cursorX, _cursorY))
  {
    _pointerPanel = nullptr;
    return;
  }

  if (button == GLFW_MOUSE_BUTTON_LEFT) {
    if (action == GLFW_PRESS && _hoveredSplit != nullptr) {
      _draggingSplit = _hoveredSplit;
      return;
    }
    if (action == GLFW_RELEASE && _draggingSplit != nullptr) {
      _draggingSplit = nullptr;
      return;
    }
  }

  if (action == GLFW_PRESS) {
    _pointerPanel = nullptr;
    if (ui::View* view = _FindView(_cursorX, _cursorY); view != nullptr) {
      _pointerPanel = view->GetPanel();
      _focusedPanel = _pointerPanel;
    }
  }

  if (_pointerPanel != nullptr) {
    const bool handled = _pointerPanel->DispatchMouseButton(button, action, mods);
    // A right-button press the panel did not use opens its context menu instead.
    if (!handled && button == GLFW_MOUSE_BUTTON_RIGHT && action == GLFW_PRESS && _capturedPanel == nullptr &&
        _OpenPanelContextMenu(*_pointerPanel))
    {
      return;
    }
  }

  if (ui::View* view = _FindView(_cursorX, _cursorY); view != nullptr && _InstallRequestedPanelReplacement(*view)) {
    _pointerPanel = nullptr;
  }

  if (action == GLFW_RELEASE) {
    _pointerPanel = nullptr;
  }
}

void Workspace::OnScroll(double yoffset)
{
  if (ui::ModalDialog* dialog = _OpenModalDialog(); dialog != nullptr) {
    dialog->OnScroll(yoffset);
    return;
  }

  if (ui::View* view = _FindView(_cursorX, _cursorY); view != nullptr && view->GetPanel() != nullptr) {
    view->GetPanel()->OnScroll(yoffset);
  }
}

void Workspace::OnKey(int key, int action, int mods)
{
  if (ui::ModalDialog* dialog = _OpenModalDialog(); dialog != nullptr) {
    // The dialog sees the key first, e.g. so Escape can cancel a text edit instead of closing it.
    if (!dialog->OnKey(key, action, mods) && key == GLFW_KEY_ESCAPE && action == GLFW_PRESS) {
      dialog->Close();
    }
    return;
  }

  if (_menuBar.IsOpen()) {
    if (key == GLFW_KEY_ESCAPE && action == GLFW_PRESS) {
      _menuBar.Close();
    }
    return;
  }

  if (_contextMenu.IsOpen()) {
    if (key == GLFW_KEY_ESCAPE && action == GLFW_PRESS) {
      _CloseContextMenu();
    }
    return;
  }

  const bool textInputActive = _focusedPanel != nullptr && _focusedPanel->WantsTextInput();

  // Ctrl+Z undoes the last scene change, Ctrl+Shift+Z redoes it.
  if (action == GLFW_PRESS && !textInputActive && (mods & GLFW_MOD_CONTROL) != 0 && IsLayoutKey(key, 'z', GLFW_KEY_Z)) {
    if ((mods & GLFW_MOD_SHIFT) != 0) {
      Redo();
    }
    else {
      Undo();
    }
    return;
  }

  // Ctrl+C copies the selected prims, Ctrl+V pastes them.
  if (action == GLFW_PRESS && !textInputActive && (mods & GLFW_MOD_CONTROL) != 0 && (mods & GLFW_MOD_SHIFT) == 0) {
    if (IsLayoutKey(key, 'c', GLFW_KEY_C) && _CopySelectedPrims()) {
      return;
    }
    if (IsLayoutKey(key, 'v', GLFW_KEY_V) && _PastePrims()) {
      return;
    }
  }

  // Ctrl+S saves the stage, Ctrl+Shift+S saves it under a new name.
  if (action == GLFW_PRESS && !textInputActive && (mods & GLFW_MOD_CONTROL) != 0 && IsLayoutKey(key, 's', GLFW_KEY_S)) {
    if ((mods & GLFW_MOD_SHIFT) != 0) {
      _SaveStageAsFromDialog();
    }
    else {
      _SaveStage();
    }
    return;
  }

  // Delete removes the selected prims, unless a panel's search field is consuming text input.
  if (key == GLFW_KEY_DELETE && action == GLFW_PRESS && !textInputActive && _DeleteSelectedPrims()) {
    return;
  }

  if (_focusedPanel != nullptr) {
    _focusedPanel->DispatchKey(key, action, mods);
  }
}

void Workspace::OnChar(unsigned int codepoint)
{
  if (ui::ModalDialog* dialog = _OpenModalDialog(); dialog != nullptr) {
    dialog->OnChar(codepoint);
    return;
  }
  if (_menuBar.IsOpen() || _contextMenu.IsOpen()) {
    return;
  }

  if (_focusedPanel != nullptr) {
    _focusedPanel->DispatchChar(codepoint);
  }
}

void Workspace::_BindMenuCommands()
{
  _menuBar.Bind(ui::MenuCommand::Open, [this] { _OpenStageFromDialog(); });
  _menuBar.Bind(ui::MenuCommand::Import, [this] { _ImportStageFromDialog(); });
  _menuBar.Bind(ui::MenuCommand::Save, [this] { _SaveStage(); });
  _menuBar.Bind(ui::MenuCommand::SaveAs, [this] { _SaveStageAsFromDialog(); });
  _menuBar.Bind(ui::MenuCommand::Exit, [this] { _Exit(); });
  _menuBar.Bind(ui::MenuCommand::Undo, [this] { Undo(); });
  _menuBar.Bind(ui::MenuCommand::Redo, [this] { Redo(); });
  _menuBar.Bind(ui::MenuCommand::Copy, [this] { _CopySelectedPrims(); });
  _menuBar.Bind(ui::MenuCommand::Paste, [this] { _PastePrims(); });
  _menuBar.Bind(ui::MenuCommand::Preferences, [this] { _OpenDialog(_preferencesDialog); });
  _menuBar.Bind(ui::MenuCommand::KeyboardShortcuts, [this] { _OpenDialog(_shortcutsDialog); });
  _menuBar.Bind(ui::MenuCommand::About, [this] { _OpenDialog(_aboutDialog); });
}

void Workspace::_OpenDialog(ui::ModalDialog& dialog)
{
  _CloseContextMenu();
  _pointerPanel = nullptr;
  _draggingSplit = nullptr;
  if (_activeDialog != nullptr) {
    _activeDialog->Close();
  }
  _activeDialog = &dialog;
  dialog.Open(_dialogPanel.GetContentWidth(), _dialogPanel.GetContentHeight());
  dialog.OnCursorPos(_dialogPanel.ToLocalX(_cursorX), _dialogPanel.ToLocalY(_cursorY));
}

ui::ModalDialog* Workspace::_OpenModalDialog() const
{
  return _activeDialog != nullptr && _activeDialog->IsOpen() ? _activeDialog : nullptr;
}

void Workspace::_PickUsdFile(std::string action, std::function<void(const std::string&)> onPicked)
{
  ui::OpenUsdFileDialog(_fileDialogs,
                        [action = std::move(action), onPicked = std::move(onPicked)](const std::string& path) {
                          if (!ui::IsSupportedUsdFile(path)) {
                            logging::Logger::Warning(
                                action + ": unsupported file type (only .usd, .usda and .usdc are supported): " + path);
                            return;
                          }
                          onPicked(path);
                        });
}

bool Workspace::_RecordStageEdit(std::string label, const std::function<bool()>& change)
{
  if (!_clipboard->Record(std::move(label), change)) {
    return false;
  }
  NotifyStageContentsChanged();
  return true;
}

void Workspace::_OpenStageFromDialog()
{
  _PickUsdFile("Open", [this](const std::string& path) { _OpenStage(path); });
}

void Workspace::_OpenStage(const std::string& path)
{
  pxr::UsdStageRefPtr stage = scene::OpenStageForYUpViewport(path);
  if (!stage) {
    logging::Logger::Error("Open: failed to open USD stage: " + path);
    return;
  }

  logging::Logger::Log("Open: loaded " + path);
  _savePath.clear();
  SetStage(std::move(stage));
}

void Workspace::_SaveStage()
{
  if (_savePath.empty()) {
    _SaveStageAsFromDialog();
    return;
  }
  _WriteStage(_savePath);
}

void Workspace::_SaveStageAsFromDialog()
{
  if (_stage == nullptr) {
    return;
  }
  ui::SaveUsdFileDialog(_fileDialogs, [this](const std::string& path) { _SaveStageAs(path); });
}

void Workspace::_SaveStageAs(std::string path)
{
  // The stage may have been closed while the dialog was open.
  if (_stage == nullptr) {
    return;
  }
  if (std::filesystem::path(path).extension().empty()) {
    path += ".usda";
  }
  if (!ui::IsSupportedUsdFile(path)) {
    logging::Logger::Warning("Save: unsupported file type (only .usd, .usda and .usdc are supported): " + path);
    return;
  }

  // The stage references the files it was opened or imported from; overwriting one of them with the
  // stage itself would make it reference itself.
  std::error_code error;
  const std::filesystem::path target = std::filesystem::weakly_canonical(path, error);
  if (!error) {
    for (const pxr::SdfLayerHandle& layer : _stage->GetUsedLayers()) {
      const std::string& realPath = layer->GetRealPath();
      if (realPath.empty()) {
        continue;
      }
      std::error_code layerError;
      const std::filesystem::path layerPath = std::filesystem::weakly_canonical(realPath, layerError);
      if (!layerError && layerPath == target) {
        logging::Logger::Error("Save: cannot overwrite " + path +
                               ": the stage references this file, so saving over it would create a reference cycle");
        return;
      }
    }
  }

  if (_WriteStage(path)) {
    _savePath = std::move(path);
  }
}

bool Workspace::_WriteStage(const std::string& path)
{
  if (_stage == nullptr || !_stage->GetRootLayer()->Export(path)) {
    logging::Logger::Error("Save: failed to write " + path);
    return false;
  }
  logging::Logger::Log("Save: wrote " + path);
  return true;
}

void Workspace::_Exit()
{
  if (_window != nullptr) {
    glfwSetWindowShouldClose(_window, GLFW_TRUE);
  }
}

void Workspace::_ImportStageFromDialog()
{
  _PickUsdFile("Import", [this](const std::string& path) { _ImportStage(path); });
}

void Workspace::_ImportStage(const std::string& path)
{
  pxr::SdfPath importedPath;
  const bool imported = _RecordStageEdit("Import", [&] {
    importedPath = scene::ImportIntoStage(_stage, path);
    return !importedPath.IsEmpty();
  });
  if (!imported) {
    logging::Logger::Error("Import: failed to import USD file: " + path);
    return;
  }
  logging::Logger::Log("Import: added " + path + " at " + importedPath.GetString());
}

bool Workspace::_DeleteSelectedPrims()
{
  if (_stage == nullptr) {
    return false;
  }
  const pxr::SdfPathVector selected = scene::GetStageSelectedPrimPaths(_stage);
  if (selected.empty()) {
    return false;
  }

  scene::ClearStageSelectedPrimPath(_stage);
  _RecordStageEdit("Delete", [&] { return scene::DeleteStagePrims(_stage, selected) > 0; });
  return true;
}

bool Workspace::_CopySelectedPrims()
{
  if (_stage == nullptr) {
    return false;
  }
  const pxr::SdfPathVector selected = scene::GetStageSelectedPrimPaths(_stage);
  if (selected.empty()) {
    return false;
  }

  scene::CopiedPrims copied = scene::CopyStagePrims(_stage, selected);
  if (copied.IsEmpty()) {
    logging::Logger::Warning("Copy: nothing could be copied");
    return true;
  }
  logging::Logger::Log("Copy: copied " + std::to_string(copied.paths.size()) + " prim(s)");
  _copiedPrims = std::move(copied);
  return true;
}

bool Workspace::_PastePrims()
{
  if (_stage == nullptr || _copiedPrims.IsEmpty()) {
    return false;
  }

  pxr::SdfPathVector pasted;
  const bool changed = _RecordStageEdit("Paste", [&] {
    pasted = scene::PasteStagePrims(_stage, _copiedPrims);
    return !pasted.empty();
  });
  if (!changed) {
    logging::Logger::Error("Paste: failed to paste the copied prims");
    return true;
  }
  scene::SetStageSelectedPrimPaths(_stage, pasted);
  return true;
}

void Workspace::_UpdateLayout(uint32_t width, uint32_t height)
{
  const VkRect2D windowBounds{{0, 0}, {width, height}};

  const uint32_t top = std::min(height, static_cast<uint32_t>(std::ceil(_menuBar.GetHeight() * _ContentScale())));
  // The menu bar spans the whole window so its dropdowns can overlap the panels.
  _menuBar.SetBounds(windowBounds);

  // Panels are laid out in the area below the menu bar.
  _bounds = VkRect2D{{0, static_cast<int32_t>(top)}, {width, height - top}};
  _viewStructure.UpdateLayout(_bounds);
  // The context menu draws at window-space cursor positions, so it keeps the full window.
  _contextMenuPanel.SetBounds(windowBounds);
  _dialogPanel.SetBounds(windowBounds);
  if (ui::ModalDialog* dialog = _OpenModalDialog(); dialog != nullptr) {
    dialog->SetBounds(_dialogPanel.GetContentWidth(), _dialogPanel.GetContentHeight());
  }
}

float Workspace::_ContentScale() const
{
  if (_window == nullptr) {
    return 1.0f;
  }
  float scaleX = 1.0f;
  float scaleY = 1.0f;
  glfwGetWindowContentScale(_window, &scaleX, &scaleY);
  return std::max({scaleX, scaleY, 1.0f});
}

void Workspace::_RenderOverlayPanel(ui::Panel& panel)
{
  _vulkanDevice.BeginSecondaryCommandBuffer(panel.GetCommandBuffer());
  panel.RecordRenderCommands(_vulkanDevice);
  _vulkanDevice.EndSecondaryCommandBuffer(panel.GetCommandBuffer());
  _vulkanDevice.ExecuteSecondaryCommandBuffer(panel.GetCommandBuffer());
}

void Workspace::_ConfigurePanel(ui::Panel& panel)
{
  if (panel.GetStage() != _stage) {
    panel.SetStage(_stage);
  }
  panel.SetPlaybackState(_playbackState);
  panel.SetClipboard(_clipboard);

  panel.SetCursorCaptureCallback([this, capturing = &panel](bool captured) {
    if (_window == nullptr) {
      return;
    }

    if (captured) {
      _capturedPanel = capturing;
      _focusedPanel = capturing;
      glfwSetInputMode(_window, GLFW_CURSOR, GLFW_CURSOR_DISABLED);
      glfwSetCursor(_window, nullptr);
    }
    else if (_capturedPanel == capturing) {
      _capturedPanel = nullptr;
      glfwSetInputMode(_window, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
    }
  });
}

void Workspace::_ReleaseCursorCapture()
{
  if (_capturedPanel == nullptr || _window == nullptr) {
    _capturedPanel = nullptr;
    return;
  }

  _capturedPanel = nullptr;
  glfwSetInputMode(_window, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
}

bool Workspace::_InstallRequestedPanelReplacement(ui::View& view)
{
  ui::Panel* currentPanel = view.GetPanel();
  if (currentPanel == nullptr) {
    return false;
  }

  std::unique_ptr<ui::Panel> replacement = currentPanel->TakeRequestedPanelReplacement();
  if (replacement == nullptr) {
    return false;
  }

  // Menu items may capture the panel that is about to be destroyed.
  _CloseContextMenu();
  currentPanel->ReleaseRenderResources(_vulkanDevice);
  if (_capturedPanel == currentPanel) {
    _ReleaseCursorCapture();
  }
  if (_focusedPanel == currentPanel) {
    _focusedPanel = nullptr;
  }
  if (_pointerPanel == currentPanel) {
    _pointerPanel = nullptr;
  }
  if (!view.SetPanel(std::move(replacement))) {
    return false;
  }

  _viewStructure.UpdateLayout(_bounds);
  _RefreshActivePanels();
  if (ui::Panel* newPanel = view.GetPanel(); newPanel != nullptr) {
    _ConfigurePanel(*newPanel);
  }
  return true;
}

void Workspace::_RefreshActivePanels()
{
  _activePanels.clear();
  _viewStructure.CollectActivePanels(_activePanels);
}

void Workspace::_RebuildActivePanels()
{
  // Menu items may capture panels or views that no longer exist.
  _CloseContextMenu();
  _RefreshActivePanels();

  for (ui::Panel* panel : _activePanels) {
    if (panel != nullptr) {
      _ConfigurePanel(*panel);
    }
  }
}

void Workspace::_ReleaseActivePanelRenderResources()
{
  _ReleaseCursorCapture();
  _focusedPanel = nullptr;
  _pointerPanel = nullptr;

  std::vector<ui::Panel*> panels;
  _viewStructure.CollectActivePanels(panels);

  for (ui::Panel* panel : panels) {
    if (panel != nullptr) {
      panel->ReleaseRenderResources(_vulkanDevice);
    }
  }
}

void Workspace::_OpenContextMenu(std::vector<ui::ContextMenuItem> items)
{
  _pointerPanel = nullptr;
  _draggingSplit = nullptr;

  // Cursor positions are framebuffer pixels; the overlay panel draws in content units.
  _contextMenu.Open(std::move(items),
                    _contextMenuPanel.ToLocalX(_cursorX),
                    _contextMenuPanel.ToLocalY(_cursorY),
                    _contextMenuPanel.GetContentWidth(),
                    _contextMenuPanel.GetContentHeight());
}

void Workspace::_CloseContextMenu()
{
  _contextMenu.Close();
}

void Workspace::_UpdateContextMenuHover(double cursorX, double cursorY)
{
  _contextMenu.OnCursorPos(_contextMenuPanel.ToLocalX(cursorX), _contextMenuPanel.ToLocalY(cursorY));
}

bool Workspace::_HandleContextMenuMouseButton(int button, int action)
{
  if (button == GLFW_MOUSE_BUTTON_RIGHT && action == GLFW_PRESS) {
    const bool wasOpen = _contextMenu.IsOpen();
    _CloseContextMenu();

    if (ui::View* splitHit = _viewStructure.FindSplitAt(_cursorX, _cursorY); splitHit != nullptr) {
      _OpenContextMenu({
          ui::ContextMenuItem{"Split",
                              [this, splitHit]() {
                                _ApplySplitChange(
                                    [splitHit]() { return splitHit->InsertViewAtSplitBorderPreferLargerSide(); });
                              }},
          ui::ContextMenuItem{
              "Unify",
              [this, splitHit]() { _ApplySplitChange([splitHit]() { return splitHit->CollapseToFirstChild(); }); }},
      });
      return true;
    }

    // A right-click that only closes an open menu does nothing else. Otherwise the panel gets the event
    // first and the panel context menu is the fallback (see OnMouseButton).
    return wasOpen;
  }

  return _contextMenu.OnMouseButton(button, action);
}

bool Workspace::_OpenPanelContextMenu(ui::Panel& panel)
{
  std::vector<ui::ContextMenuItem> items;
  if (!panel.BuildContextMenu(panel.ToLocalX(_cursorX), panel.ToLocalY(_cursorY), items) || items.empty()) {
    return false;
  }

  _focusedPanel = &panel;
  _OpenContextMenu(std::move(items));
  return true;
}

void Workspace::_ApplySplitChange(const std::function<bool()>& change)
{
  _ReleaseActivePanelRenderResources();
  const bool changed = change();

  _pointerPanel = nullptr;
  _hoveredSplit = nullptr;
  _draggingSplit = nullptr;

  if (changed) {
    _viewStructure.UpdateLayout(_bounds);
  }
  _RebuildActivePanels();
}

void Workspace::SetStage(pxr::UsdStageRefPtr stage)
{
  _SetStageAndUpdateCache(std::move(stage));
  if (_playbackState != nullptr) {
    _playbackState->SetStage(_stage);
  }
  _clipboard->SetStage(_stage);
  _RebuildActivePanels();
}

ui::functions::Clipboard& Workspace::GetClipboard()
{
  return *_clipboard;
}

bool Workspace::Undo()
{
  if (!_clipboard->Undo()) {
    return false;
  }
  _OnClipboardRestored();
  return true;
}

bool Workspace::Redo()
{
  if (!_clipboard->Redo()) {
    return false;
  }
  _OnClipboardRestored();
  return true;
}

void Workspace::_SetStageAndUpdateCache(pxr::UsdStageRefPtr stage)
{
  pxr::UsdStageCache& cache = pxr::UsdUtilsStageCache::Get();
  if (_stage != nullptr && _stage != stage) {
    cache.Erase(_stage);
  }
  _stage = std::move(stage);
  if (_stage != nullptr) {
    cache.Insert(_stage);
  }
}

void Workspace::_OnClipboardRestored()
{
  if (_stage == nullptr) {
    return;
  }

  // Drop selected prims that no longer exist after the restore (e.g. undoing an import).
  scene::PruneStageSelection(_stage);

  NotifyStageContentsChanged();
}

void Workspace::NotifyStageContentsChanged()
{
  for (ui::Panel* panel : _activePanels) {
    if (panel != nullptr) {
      panel->OnStageContentsChanged();
    }
  }
}

const std::vector<ui::Panel*>& Workspace::GetActivePanels() const
{
  return _activePanels;
}

ui::View& Workspace::GetRootView()
{
  return _viewStructure;
}

const ui::View& Workspace::GetRootView() const
{
  return _viewStructure;
}

pxr::UsdStageRefPtr Workspace::GetStage() const
{
  return _stage;
}

bool Workspace::SwapViews(double firstCursorX, double firstCursorY, double secondCursorX, double secondCursorY)
{
  ui::View* firstView = _FindView(firstCursorX, firstCursorY);
  ui::View* secondView = _FindView(secondCursorX, secondCursorY);
  if (firstView == nullptr || secondView == nullptr || firstView == secondView) {
    return false;
  }

  _ReleaseActivePanelRenderResources();
  firstView->SwapWith(*secondView);
  _viewStructure.UpdateLayout(_bounds);
  _RebuildActivePanels();
  return true;
}

ui::View* Workspace::_FindView(double cursorX, double cursorY)
{
  return _viewStructure.FindViewAt(cursorX, cursorY);
}

}  // namespace wolfi::app
