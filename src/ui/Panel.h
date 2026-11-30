#pragma once

#include "render/DrawCommands.h"
#include "ui/button/DropdownButton.h"

#include <pxr/usd/usd/stage.h>

#if defined(DrawText)
#  undef DrawText
#endif

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <vulkan/vulkan.h>

namespace wolfi::render {
class VulkanDevice;
}  // namespace wolfi::render

namespace wolfi::scene {
class PlaybackState;
}  // namespace wolfi::scene

namespace wolfi::ui {

enum class PanelType { Base, Viewport, Log, Properties, StageGraph, MaterialGraph, Playback };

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
  [[nodiscard]] VkCommandBuffer GetCommandBuffer() const;
  [[nodiscard]] const std::vector<render::RectCommand>& GetRectCommands() const;
  [[nodiscard]] const std::vector<render::TextCommand>& GetTextCommands() const;
  [[nodiscard]] const std::vector<render::ImageCommand>& GetImageCommands() const;
  [[nodiscard]] virtual PanelType GetPanelType() const;
  [[nodiscard]] std::unique_ptr<Panel> TakeRequestedPanelReplacement();

  void EnsureRenderResources(render::VulkanDevice& device);
  virtual void ReleaseRenderResources(render::VulkanDevice& device);
  void ResetCommands();
  void Draw(float x, float y, float width, float height, const render::Color& color);
  void Draw(const render::RectCommand& command);
  void DrawText(std::string_view text, float x, float y, float pixelSize, const render::Color& color);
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
  virtual void OnMouseButton(int button, int action, int mods);
  virtual void OnScroll(double yoffset);
  virtual void OnKey(int key, int action, int mods);
  virtual void OnTick(double deltaSeconds);

 protected:
  void DrawHeader();
  void DrawHeaderDropdown();
  void UpdateHeaderDropdownHover(double x, double y);
  [[nodiscard]] bool HandleHeaderMouseButton(int button, int action, int mods);

  pxr::UsdStageRefPtr _stage;
  std::shared_ptr<scene::PlaybackState> _playbackState;
  PanelHeader _header;
  VkRect2D _bounds{};
  render::VulkanDevice* _device = nullptr;
  VkCommandBuffer _commandBuffer = VK_NULL_HANDLE;
  std::vector<render::RectCommand> _rectCommands;
  std::vector<render::TextCommand> _textCommands;
  std::vector<render::ImageCommand> _imageCommands;

 private:
  struct PanelTypeOption {
    PanelType type;
    std::string_view label;
  };

  void _ConfigureHeaderDropdown();
  void _LayoutHeaderDropdown();
  [[nodiscard]] bool _HeaderDropdownHasPointer() const;
  [[nodiscard]] static const std::vector<PanelTypeOption>& _AvailablePanelTypes();
  [[nodiscard]] static std::unique_ptr<Panel> _CreatePanel(PanelType type);

  DropdownButton _headerDropdown;
  std::optional<PanelType> _requestedPanelType;
  float _lastLocalX = -1.0f;
  float _lastLocalY = -1.0f;
};

}  // namespace wolfi::ui
