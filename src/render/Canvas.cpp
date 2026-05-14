#include "render/Canvas.h"
#include "render/VulkanContext.h"

#include <utility>

namespace wolfi::render {

Canvas::~Canvas()
{
  _DestroyResources();
}

void Canvas::EnsureResources(VulkanContext& context, uint32_t width, uint32_t height)
{
  context.EnsureCanvasResources(*this, width, height);
}

void Canvas::Reset()
{
  _rectCommands.clear();
  _textCommands.clear();
  _descriptorSet = _ownedDescriptorSet;
  _externalImage = VK_NULL_HANDLE;
  _externalImageView = VK_NULL_HANDLE;
  _usesExternalImage = false;
}

void Canvas::Draw(float x, float y, float width, float height, const Color& color)
{
  const float s = _context != nullptr ? _context->GetContentScale() : 1.0f;
  Draw(RectCommand{x * s, y * s, width * s, height * s, color});
}

void Canvas::Draw(const RectCommand& command)
{
  _rectCommands.push_back(command);
}

void Canvas::DrawText(std::string_view text, float x, float y, float pixelSize, const Color& color)
{
  const float s = _context != nullptr ? _context->GetContentScale() : 1.0f;
  _textCommands.push_back(TextCommand{std::string(text), x * s, y * s, pixelSize * s, color});
}

void Canvas::SetExternalImage(VulkanContext& context,
                              VkImage image,
                              VkImageView imageView,
                              VkDescriptorSet descriptorSet,
                              uint32_t width,
                              uint32_t height)
{
  _context = &context;
  _width = width;
  _height = height;
  _descriptorSet = descriptorSet;
  _externalImage = image;
  _externalImageView = imageView;
  _usesExternalImage = descriptorSet != VK_NULL_HANDLE && image != VK_NULL_HANDLE && imageView != VK_NULL_HANDLE;
}

uint32_t Canvas::GetWidth() const
{
  const float s = _context != nullptr ? _context->GetContentScale() : 1.0f;
  return static_cast<uint32_t>(static_cast<float>(_width) / s);
}

uint32_t Canvas::GetHeight() const
{
  const float s = _context != nullptr ? _context->GetContentScale() : 1.0f;
  return static_cast<uint32_t>(static_cast<float>(_height) / s);
}

float Canvas::GetContentScale() const
{
  return _context != nullptr ? _context->GetContentScale() : 1.0f;
}

bool Canvas::UsesExternalImage() const
{
  return _usesExternalImage;
}

void Canvas::_DestroyResources()
{
  if (_context == nullptr) {
    _colorImage = VK_NULL_HANDLE;
    _colorImageMemory = VK_NULL_HANDLE;
    _colorImageView = VK_NULL_HANDLE;
    _framebuffer = VK_NULL_HANDLE;
    _ownedDescriptorSet = VK_NULL_HANDLE;
    _descriptorSet = VK_NULL_HANDLE;
    _externalImage = VK_NULL_HANDLE;
    _externalImageView = VK_NULL_HANDLE;
    _usesExternalImage = false;
    _width = 0;
    _height = 0;
    _currentLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    return;
  }

  _context->DestroyCanvasResources(*this);
}

}  // namespace wolfi::render
