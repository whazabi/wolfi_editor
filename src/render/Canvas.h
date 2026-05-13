#pragma once

#include <string>
#include <string_view>
#include <vector>

#include <vulkan/vulkan.h>

namespace wolfi::render {

class VulkanContext;

struct Color {
  float r = 1.0f;
  float g = 1.0f;
  float b = 1.0f;
  float a = 1.0f;
};

struct RectCommand {
  float x = 0.0f;
  float y = 0.0f;
  float width = 0.0f;
  float height = 0.0f;
  Color color{};
};

struct TextCommand {
  std::string text;
  float x = 0.0f;
  float y = 0.0f;
  float pixelSize = 16.0f;
  Color color{};
};

class Canvas {
 public:
  Canvas() = default;
  ~Canvas();

  void EnsureResources(VulkanContext& context, uint32_t width, uint32_t height);
  void Reset();

  void Draw(float x, float y, float width, float height, const Color& color);
  void Draw(const RectCommand& command);
  void DrawText(std::string_view text, float x, float y, float pixelSize, const Color& color);
  void SetExternalImage(VulkanContext& context,
                        VkImage image,
                        VkImageView imageView,
                        VkDescriptorSet descriptorSet,
                        uint32_t width,
                        uint32_t height);

  [[nodiscard]] uint32_t GetWidth() const;
  [[nodiscard]] uint32_t GetHeight() const;
  [[nodiscard]] float GetContentScale() const;
  [[nodiscard]] bool UsesExternalImage() const;

 private:
  friend class VulkanContext;

  void _DestroyResources();

  VulkanContext* _context = nullptr;
  uint32_t _width = 0;
  uint32_t _height = 0;
  std::vector<RectCommand> _rectCommands;
  std::vector<TextCommand> _textCommands;

  VkImage _colorImage = VK_NULL_HANDLE;
  VkDeviceMemory _colorImageMemory = VK_NULL_HANDLE;
  VkImageView _colorImageView = VK_NULL_HANDLE;
  VkFramebuffer _framebuffer = VK_NULL_HANDLE;
  VkDescriptorSet _ownedDescriptorSet = VK_NULL_HANDLE;
  VkDescriptorSet _descriptorSet = VK_NULL_HANDLE;
  VkImage _externalImage = VK_NULL_HANDLE;
  VkImageView _externalImageView = VK_NULL_HANDLE;
  bool _usesExternalImage = false;
  VkImageLayout _currentLayout = VK_IMAGE_LAYOUT_UNDEFINED;
};

inline uint32_t Canvas::GetWidth() const
{
  return _width;
}

inline uint32_t Canvas::GetHeight() const
{
  return _height;
}

inline bool Canvas::UsesExternalImage() const
{
  return _usesExternalImage;
}

}  // namespace wolfi::render
