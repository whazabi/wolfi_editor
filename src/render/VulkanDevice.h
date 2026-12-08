#pragma once

#include "render/DrawCommands.h"

#include <array>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#if defined(_WIN32)
#  if !defined(WIN32_LEAN_AND_MEAN)
#    define WIN32_LEAN_AND_MEAN
#  endif
#  if !defined(VK_USE_PLATFORM_WIN32_KHR)
#    define VK_USE_PLATFORM_WIN32_KHR
#  endif
#  include <Windows.h>
#  if defined(DrawText)
#    undef DrawText
#  endif
#endif

#define GLFW_INCLUDE_VULKAN
#include <GLFW/glfw3.h>

#include <pxr/base/gf/matrix4d.h>
#include <pxr/imaging/hgiVulkan/hgi.h>

namespace msdfgen {
class FreetypeHandle;
class FontHandle;
}  // namespace msdfgen

namespace wolfi::render {

// A camera described by its world-space frame rather than by matrices, so shaders can build per-pixel
// rays without inverting a (possibly ill-conditioned) view-projection matrix in float32. This matters
// when the near plane is very small. Assumes a symmetric (on-axis) frustum.
struct CameraRayFrame {
  float eye[3] = {0.0f, 0.0f, 0.0f};
  float forward[3] = {0.0f, 0.0f, -1.0f};
  // Camera right/up scaled by 1 / P[0][0] and 1 / P[1][1]: the per-NDC-unit ray offset (perspective) or
  // origin offset (orthographic).
  float right[3] = {1.0f, 0.0f, 0.0f};
  float up[3] = {0.0f, 1.0f, 0.0f};
  float nearPlane = 0.1f;
  float farPlane = 1000.0f;
  bool orthographic = false;
};

// Builds a CameraRayFrame from a Gf view matrix and a GL-style projection matrix (as produced by GfFrustum).
// Everything is derived in double precision before narrowing to float.
[[nodiscard]] CameraRayFrame BuildCameraRayFrame(const pxr::GfMatrix4d& viewMatrix,
                                                 const pxr::GfMatrix4d& projectionMatrix);

enum class ViewportGizmoMode { None = 0, Move = 1, Rotate = 2, Scale = 3 };

// Parameters for VulkanDevice::RecordViewportComposite, which draws the Hydra output with the procedural
// ground grid and the transform gizmo on top.
struct ViewportCompositeParams {
  CameraRayFrame camera;
  // Whether the descriptor set's depth binding holds Hydra depth. Without it the grid is off and the
  // gizmo is drawn without occlusion.
  bool depthValid = true;
  // Physical pixels per UI point, for line widths.
  float pixelScale = 1.0f;

  float gridSpacing = 1.0f;
  float gridOpacity = 1.0f;
  bool gridEnabled = true;

  ViewportGizmoMode gizmoMode = ViewportGizmoMode::None;
  // Gizmo pivot relative to the camera position (subtracted in double precision by the caller).
  float gizmoCenter[3] = {0.0f, 0.0f, 0.0f};
  // Axis length / ring radius in world units.
  float gizmoSize = 0.0f;
  // -1 for none, 0..2 for X..Z.
  int gizmoHighlightedAxis = -1;
};

class VulkanDevice {
 public:
  VulkanDevice() = default;
  ~VulkanDevice();

  // fontDirectory holds the files of every render::Font (see _FontFileName in VulkanDevice.cpp).
  void Initialize(GLFWwindow* window,
                  const std::filesystem::path& shaderDirectory,
                  const std::filesystem::path& fontDirectory,
                  uint32_t width,
                  uint32_t height);
  void Shutdown();

  [[nodiscard]] bool BeginFrame();
  void BeginRendering();
  void EndRendering();
  void EndFrame();
  void Resize(uint32_t width, uint32_t height);

