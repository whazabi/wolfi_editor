#include "ui/Panel.h"

#include "render/VulkanDevice.h"

#include <algorithm>

namespace wolfi::ui {

namespace {

VkRect2D MakeRect(int x, int y, int width, int height)
{
  return VkRect2D{
      {static_cast<int32_t>(x), static_cast<int32_t>(y)},
      {static_cast<uint32_t>(std::max(width, 0)), static_cast<uint32_t>(std::max(height, 0))},
  };
}

}  // namespace

Panel::Panel(int x, int y, int width, int height) : _bounds(MakeRect(x, y, width, height)) {}

Panel::Panel(const VkRect2D& bounds) : _bounds(bounds) {}

Panel::~Panel() = default;

void Panel::SetBounds(int x, int y, int width, int height)
{
  _bounds = MakeRect(x, y, width, height);
}

void Panel::SetBounds(const VkRect2D& bounds)
{
  _bounds = bounds;
}

int Panel::GetX() const
{
  return static_cast<int>(_bounds.offset.x);
}

int Panel::GetY() const
{
  return static_cast<int>(_bounds.offset.y);
}

int Panel::GetWidth() const
{
  return static_cast<int>(_bounds.extent.width);
}

int Panel::GetHeight() const
{
  return static_cast<int>(_bounds.extent.height);
}

const VkRect2D& Panel::GetBounds() const
{
  return _bounds;
}

float Panel::GetContentScale() const
{
  return _device != nullptr ? _device->GetContentScale() : 1.0f;
}

float Panel::GetContentWidth() const
{
  return static_cast<float>(_bounds.extent.width) / std::max(GetContentScale(), 1.0f);
}

float Panel::GetContentHeight() const
{
  return static_cast<float>(_bounds.extent.height) / std::max(GetContentScale(), 1.0f);
}

VkCommandBuffer Panel::GetCommandBuffer() const
{
  return _commandBuffer;
}

const std::vector<render::RectCommand>& Panel::GetRectCommands() const
{
  return _rectCommands;
}

const std::vector<render::TextCommand>& Panel::GetTextCommands() const
{
  return _textCommands;
}

void Panel::EnsureRenderResources(render::VulkanDevice& device)
{
  const bool needsCommandBuffer = _commandBuffer == VK_NULL_HANDLE;
  _device = &device;
  if (needsCommandBuffer) {
    _commandBuffer = device.AllocateSecondaryCommandBuffer();
    OnRenderResourcesReady(device);
  }
}

void Panel::ReleaseRenderResources(render::VulkanDevice& device)
{
  if (_commandBuffer != VK_NULL_HANDLE) {
    device.FreeSecondaryCommandBuffer(_commandBuffer);
    _commandBuffer = VK_NULL_HANDLE;
  }
  _device = nullptr;
}

void Panel::ResetCommands()
{
  _rectCommands.clear();
  _textCommands.clear();
}

void Panel::Draw(float x, float y, float width, float height, const render::Color& color)
{
  const float scale = std::max(GetContentScale(), 1.0f);
  Draw(render::RectCommand{x * scale, y * scale, width * scale, height * scale, color});
}

void Panel::Draw(const render::RectCommand& command)
{
  _rectCommands.push_back(command);
}

void Panel::DrawText(std::string_view text, float x, float y, float pixelSize, const render::Color& color)
{
  const float scale = std::max(GetContentScale(), 1.0f);
  _textCommands.push_back(render::TextCommand{std::string(text), x * scale, y * scale, pixelSize * scale, color});
}

VkViewport Panel::GetViewport() const
{
  VkViewport viewport{};
  viewport.x = static_cast<float>(_bounds.offset.x);
  viewport.y = static_cast<float>(_bounds.offset.y);
  viewport.width = static_cast<float>(_bounds.extent.width);
  viewport.height = static_cast<float>(_bounds.extent.height);
  viewport.maxDepth = 1.0f;
  return viewport;
}

VkRect2D Panel::GetScissor() const
{
  return _bounds;
}

void Panel::SetStage(pxr::UsdStageRefPtr stage)
{
  _stage = stage;
}

pxr::UsdStageRefPtr Panel::GetStage() const
{
  return _stage;
}

void Panel::OnRenderResourcesReady(render::VulkanDevice&) {}

void Panel::RenderContent(render::VulkanDevice&) {}

void Panel::RecordRenderCommands(render::VulkanDevice& device)
{
  device.RecordPanelCommands(_commandBuffer, _rectCommands, _textCommands, GetViewport(), GetScissor());
}

void Panel::Draw()
{
  const float width = GetContentWidth();
  const float height = GetContentHeight();
  const float border = 2.0f;

  Draw(0.0f, 0.0f, width, height, render::Color{0.11f, 0.12f, 0.15f, 1.0f});
  Draw(0.0f, 0.0f, width, border, render::Color{0.28f, 0.33f, 0.42f, 1.0f});
  Draw(0.0f, 0.0f, border, height, render::Color{0.28f, 0.33f, 0.42f, 1.0f});

  if (!_header.label.empty()) {
    Draw(0.0f, 0.0f, width, _header.size, render::Color{0.15f, 0.18f, 0.23f, 1.0f});
    DrawText(_header.label.c_str(), 12.0f, 6.0f, 18.0f, render::Color{0.95f, 0.97f, 0.98f, 1.0f});
  }
}

void Panel::OnCursorPos(double, double) {}

void Panel::OnMouseButton(int, int) {}

void Panel::OnScroll(double) {}

}  // namespace wolfi::ui
