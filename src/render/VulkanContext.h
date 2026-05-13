#pragma once

#include "render/Canvas.h"

#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

#define GLFW_INCLUDE_VULKAN
#include <GLFW/glfw3.h>

namespace wolfi::ui {
class Panel;
struct PanelBounds;
}  // namespace wolfi::ui

namespace wolfi::render {

class VulkanContext {
 public:
  VulkanContext() = default;
  ~VulkanContext();

  void Initialize(GLFWwindow* window,
                  const std::filesystem::path& shaderDirectory,
                  const std::filesystem::path& fontPath,
                  uint32_t width,
                  uint32_t height);
  void Shutdown();

  [[nodiscard]] bool BeginFrame();
  void RenderCanvas(Canvas& canvas);
  void BeginCompositePass();
  void ComposeCanvas(const Canvas& canvas, const wolfi::ui::PanelBounds& panelBounds);
  void EndFrame();
  void Resize(uint32_t width, uint32_t height);

  void EnsureCanvasResources(Canvas& canvas, uint32_t width, uint32_t height);
  void DestroyCanvasResources(Canvas& canvas);
  void CreatePixelTransferableImage(uint32_t width,
                                    uint32_t height,
                                    VkImage& image,
                                    VkDeviceMemory& memory,
                                    VkImageView& imageView);
  void DestroyPixelTransferableImage(VkImage& image, VkDeviceMemory& memory, VkImageView& imageView);
  [[nodiscard]] VkDescriptorSet CreateSampledImageDescriptorSet(VkImageView imageView);
  void FreeDescriptorSet(VkDescriptorSet& descriptorSet);
  void UploadImagePixels(VkImage image,
                         VkImageLayout& layout,
                         const void* rgba8Pixels,
                         uint32_t width,
                         uint32_t height);

  [[nodiscard]] float GetContentScale() const { return _contentScale; }

 private:
  struct QueueFamilyIndices {
    uint32_t graphicsFamily = UINT32_MAX;
    uint32_t presentFamily = UINT32_MAX;

    [[nodiscard]] bool IsComplete() const
    {
      return graphicsFamily != UINT32_MAX && presentFamily != UINT32_MAX;
    }
  };

  struct SwapchainSupportDetails {
    VkSurfaceCapabilitiesKHR capabilities{};
    std::vector<VkSurfaceFormatKHR> formats;
    std::vector<VkPresentModeKHR> presentModes;
  };

  struct FrameSync {
    VkSemaphore imageAvailable = VK_NULL_HANDLE;
    VkSemaphore renderFinished = VK_NULL_HANDLE;
    VkFence inFlight = VK_NULL_HANDLE;
  };

  struct GlyphInfo {
    float planeLeft = 0.0f;
    float planeBottom = 0.0f;
    float planeRight = 0.0f;
    float planeTop = 0.0f;
    float advance = 0.0f;
    float u0 = 0.0f;
    float v0 = 0.0f;
    float u1 = 0.0f;
    float v1 = 0.0f;
  };

  struct FontAtlas {
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkImageView imageView = VK_NULL_HANDLE;
    VkDescriptorSet descriptorSet = VK_NULL_HANDLE;
    uint32_t width = 0;
    uint32_t height = 0;
    float lineHeight = 1.0f;
    float ascender = 0.8f;
    float pxRange = 4.0f;
    std::unordered_map<char, GlyphInfo> glyphs;
  };

  struct RectPushConstants {
    float rect[4];
    float color[4];
    float canvasSize[2];
    float padding[2];
  };

  struct TextPushConstants {
    float rect[4];
    float uvRect[4];
    float color[4];
    float canvasSize[2];
    float pxRange = 4.0f;
    float padding = 0.0f;
  };

  struct ComposePushConstants {
    float rect[4];
    float targetSize[2];
    float padding[2];
  };

  void _CreateInstance();
  void _CreateSurface();
  void _PickPhysicalDevice();
  void _CreateLogicalDevice();
  void _CreateSwapchain(uint32_t width, uint32_t height);
  void _DestroySwapchain();
  void _CreateSwapchainRenderPass();
  void _CreatePanelRenderPass();
  void _CreateSwapchainImageViews();
  void _CreateSwapchainFramebuffers();
  void _CreateCommandPool();
  void _CreateCommandBuffer();
  void _CreateSyncObjects();
  void _CreateDescriptorPool();
  void _CreateDescriptorSetLayout();
  void _CreateSampler();
  void _CreatePipelines();
  void _DestroyPipelines();
  void _LoadFontAtlas(const std::filesystem::path& fontPath);
  void _DestroyFontAtlas();
  void _RecreateSwapchain(uint32_t width, uint32_t height);