  [[nodiscard]] VkCommandBuffer AllocateSecondaryCommandBuffer();
  void FreeSecondaryCommandBuffer(VkCommandBuffer commandBuffer);
  void BeginSecondaryCommandBuffer(VkCommandBuffer commandBuffer) const;
  void RecordPanelCommands(VkCommandBuffer commandBuffer,
                           const std::vector<RectCommand>& rectCommands,
                           const std::vector<TextCommand>& textCommands,
                           const std::vector<ImageCommand>& imageCommands,
                           const VkViewport& viewport,
                           const VkRect2D& scissor) const;
  void EndSecondaryCommandBuffer(VkCommandBuffer commandBuffer) const;
  void ExecuteSecondaryCommandBuffer(VkCommandBuffer commandBuffer) const;
  // Width of the longest line, using the same glyph advances as text rendering.
  [[nodiscard]] float MeasureTextWidth(std::string_view text, float pixelSize) const;
  // Returns a cached GPU image for an SVG or PNG file, loading and uploading it on first use.
  // SVGs are rasterized at pixelWidth x pixelHeight; PNGs keep their native size and are cached per path.
  // Returns kInvalidImage if the file cannot be loaded (the failure is cached and logged once).
  [[nodiscard]] ImageHandle AcquireImage(const std::filesystem::path& path, uint32_t pixelWidth, uint32_t pixelHeight);
  // Transitions a Hydra AOV texture (color or depth) for sampling and returns its image view. The original
  // layout is restored at the end of the frame.
  [[nodiscard]] VkImageView PrepareHydraTexture(const pxr::HgiTextureHandle& texture);
  void FreeDescriptorSet(VkDescriptorSet descriptorSet) const;
  // Descriptor set with binding 0 = Hydra color, binding 1 = Hydra depth.
  [[nodiscard]] VkDescriptorSet AllocateViewportDescriptorSet() const;
  void UpdateViewportDescriptor(VkDescriptorSet descriptorSet, VkImageView colorView, VkImageView depthView) const;
  // Draws the Hydra color output over the current viewport with the ground grid and the transform gizmo
  // composited on top, both occluded by Hydra depth (see viewport_composite.slang).
  void RecordViewportComposite(VkCommandBuffer commandBuffer,
                               VkDescriptorSet descriptorSet,
                               const ViewportCompositeParams& params) const;

  [[nodiscard]] VkInstance GetInstance() const
  {
    return _instance;
  }
  [[nodiscard]] VkDevice GetDevice() const
  {
    return _device;
  }
  [[nodiscard]] VkPhysicalDevice GetPhysicalDevice() const
  {
    return _physicalDevice;
  }
  [[nodiscard]] uint32_t GetGfxQueueFamilyIndex() const
  {
    return _queueFamilies.graphicsFamily;
  }
  [[nodiscard]] VmaAllocator GetAllocator() const
  {
    return _allocator;
  }
  [[nodiscard]] VkSurfaceKHR GetSurface() const
  {
    return _surface;
  }
  [[nodiscard]] VkSwapchainKHR GetSwapchain() const
  {
    return _swapchain;
  }
  [[nodiscard]] VkCommandPool GetCommandPool() const
  {
    return _commandPool;
  }
  [[nodiscard]] VkDescriptorPool GetDescriptorPool() const
  {
    return _descriptorPool;
  }
  [[nodiscard]] float GetContentScale() const
  {
    return _contentScale;
  }
  // Horizontal advance of `text` drawn at pixelSize with `font` (same units as pixelSize). Stops at '\n'.
  [[nodiscard]] float MeasureText(std::string_view text, float pixelSize, Font font = Font::Ui) const;
  [[nodiscard]] pxr::Hgi* GetHgi() const
  {
    return _hgi.get();
  }
  [[nodiscard]] pxr::HgiVulkan* GetHgiVulkan() const
  {
    return _hgi.get();
  }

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

  // A glyph rasterized on the CPU that still has to be copied into its atlas cell.
  struct PendingGlyph {
    uint32_t cellX = 0;
    uint32_t cellY = 0;
    std::vector<uint8_t> pixels;  // RGBA, kGlyphCellSize x kGlyphCellSize
  };

