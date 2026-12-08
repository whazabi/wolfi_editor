#pragma once

#include "geometry/Bounds.h"
#include "render/DrawCommands.h"
#include "ui/ContextMenu.h"
#include "ui/elements/button/DropdownButton.h"
#include "ui/functions/Clipboard.h"
#include "ui/functions/PanelSearch.h"
#include "ui/functions/Search.h"
#include "ui/functions/SearchBar.h"

#include <pxr/usd/usd/stage.h>

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <vulkan/vulkan.h>

#if defined(DrawText)
#  undef DrawText
#endif

namespace wolfi::render {
class VulkanDevice;
}  // namespace wolfi::render

namespace wolfi::scene {
class PlaybackState;
}  // namespace wolfi::scene

namespace wolfi::ui {

enum class PanelType { Base, Viewport, Log, Properties, StageGraph, MaterialGraph, Playback, Scripting };

struct PanelHeader {
  std::string label;
  float size = 28.0f;
};

class Panel {
 public:
  Panel();
  Panel(int x, int y, int width, int height);
  explicit Panel(const VkRect2D& bounds);
  virtual ~Panel();

  void SetBounds(int x, int y, int width, int height);
  void SetBounds(const VkRect2D& bounds);

  [[nodiscard]] int GetX() const;
  [[nodiscard]] int GetY() const;
  [[nodiscard]] int GetWidth() const;
  [[nodiscard]] int GetHeight() const;
  [[nodiscard]] const VkRect2D& GetBounds() const;
  [[nodiscard]] float GetContentScale() const;
  [[nodiscard]] float GetContentWidth() const;
  [[nodiscard]] float GetContentHeight() const;
  // Framebuffer pixels -> panel-local logical units (the space of Draw() and control hit testing).
  // Viewport picking and NDC math stay in framebuffer pixels and must not use these.
  [[nodiscard]] float ToLocalX(double x) const;
  [[nodiscard]] float ToLocalY(double y) const;
  [[nodiscard]] VkCommandBuffer GetCommandBuffer() const;
  [[nodiscard]] const std::vector<render::RectCommand>& GetRectCommands() const;
  [[nodiscard]] const std::vector<render::TextCommand>& GetTextCommands() const;
  [[nodiscard]] const std::vector<render::ImageCommand>& GetImageCommands() const;
  [[nodiscard]] virtual PanelType GetPanelType() const;
  [[nodiscard]] std::unique_ptr<Panel> TakeRequestedPanelReplacement();
  // True once after the panel modified the stage itself (see NotifyStageEdited()).
  [[nodiscard]] bool TakeStageEdited();
  // Called when the panel starts (true) or stops (false) capturing the cursor, e.g. for fly navigation.
  // While captured, the owner should hide the cursor and route all cursor input to this panel.
  void SetCursorCaptureCallback(std::function<void(bool captured)> callback);

  void EnsureRenderResources(render::VulkanDevice& device);
  virtual void ReleaseRenderResources(render::VulkanDevice& device);
  void ResetCommands();
  void Draw(float x, float y, float width, float height, const render::Color& color);
  void Draw(const render::RectCommand& command);
  void Draw(const Bounds& bounds, const render::Color& color);
  // Draws a frame of the given thickness along the inside edges of bounds.
  void DrawBorder(const Bounds& bounds, float thickness, const render::Color& color);
  void DrawText(std::string_view text, float x, float y, float pixelSize, const render::Color& color);
  void DrawText(
      std::string_view text, float x, float y, float pixelSize, const render::Color& color, render::Font font);
  // Width of the longest line of `text` in panel-local units when drawn at pixelSize.
  [[nodiscard]] float MeasureTextWidth(std::string_view text,
                                       float pixelSize,
                                       render::Font font = render::Font::Ui) const;
  // Draws an SVG or PNG file into the given rect (panel-local units, scaled like Draw/DrawText).
  // The texel color is multiplied by tint, so white SVG icons take on the tint color.
  void DrawImage(const std::filesystem::path& path,
                 float x,
                 float y,
                 float width,
                 float height,
                 const render::Color& tint = render::Color{});
  [[nodiscard]] VkViewport GetViewport() const;
  [[nodiscard]] VkRect2D GetScissor() const;

  virtual void SetStage(pxr::UsdStageRefPtr stage);
  // Called when prims were added to or removed from the current stage in place (e.g. an import).
  virtual void OnStageContentsChanged();
  virtual void SetPlaybackState(std::shared_ptr<scene::PlaybackState> playbackState);
  // Shared undo/redo history of scene changes. Panels that modify the stage record their edits in it.
  virtual void SetClipboard(std::shared_ptr<functions::Clipboard> clipboard);
  [[nodiscard]] pxr::UsdStageRefPtr GetStage() const;
  [[nodiscard]] const std::string& GetName() const
  {
    return _header.label;
  }