  [[nodiscard]] QueueFamilyIndices _FindQueueFamilies(VkPhysicalDevice device) const;
  [[nodiscard]] SwapchainSupportDetails _QuerySwapchainSupport(VkPhysicalDevice device) const;
  [[nodiscard]] uint32_t _FindMemoryType(uint32_t typeFilter, VkMemoryPropertyFlags properties) const;
  [[nodiscard]] VkShaderModule _CreateShaderModule(const std::filesystem::path& shaderPath) const;
  [[nodiscard]] VkExtent2D _ChooseSwapchainExtent(uint32_t width,
                                                  uint32_t height,
                                                  const VkSurfaceCapabilitiesKHR& capabilities) const;
  [[nodiscard]] VkSurfaceFormatKHR _ChooseSurfaceFormat(const std::vector<VkSurfaceFormatKHR>& formats) const;
  [[nodiscard]] VkPresentModeKHR _ChoosePresentMode(const std::vector<VkPresentModeKHR>& presentModes) const;
  [[nodiscard]] GlyphInfo _ResolveGlyph(char codepoint) const;

  void _CreateImage(uint32_t width,
                    uint32_t height,
                    VkFormat format,
                    VkImageUsageFlags usage,
                    VkImage& image,
                    VkDeviceMemory& memory) const;
  [[nodiscard]] VkImageView _CreateImageView(VkImage image, VkFormat format) const;
  void _CreateBuffer(VkDeviceSize size,
                     VkBufferUsageFlags usage,
                     VkMemoryPropertyFlags properties,
                     VkBuffer& buffer,
                     VkDeviceMemory& memory) const;
  void _CopyBufferToImage(VkBuffer buffer, VkImage image, uint32_t width, uint32_t height) const;
  void _TransitionImageLayout(VkImage image, VkFormat format, VkImageLayout oldLayout, VkImageLayout newLayout) const;
  void _RecordImageBarrier(VkCommandBuffer commandBuffer,
                           VkImage image,
                           VkImageLayout oldLayout,
                           VkImageLayout newLayout) const;
  void _BeginSingleUseCommands(VkCommandBuffer& commandBuffer) const;
  void _EndSingleUseCommands(VkCommandBuffer commandBuffer) const;
  void _BeginRenderPass(VkCommandBuffer commandBuffer,
                        VkRenderPass renderPass,
                        VkFramebuffer framebuffer,
                        VkExtent2D extent,
                        const VkClearColorValue& clearColor) const;
  void _RecordRectDraw(VkCommandBuffer commandBuffer, const Canvas& canvas, const RectCommand& command) const;
  void _RecordTextDraw(VkCommandBuffer commandBuffer, const Canvas& canvas, const TextCommand& command) const;

  GLFWwindow* _window = nullptr;
  std::filesystem::path _shaderDirectory;
  float _contentScale = 1.0f;
  VkInstance _instance = VK_NULL_HANDLE;
  VkSurfaceKHR _surface = VK_NULL_HANDLE;
  VkPhysicalDevice _physicalDevice = VK_NULL_HANDLE;
  VkDevice _device = VK_NULL_HANDLE;
  VkQueue _graphicsQueue = VK_NULL_HANDLE;
  VkQueue _presentQueue = VK_NULL_HANDLE;
  QueueFamilyIndices _queueFamilies{};

  VkSwapchainKHR _swapchain = VK_NULL_HANDLE;
  VkFormat _swapchainImageFormat = VK_FORMAT_UNDEFINED;
  VkExtent2D _swapchainExtent{};
  std::vector<VkImage> _swapchainImages;
  std::vector<VkImageView> _swapchainImageViews;
  std::vector<VkFramebuffer> _swapchainFramebuffers;

  VkRenderPass _swapchainRenderPass = VK_NULL_HANDLE;
  VkRenderPass _panelRenderPass = VK_NULL_HANDLE;
  VkDescriptorPool _descriptorPool = VK_NULL_HANDLE;
  VkDescriptorSetLayout _sampledImageDescriptorSetLayout = VK_NULL_HANDLE;
  VkSampler _linearSampler = VK_NULL_HANDLE;

  VkPipelineLayout _rectPipelineLayout = VK_NULL_HANDLE;
  VkPipelineLayout _textPipelineLayout = VK_NULL_HANDLE;
  VkPipelineLayout _composePipelineLayout = VK_NULL_HANDLE;
  VkPipeline _rectPipeline = VK_NULL_HANDLE;
  VkPipeline _textPipeline = VK_NULL_HANDLE;
  VkPipeline _composePipeline = VK_NULL_HANDLE;

  VkCommandPool _commandPool = VK_NULL_HANDLE;
  VkCommandBuffer _commandBuffer = VK_NULL_HANDLE;
  FrameSync _frameSync{};
  FontAtlas _fontAtlas{};

  uint32_t _activeSwapchainImageIndex = 0;
  bool _frameBegun = false;
  bool _compositePassBegun = false;
};

}  // namespace wolfi::render