  // MSDF glyph atlas of one font. Glyphs are rasterized the first time a code point is drawn or measured
  // and copied to the GPU before the frame is submitted (_FlushPendingGlyphs). Code points the font has no
  // glyph for, or that no longer fit, resolve to '?'.
  struct FontAtlas {
    VkImage image = VK_NULL_HANDLE;
    VmaAllocation allocation = nullptr;
    VkImageView imageView = VK_NULL_HANDLE;
    VkDescriptorSet descriptorSet = VK_NULL_HANDLE;
    uint32_t width = 0;
    uint32_t height = 0;
    float lineHeight = 1.0f;
    float ascender = 0.8f;
    float pxRange = 4.0f;
    msdfgen::FreetypeHandle* freetype = nullptr;
    msdfgen::FontHandle* font = nullptr;
    std::filesystem::path fontPath;
    uint32_t nextCell = 0;
    std::unordered_map<char32_t, GlyphInfo> glyphs;
    std::vector<PendingGlyph> pending;
  };

  struct RectPushConstants {
    float rect[4];
    float color[4];
    float canvasSize[2];
    float axis[2];
  };

  struct TextPushConstants {
    float rect[4];
    float uvRect[4];
    float color[4];
    float canvasSize[2];
    float pxRange = 4.0f;
    float padding = 0.0f;
  };

  struct ImagePushConstants {
    float rect[4];
    float color[4];
    float canvasSize[2];
    float padding[2];
  };

  struct PanelImage {
    VkImage image = VK_NULL_HANDLE;
    VmaAllocation allocation = nullptr;
    VkImageView imageView = VK_NULL_HANDLE;
    VkDescriptorSet descriptorSet = VK_NULL_HANDLE;
    uint32_t width = 0;
    uint32_t height = 0;
  };

  // Must match ViewportPush in viewport_composite.slang.
  struct ViewportCompositePushConstants {
    float eye[4];
    float forward[4];
    float right[4];
    float up[4];
    float misc[4];
    float gizmo[4];
    float gizmoState[4];
  };
  static_assert(sizeof(ViewportCompositePushConstants) <= 128, "push constants exceed the guaranteed minimum");

  void _RestoreHydraLayouts();
  void _CreateHgi();
  void _AdoptHgiDevice();
  void _CreateSurface();
  void _VerifyPresentationSupport();
  void _CreateSwapchain(uint32_t width, uint32_t height);
  void _DestroySwapchain();
  void _CreateCommandPool();
  void _CreateCommandBuffer();
  void _CreateSyncObjects();
  void _CreateDescriptorPool();
  void _CreateDescriptorSetLayout();
  void _CreateSampler();
  void _CreatePipelines();
  // Descriptor set with binding 0 = a sampled image (panel images, font atlas layout).
  [[nodiscard]] VkDescriptorSet _AllocateSampledImageDescriptorSet() const;
  void _UpdateSampledImageDescriptor(VkDescriptorSet descriptorSet,
                                     VkImageView imageView,
                                     VkImageLayout imageLayout) const;
  void _DestroyPipelines();
  void _LoadFontAtlas(const std::filesystem::path& fontPath, FontAtlas& atlas);
  void _DestroyFontAtlas(FontAtlas& atlas);
  [[nodiscard]] FontAtlas& _Atlas(Font font) const;
  // Rasterizes `codepoint` into the next free cell (queued for upload). Returns false when the font has no
  // glyph for it or the atlas is full.
  bool _RasterizeGlyph(FontAtlas& atlas, char32_t codepoint) const;
  // Copies queued glyphs into the atlas images. Must not run while a submitted frame still samples them.
  void _FlushPendingGlyphs();
  void _DestroyImages();
  void _UploadRgbaImage(uint32_t width,
                        uint32_t height,
                        const uint8_t* pixels,
                        VkImage& image,
                        VmaAllocation& allocation,
                        VkImageView& imageView) const;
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
  // The glyph for `codepoint`, rasterizing it on first use; '?' when the font cannot show it.
  [[nodiscard]] GlyphInfo _ResolveGlyph(FontAtlas& atlas, char32_t codepoint) const;