  virtual void OnRenderResourcesReady(render::VulkanDevice& device);
  virtual void RenderContent(render::VulkanDevice& device);
  virtual void RecordRenderCommands(render::VulkanDevice& device);
  virtual void Draw();
  virtual void OnCursorPos(double x, double y);
  // Returns true when the panel handled the event. An unhandled right-button press opens the context menu.
  virtual bool OnMouseButton(int button, int action, int mods);
  virtual void OnScroll(double yoffset);
  virtual void OnKey(int key, int action, int mods);
  virtual void OnChar(unsigned int codepoint);
  virtual void OnTick(double deltaSeconds);

  // Input entry points used by the Workspace. They let the panel chrome (search bar) handle the event
  // first and forward everything else to the virtual On* handlers above.
  void DispatchCursorPos(double x, double y);
  // Returns true when the event was handled by the panel chrome or by OnMouseButton.
  bool DispatchMouseButton(int button, int action, int mods);
  void DispatchKey(int key, int action, int mods);
  void DispatchChar(unsigned int codepoint);

  // Fills the right-click menu for a click at panel-local (localX, localY). Only called when the panel did
  // not handle the right-button press itself. Returns false when no menu should open there. The default
  // offers "Search" below the header if SupportsSearch().
  virtual bool BuildContextMenu(float localX, float localY, std::vector<ContextMenuItem>& items);

  void OpenSearch();
  void CloseSearch();
  [[nodiscard]] bool IsSearchOpen() const;
  // True while the panel consumes typed text (open search field, focused text editor). The Workspace then
  // leaves keys with global bindings (Ctrl+Z, Delete) to the panel.
  [[nodiscard]] virtual bool WantsTextInput() const;
  // Set by the Workspace every frame: true while key events go to this panel.
  void SetHasKeyboardFocus(bool focused)
  {
    _hasKeyboardFocus = focused;
  }
  [[nodiscard]] bool HasKeyboardFocus() const
  {
    return _hasKeyboardFocus;
  }

 protected:
  // --- Search customization hooks -------------------------------------------------------------
  [[nodiscard]] virtual bool SupportsSearch() const;
  // Adds every searchable item of the panel. Non-const so panels can lazily build their data here.
  virtual void CollectSearchCandidates(std::vector<functions::SearchCandidate>& out);
  [[nodiscard]] virtual bool MatchesSearch(const functions::SearchCandidate& candidate, std::string_view query) const;
  // Makes the active match visible (expand, scroll, frame). Called when the active match changes.
  virtual void RevealSearchMatch(const std::string& id);

  // Call after this panel modified the stage contents; the Workspace then tells all panels
  // (OnStageContentsChanged) so they pick up the change.
  void NotifyStageEdited();
  // Call when the panel starts or stops capturing the cursor (see SetCursorCaptureCallback()).
  void NotifyCursorCaptureChanged(bool captured);

  void InvalidateSearchResults();
  void RefreshSearchResults();
  [[nodiscard]] bool IsSearchMatch(const std::string& id) const;
  [[nodiscard]] bool IsActiveSearchMatch(const std::string& id) const;
  [[nodiscard]] const functions::PanelSearch& GetSearch() const;
  // Top of the content area: below the header and, while open, the search bar.
  [[nodiscard]] float GetContentTop() const;
  // Last cursor position in panel-local logical units. DispatchCursorPos() updates it before calling
  // OnCursorPos(), so overrides and later mouse/scroll handlers can read it instead of keeping a copy.
  [[nodiscard]] float GetCursorLocalX() const;
  [[nodiscard]] float GetCursorLocalY() const;

  void DrawHeader();
  void DrawHeaderDropdown();
  void UpdateHeaderDropdownHover(double x, double y);
  [[nodiscard]] bool HandleHeaderMouseButton(int button, int action, int mods);

  pxr::UsdStageRefPtr _stage;
  std::shared_ptr<scene::PlaybackState> _playbackState;
  std::shared_ptr<functions::Clipboard> _clipboard;
  PanelHeader _header;
  VkRect2D _bounds{};
  render::VulkanDevice* _device = nullptr;
  VkCommandBuffer _commandBuffer = VK_NULL_HANDLE;
  std::vector<render::RectCommand> _rectCommands;
  std::vector<render::TextCommand> _textCommands;
  std::vector<render::ImageCommand> _imageCommands;

 private:
  void _ConfigureHeaderDropdown();
  void _LayoutHeaderDropdown();

  void _ApplySearchKeyResult(functions::SearchKeyResult result);

  DropdownButton _headerDropdown;
  functions::PanelSearch _search;
  functions::SearchBar _searchBar;
  std::optional<PanelType> _requestedPanelType;
  std::function<void(bool)> _cursorCaptureCallback;
  bool _stageEdited = false;
  bool _hasKeyboardFocus = false;
  float _lastLocalX = -1.0f;
  float _lastLocalY = -1.0f;
};

}  // namespace wolfi::ui