  void _CreateImage(uint32_t width,
                    uint32_t height,
                    VkFormat format,
                    VkImageUsageFlags usage,
                    VkImage& image,
                    VmaAllocation& allocation) const;
  [[nodiscard]] VkImageView _CreateImageView(VkImage image, VkFormat format) const;
  void _CreateBuffer(VkDeviceSize size,
                     VkBufferUsageFlags usage,
                     VkMemoryPropertyFlags properties,
                     VkBuffer& buffer,
                     VmaAllocation& allocation) const;
  void _CopyBufferToImage(VkBuffer buffer, VkImage image, uint32_t width, uint32_t height) const;
  void _TransitionImageLayout(VkImage image, VkFormat format, VkImageLayout oldLayout, VkImageLayout newLayout) const;
  void _RecordImageBarrier(VkCommandBuffer commandBuffer,
                           VkImage image,
                           VkImageLayout oldLayout,
                           VkImageLayout newLayout) const;
  void _BeginSingleUseCommands(VkCommandBuffer& commandBuffer) const;
  void _EndSingleUseCommands(VkCommandBuffer commandBuffer) const;
  void _RecordRectDraw(VkCommandBuffer commandBuffer, const VkExtent2D& targetSize, const RectCommand& command) const;
  void _RecordTextDraw(VkCommandBuffer commandBuffer, const VkExtent2D& targetSize, const TextCommand& command) const;
  void _RecordImageDraw(VkCommandBuffer commandBuffer, const VkExtent2D& targetSize, const ImageCommand& command) const;

  GLFWwindow* _window = nullptr;
  std::filesystem::path _shaderDirectory;
  float _contentScale = 1.0f;
  std::unique_ptr<pxr::HgiVulkan> _hgi;
  VkInstance _instance = VK_NULL_HANDLE;
  VkSurfaceKHR _surface = VK_NULL_HANDLE;
  VkPhysicalDevice _physicalDevice = VK_NULL_HANDLE;
  VkDevice _device = VK_NULL_HANDLE;
  VmaAllocator _allocator = nullptr;
  VkQueue _graphicsQueue = VK_NULL_HANDLE;
  VkQueue _presentQueue = VK_NULL_HANDLE;
  QueueFamilyIndices _queueFamilies{};

  VkSwapchainKHR _swapchain = VK_NULL_HANDLE;
  VkRenderPass _renderPass = VK_NULL_HANDLE;
  std::vector<VkFramebuffer> _framebuffers;
  std::vector<VkSemaphore> _renderFinished;
  VkExtent2D _swapchainExtent{};
  std::vector<VkImage> _swapchainImages;
  std::vector<VkImageView> _swapchainImageViews;

  VkDescriptorPool _descriptorPool = VK_NULL_HANDLE;
  VkDescriptorSetLayout _sampledImageDescriptorSetLayout = VK_NULL_HANDLE;
  VkDescriptorSetLayout _viewportDescriptorSetLayout = VK_NULL_HANDLE;
  VkSampler _linearSampler = VK_NULL_HANDLE;
  VkSampler _nearestSampler = VK_NULL_HANDLE;

  VkPipelineLayout _rectPipelineLayout = VK_NULL_HANDLE;
  VkPipelineLayout _textPipelineLayout = VK_NULL_HANDLE;
  VkPipelineLayout _imagePipelineLayout = VK_NULL_HANDLE;
  VkPipelineLayout _viewportPipelineLayout = VK_NULL_HANDLE;
  VkPipeline _rectPipeline = VK_NULL_HANDLE;
  VkPipeline _textPipeline = VK_NULL_HANDLE;
  VkPipeline _imagePipeline = VK_NULL_HANDLE;
  VkPipeline _viewportPipeline = VK_NULL_HANDLE;

  VkCommandPool _commandPool = VK_NULL_HANDLE;
  VkCommandBuffer _commandBuffer = VK_NULL_HANDLE;
  FrameSync _frameSync{};
  std::vector<std::pair<pxr::HgiTextureHandle, pxr::HgiTextureUsage>> _borrowedTextures;
  // Mutable: glyphs are added lazily from const drawing/measuring paths.
  mutable std::array<FontAtlas, kFontCount> _fontAtlases{};
  // Handle N refers to _images[N - 1]; failed loads map to kInvalidImage in the lookup.
  std::vector<PanelImage> _images;
  std::unordered_map<std::string, ImageHandle> _imageLookup;

  uint32_t _activeSwapchainImageIndex = 0;
  bool _frameBegun = false;
  bool _renderingBegun = false;
};

}  // namespace wolfi::render
