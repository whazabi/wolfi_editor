#include "render/VulkanDevice.h"

#include "logging/Logger.h"
#include "render/ImageLoader.h"

#include <pxr/imaging/hgiVulkan/commandQueue.h>
#include <pxr/imaging/hgiVulkan/device.h>
#include <pxr/imaging/hgiVulkan/instance.h>
#include <pxr/imaging/hgiVulkan/texture.h>

#include <GLFW/glfw3.h>
#if defined(__linux__)
#  define GLFW_EXPOSE_NATIVE_X11
#  include <GLFW/glfw3native.h>
#  define VK_USE_PLATFORM_XLIB_KHR
#  include <vulkan/vulkan_xlib.h>
#endif

#include <algorithm>
#include <array>
#include <iterator>
#include <pxr/base/gf/vec3d.h>

#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <vector>

#include <msdfgen-ext.h>
#include <msdfgen.h>

namespace wolfi::render {
namespace {

constexpr VkFormat kPanelColorFormat = VK_FORMAT_R8G8B8A8_UNORM;

void CheckVk(VkResult result, const char* message)
{
  if (result != VK_SUCCESS) {
    throw std::runtime_error(std::string(message) + " (VkResult=" + std::to_string(static_cast<int>(result)) + ")");
  }
}

bool DeviceSupportsExtension(VkPhysicalDevice physicalDevice, const char* extensionName)
{
  uint32_t extensionCount = 0;
  CheckVk(vkEnumerateDeviceExtensionProperties(physicalDevice, nullptr, &extensionCount, nullptr),
          "Failed to enumerate Vulkan device extensions");

  std::vector<VkExtensionProperties> extensions(extensionCount);
  CheckVk(vkEnumerateDeviceExtensionProperties(physicalDevice, nullptr, &extensionCount, extensions.data()),
          "Failed to enumerate Vulkan device extensions");

  return std::any_of(extensions.begin(), extensions.end(), [extensionName](const VkExtensionProperties& extension) {
    return std::strcmp(extension.extensionName, extensionName) == 0;
  });
}

std::vector<char> ReadBinaryFile(const std::filesystem::path& path)
{
  std::ifstream stream(path, std::ios::binary | std::ios::ate);
  if (!stream) {
    throw std::runtime_error("Failed to open shader file: " + path.string());
  }

  const std::streamsize size = stream.tellg();
  stream.seekg(0, std::ios::beg);

  std::vector<char> bytes(static_cast<size_t>(size));
  if (!stream.read(bytes.data(), size)) {
    throw std::runtime_error("Failed to read shader file: " + path.string());
  }

  return bytes;
}

float Clamp01(float value)
{
  return std::clamp(value, 0.0f, 1.0f);
}

}  // namespace

VulkanDevice::~VulkanDevice()
{
  Shutdown();
}

void VulkanDevice::Initialize(GLFWwindow* window,
                              const std::filesystem::path& shaderDirectory,
                              const std::filesystem::path& fontPath,
                              uint32_t width,
                              uint32_t height)
{
  Shutdown();

  _window = window;
  _shaderDirectory = shaderDirectory;

  float scaleX = 1.0f;
  float scaleY = 1.0f;
  glfwGetWindowContentScale(window, &scaleX, &scaleY);
  _contentScale = scaleX > scaleY ? scaleX : scaleY;

  _CreateHgi();
  _AdoptHgiDevice();
  _CreateSurface();
  _VerifyPresentationSupport();
  _CreateCommandPool();
  _CreateCommandBuffer();
  _CreateDescriptorPool();
  _CreateDescriptorSetLayout();
  _CreateSampler();
  _CreateSwapchain(width, height);
  _CreatePipelines();
  _CreateSyncObjects();
  _LoadFontAtlas(fontPath);
}

void VulkanDevice::Shutdown()
{
  if (_device == VK_NULL_HANDLE && _hgi == nullptr) {
    _window = nullptr;
    return;
  }

  if (_device != VK_NULL_HANDLE) {
    vkDeviceWaitIdle(_device);
  }

  _DestroyImages();
  _DestroyFontAtlas();
  _DestroyPipelines();
  _DestroySwapchain();

  if (_linearSampler != VK_NULL_HANDLE) {
    vkDestroySampler(_device, _linearSampler, nullptr);
    _linearSampler = VK_NULL_HANDLE;
  }
  if (_nearestSampler != VK_NULL_HANDLE) {
    vkDestroySampler(_device, _nearestSampler, nullptr);
    _nearestSampler = VK_NULL_HANDLE;
  }
  if (_sampledImageDescriptorSetLayout != VK_NULL_HANDLE) {
    vkDestroyDescriptorSetLayout(_device, _sampledImageDescriptorSetLayout, nullptr);
    _sampledImageDescriptorSetLayout = VK_NULL_HANDLE;
  }
  if (_viewportDescriptorSetLayout != VK_NULL_HANDLE) {
    vkDestroyDescriptorSetLayout(_device, _viewportDescriptorSetLayout, nullptr);
    _viewportDescriptorSetLayout = VK_NULL_HANDLE;
  }
  if (_descriptorPool != VK_NULL_HANDLE) {
    vkDestroyDescriptorPool(_device, _descriptorPool, nullptr);
    _descriptorPool = VK_NULL_HANDLE;
  }
  if (_commandPool != VK_NULL_HANDLE) {
    vkDestroyCommandPool(_device, _commandPool, nullptr);
    _commandPool = VK_NULL_HANDLE;
    _commandBuffer = VK_NULL_HANDLE;
  }
  if (_frameSync.imageAvailable != VK_NULL_HANDLE) {
    vkDestroySemaphore(_device, _frameSync.imageAvailable, nullptr);
    _frameSync.imageAvailable = VK_NULL_HANDLE;
  }
  if (_frameSync.inFlight != VK_NULL_HANDLE) {
    vkDestroyFence(_device, _frameSync.inFlight, nullptr);
    _frameSync.inFlight = VK_NULL_HANDLE;
  }

  if (_surface != VK_NULL_HANDLE) {
    vkDestroySurfaceKHR(_instance, _surface, nullptr);
    _surface = VK_NULL_HANDLE;
  }

  _hgi.reset();

  _instance = VK_NULL_HANDLE;
  _device = VK_NULL_HANDLE;
  _physicalDevice = VK_NULL_HANDLE;
  _allocator = nullptr;
  _graphicsQueue = VK_NULL_HANDLE;
  _presentQueue = VK_NULL_HANDLE;
  _frameBegun = false;
  _renderingBegun = false;
  _contentScale = 1.0f;
  _window = nullptr;
}

bool VulkanDevice::BeginFrame()
{
  if (_device == VK_NULL_HANDLE) {
    return false;
  }

  VkResult acquireResult = vkAcquireNextImageKHR(
      _device, _swapchain, UINT64_MAX, _frameSync.imageAvailable, VK_NULL_HANDLE, &_activeSwapchainImageIndex);
  if (acquireResult == VK_ERROR_OUT_OF_DATE_KHR) {
    _RestoreHydraLayouts();
    int width = 0;
    int height = 0;
    glfwGetFramebufferSize(_window, &width, &height);
    if (width > 0 && height > 0) {
      _RecreateSwapchain(static_cast<uint32_t>(width), static_cast<uint32_t>(height));
    }
    return false;
  }
  if (acquireResult != VK_SUBOPTIMAL_KHR) {
    CheckVk(acquireResult, "Failed to acquire swapchain image");
  }

  CheckVk(vkResetFences(_device, 1, &_frameSync.inFlight), "Failed to reset in-flight fence");
  CheckVk(vkResetCommandPool(_device, _commandPool, 0), "Failed to reset command pool");

  VkCommandBufferBeginInfo beginInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
  beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  CheckVk(vkBeginCommandBuffer(_commandBuffer, &beginInfo), "Failed to begin command buffer");

  _frameBegun = true;
  _renderingBegun = false;
  return true;
}

void VulkanDevice::BeginRendering()
{
  if (!_frameBegun || _renderingBegun) {
    return;
  }

  VkClearValue clear{};
  clear.color = {{0.05f, 0.06f, 0.08f, 1.0f}};
  VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
  begin.renderPass = _renderPass;
  begin.framebuffer = _framebuffers[_activeSwapchainImageIndex];
  begin.renderArea = {{0, 0}, _swapchainExtent};
  begin.clearValueCount = 1;
  begin.pClearValues = &clear;
  vkCmdBeginRenderPass(_commandBuffer, &begin, VK_SUBPASS_CONTENTS_SECONDARY_COMMAND_BUFFERS);
  _renderingBegun = true;
}

void VulkanDevice::EndRendering()
{
  if (!_renderingBegun) {
    return;
  }

  vkCmdEndRenderPass(_commandBuffer);
  _renderingBegun = false;
}

void VulkanDevice::EndFrame()
{
  if (!_frameBegun) {
    return;
  }

  if (_renderingBegun) {
    EndRendering();
  }

  CheckVk(vkEndCommandBuffer(_commandBuffer), "Failed to end command buffer");

  const VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
  VkSubmitInfo submitInfo{VK_STRUCTURE_TYPE_SUBMIT_INFO};
  submitInfo.waitSemaphoreCount = 1;
  submitInfo.pWaitSemaphores = &_frameSync.imageAvailable;
  submitInfo.pWaitDstStageMask = &waitStage;
  submitInfo.commandBufferCount = 1;
  submitInfo.pCommandBuffers = &_commandBuffer;
  submitInfo.signalSemaphoreCount = 1;
  submitInfo.pSignalSemaphores = &_renderFinished[_activeSwapchainImageIndex];

  CheckVk(vkQueueSubmit(_graphicsQueue, 1, &submitInfo, _frameSync.inFlight), "Failed to submit frame");

  VkPresentInfoKHR presentInfo{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
  presentInfo.waitSemaphoreCount = 1;
  presentInfo.pWaitSemaphores = &_renderFinished[_activeSwapchainImageIndex];
  presentInfo.swapchainCount = 1;
  presentInfo.pSwapchains = &_swapchain;
  presentInfo.pImageIndices = &_activeSwapchainImageIndex;

  const VkResult presentResult = vkQueuePresentKHR(_presentQueue, &presentInfo);
  _RestoreHydraLayouts();
  if (presentResult == VK_ERROR_OUT_OF_DATE_KHR || presentResult == VK_SUBOPTIMAL_KHR) {
    int width = 0;
    int height = 0;
    glfwGetFramebufferSize(_window, &width, &height);
    if (width > 0 && height > 0) {
      _RecreateSwapchain(static_cast<uint32_t>(width), static_cast<uint32_t>(height));
    }
  }
  else {
    CheckVk(presentResult, "Failed to present frame");
  }

  // Event callbacks and offscreen rendering can replace resources as soon as this frame returns.
  CheckVk(vkWaitForFences(_device, 1, &_frameSync.inFlight, VK_TRUE, UINT64_MAX), "Failed to wait for in-flight fence");
  _frameBegun = false;
}

void VulkanDevice::Resize(uint32_t width, uint32_t height)
{
  if (_device == VK_NULL_HANDLE || width == 0 || height == 0) {
    return;
  }

  _RecreateSwapchain(width, height);
}

VkCommandBuffer VulkanDevice::AllocateSecondaryCommandBuffer()
{
  VkCommandBuffer commandBuffer = VK_NULL_HANDLE;
  VkCommandBufferAllocateInfo allocateInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
  allocateInfo.commandPool = _commandPool;
  allocateInfo.level = VK_COMMAND_BUFFER_LEVEL_SECONDARY;
  allocateInfo.commandBufferCount = 1;
  CheckVk(vkAllocateCommandBuffers(_device, &allocateInfo, &commandBuffer), "Failed to allocate panel command buffer");
  return commandBuffer;
}

void VulkanDevice::FreeSecondaryCommandBuffer(VkCommandBuffer commandBuffer)
{
  if (_device != VK_NULL_HANDLE && _commandPool != VK_NULL_HANDLE && commandBuffer != VK_NULL_HANDLE) {
    vkFreeCommandBuffers(_device, _commandPool, 1, &commandBuffer);
  }
}

void VulkanDevice::BeginSecondaryCommandBuffer(VkCommandBuffer commandBuffer) const
{
  VkCommandBufferInheritanceInfo inheritance{VK_STRUCTURE_TYPE_COMMAND_BUFFER_INHERITANCE_INFO};
  inheritance.renderPass = _renderPass;
  inheritance.framebuffer = _framebuffers[_activeSwapchainImageIndex];

  VkCommandBufferBeginInfo beginInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
  beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT | VK_COMMAND_BUFFER_USAGE_RENDER_PASS_CONTINUE_BIT;
  beginInfo.pInheritanceInfo = &inheritance;
  CheckVk(vkBeginCommandBuffer(commandBuffer, &beginInfo), "Failed to begin panel command buffer");
}

void VulkanDevice::RecordPanelCommands(VkCommandBuffer commandBuffer,
                                       const std::vector<RectCommand>& rectCommands,
                                       const std::vector<TextCommand>& textCommands,
                                       const std::vector<ImageCommand>& imageCommands,
                                       const VkViewport& viewport,
                                       const VkRect2D& scissor) const
{
  vkCmdSetViewport(commandBuffer, 0, 1, &viewport);
  vkCmdSetScissor(commandBuffer, 0, 1, &scissor);

  const VkExtent2D targetSize{std::max(scissor.extent.width, 1u), std::max(scissor.extent.height, 1u)};

  if (!rectCommands.empty()) {
    vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, _rectPipeline);
    for (const RectCommand& command : rectCommands) {
      _RecordRectDraw(commandBuffer, targetSize, command);
    }
  }

  // Images sit between rects and text: above button/panel backgrounds, below labels.
  if (!imageCommands.empty()) {
    vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, _imagePipeline);
    ImageHandle boundImage = kInvalidImage;
    for (const ImageCommand& command : imageCommands) {
      if (command.image == kInvalidImage || command.image > _images.size()) {
        continue;
      }
      if (command.image != boundImage) {
        const VkDescriptorSet descriptorSet = _images[command.image - 1].descriptorSet;
        vkCmdBindDescriptorSets(commandBuffer,
                                VK_PIPELINE_BIND_POINT_GRAPHICS,
                                _imagePipelineLayout,
                                0,
                                1,
                                &descriptorSet,
                                0,
                                nullptr);
        boundImage = command.image;
      }
      _RecordImageDraw(commandBuffer, targetSize, command);
    }
  }

  if (!textCommands.empty()) {
    vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, _textPipeline);
    vkCmdBindDescriptorSets(commandBuffer,
                            VK_PIPELINE_BIND_POINT_GRAPHICS,
                            _textPipelineLayout,
                            0,
                            1,
                            &_fontAtlas.descriptorSet,
                            0,
                            nullptr);
    for (const TextCommand& command : textCommands) {
      _RecordTextDraw(commandBuffer, targetSize, command);
    }
  }
}

void VulkanDevice::EndSecondaryCommandBuffer(VkCommandBuffer commandBuffer) const
{
  CheckVk(vkEndCommandBuffer(commandBuffer), "Failed to end panel command buffer");
}

void VulkanDevice::ExecuteSecondaryCommandBuffer(VkCommandBuffer commandBuffer) const
{
  vkCmdExecuteCommands(_commandBuffer, 1, &commandBuffer);
}

ImageHandle VulkanDevice::AcquireImage(const std::filesystem::path& path, uint32_t pixelWidth, uint32_t pixelHeight)
{
  if (_device == VK_NULL_HANDLE || path.empty()) {
    return kInvalidImage;
  }

  const bool isVector = IsVectorImage(path);
  if (isVector && (pixelWidth == 0 || pixelHeight == 0)) {
    return kInvalidImage;
  }

  std::string key = path.lexically_normal().string();
  if (isVector) {
    key += '@' + std::to_string(pixelWidth) + 'x' + std::to_string(pixelHeight);
  }

  if (const auto found = _imageLookup.find(key); found != _imageLookup.end()) {
    return found->second;
  }

  std::optional<ImageData> data = LoadImageFile(path, pixelWidth, pixelHeight);
  if (!data) {
    _imageLookup.emplace(std::move(key), kInvalidImage);
    return kInvalidImage;
  }

  PanelImage image{};
  image.width = data->width;
  image.height = data->height;
  try {
    _UploadRgbaImage(data->width, data->height, data->rgba.data(), image.image, image.allocation, image.imageView);
    image.descriptorSet = AllocateSampledImageDescriptorSet();
  }
  catch (const std::exception& error) {
    logging::Logger::Error(std::string("[image] Failed to upload ") + path.string() + ": " + error.what());
    if (image.imageView != VK_NULL_HANDLE) {
      vkDestroyImageView(_device, image.imageView, nullptr);
    }
    if (image.image != VK_NULL_HANDLE) {
      vmaDestroyImage(_allocator, image.image, image.allocation);
    }
    _imageLookup.emplace(std::move(key), kInvalidImage);
    return kInvalidImage;
  }
  UpdateSampledImageDescriptor(image.descriptorSet, image.imageView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);

  _images.push_back(image);
  const auto handle = static_cast<ImageHandle>(_images.size());
  _imageLookup.emplace(std::move(key), handle);
  return handle;
}

VkImageView VulkanDevice::PrepareHydraTexture(const pxr::HgiTextureHandle& texture)
{
  auto* vulkanTexture = texture ? dynamic_cast<pxr::HgiVulkanTexture*>(texture.Get()) : nullptr;
  if (!vulkanTexture || vulkanTexture->GetDevice() != _hgi->GetPrimaryDevice()) {
    return VK_NULL_HANDLE;
  }
  if (vulkanTexture->GetImageLayout() != VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) {
    const auto previous = vulkanTexture->SubmitLayoutChange(pxr::HgiTextureUsageBitsShaderRead);
    _borrowedTextures.emplace_back(texture, previous);
  }
  // Submit both the producer's work and the sampling barrier on our shared graphics queue.
  _hgi->GetPrimaryDevice()->GetCommandQueue()->Flush(pxr::HgiSubmitWaitTypeNoWait);
  return vulkanTexture->GetImageView();
}

void VulkanDevice::_RestoreHydraLayouts()
{
  if (_borrowedTextures.empty()) {
    return;
  }
  // Storm's next render assumes its color and depth targets are back in attachment layout.
  for (const auto& [texture, originalUsage] : _borrowedTextures) {
    texture->SubmitLayoutChange(originalUsage);
  }
  _hgi->GetPrimaryDevice()->GetCommandQueue()->Flush(pxr::HgiSubmitWaitTypeWaitUntilCompleted);
  _borrowedTextures.clear();
}

VkDescriptorSet VulkanDevice::AllocateSampledImageDescriptorSet() const
{
  VkDescriptorSet descriptorSet = VK_NULL_HANDLE;
  VkDescriptorSetAllocateInfo allocateInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
  allocateInfo.descriptorPool = _descriptorPool;
  allocateInfo.descriptorSetCount = 1;
  allocateInfo.pSetLayouts = &_sampledImageDescriptorSetLayout;
  CheckVk(vkAllocateDescriptorSets(_device, &allocateInfo, &descriptorSet),
          "Failed to allocate sampled image descriptor set");
  return descriptorSet;
}

void VulkanDevice::FreeDescriptorSet(VkDescriptorSet descriptorSet) const
{
  if (_device != VK_NULL_HANDLE && _descriptorPool != VK_NULL_HANDLE && descriptorSet != VK_NULL_HANDLE) {
    vkFreeDescriptorSets(_device, _descriptorPool, 1, &descriptorSet);
  }
}

void VulkanDevice::UpdateSampledImageDescriptor(VkDescriptorSet descriptorSet,
                                                VkImageView imageView,
                                                VkImageLayout imageLayout) const
{
  VkDescriptorImageInfo imageInfo{};
  imageInfo.sampler = _linearSampler;
  imageInfo.imageView = imageView;
  imageInfo.imageLayout = imageLayout;

  VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
  write.dstSet = descriptorSet;
  write.dstBinding = 0;
  write.descriptorCount = 1;
  write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
  write.pImageInfo = &imageInfo;
  vkUpdateDescriptorSets(_device, 1, &write, 0, nullptr);
}

void VulkanDevice::RecordBlitImage(VkCommandBuffer commandBuffer,
                                   VkDescriptorSet descriptorSet,
                                   float width,
                                   float height) const
{
  if (descriptorSet == VK_NULL_HANDLE || width <= 0.0f || height <= 0.0f) {
    return;
  }

  vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, _blitPipeline);
  vkCmdBindDescriptorSets(
      commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, _blitPipelineLayout, 0, 1, &descriptorSet, 0, nullptr);

  BlitPushConstants pushConstants{};
  pushConstants.rect[2] = width;
  pushConstants.rect[3] = height;
  pushConstants.targetSize[0] = width;
  pushConstants.targetSize[1] = height;

  vkCmdPushConstants(commandBuffer,
                     _blitPipelineLayout,
                     VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                     0,
                     static_cast<uint32_t>(sizeof(BlitPushConstants)),
                     &pushConstants);
  vkCmdDraw(commandBuffer, 6, 1, 0, 0);
}

VkDescriptorSet VulkanDevice::AllocateViewportDescriptorSet() const
{
  VkDescriptorSet descriptorSet = VK_NULL_HANDLE;
  VkDescriptorSetAllocateInfo allocateInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
  allocateInfo.descriptorPool = _descriptorPool;
  allocateInfo.descriptorSetCount = 1;
  allocateInfo.pSetLayouts = &_viewportDescriptorSetLayout;
  CheckVk(vkAllocateDescriptorSets(_device, &allocateInfo, &descriptorSet),
          "Failed to allocate viewport descriptor set");
  return descriptorSet;
}

void VulkanDevice::UpdateViewportDescriptor(VkDescriptorSet descriptorSet,
                                            VkImageView colorView,
                                            VkImageView depthView) const
{
  std::array<VkDescriptorImageInfo, 2> imageInfos{};
  imageInfos[0].sampler = _linearSampler;
  imageInfos[0].imageView = colorView;
  imageInfos[0].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
  // Depth is read with texelFetch; a nearest sampler avoids requiring linear filtering on depth formats.
  imageInfos[1].sampler = _nearestSampler;
  imageInfos[1].imageView = depthView;
  imageInfos[1].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

  std::array<VkWriteDescriptorSet, 2> writes{};
  for (uint32_t i = 0; i < writes.size(); ++i) {
    writes[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    writes[i].dstSet = descriptorSet;
    writes[i].dstBinding = i;
    writes[i].descriptorCount = 1;
    writes[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    writes[i].pImageInfo = &imageInfos[i];
  }
  vkUpdateDescriptorSets(_device, static_cast<uint32_t>(writes.size()), writes.data(), 0, nullptr);
}

CameraRayFrame BuildCameraRayFrame(const pxr::GfMatrix4d& viewMatrix, const pxr::GfMatrix4d& projectionMatrix)
{
  // Gf uses row vectors: the rows of the inverse view matrix are the camera's world-space basis and origin.
  const pxr::GfMatrix4d cameraToWorld = viewMatrix.GetInverse();
  const pxr::GfVec3d right(cameraToWorld[0][0], cameraToWorld[0][1], cameraToWorld[0][2]);
  const pxr::GfVec3d up(cameraToWorld[1][0], cameraToWorld[1][1], cameraToWorld[1][2]);
  const pxr::GfVec3d back(cameraToWorld[2][0], cameraToWorld[2][1], cameraToWorld[2][2]);
  const pxr::GfVec3d eye(cameraToWorld[3][0], cameraToWorld[3][1], cameraToWorld[3][2]);
  const pxr::GfVec3d forward = -back.GetNormalized();

  const pxr::GfMatrix4d& p = projectionMatrix;
  const bool orthographic = std::abs(p[3][3]) > 0.5;
  // Recover near/far from the GL-style projection produced by GfFrustum.
  double nearPlane = 0.0;
  double farPlane = 0.0;
  if (orthographic) {
    nearPlane = (p[3][2] + 1.0) / p[2][2];
    farPlane = (p[3][2] - 1.0) / p[2][2];
  }
  else {
    nearPlane = p[3][2] / (p[2][2] - 1.0);
    farPlane = p[3][2] / (p[2][2] + 1.0);
  }

  const pxr::GfVec3d scaledRight = right.GetNormalized() / p[0][0];
  const pxr::GfVec3d scaledUp = up.GetNormalized() / p[1][1];

  CameraRayFrame camera;
  for (int i = 0; i < 3; ++i) {
    camera.eye[i] = static_cast<float>(eye[i]);
    camera.forward[i] = static_cast<float>(forward[i]);
    camera.right[i] = static_cast<float>(scaledRight[i]);
    camera.up[i] = static_cast<float>(scaledUp[i]);
  }
  camera.nearPlane = static_cast<float>(nearPlane);
  camera.farPlane = static_cast<float>(farPlane);
  camera.orthographic = orthographic;
  return camera;
}

void VulkanDevice::RecordViewportComposite(VkCommandBuffer commandBuffer,
                                           VkDescriptorSet descriptorSet,
                                           float width,
                                           float height,
                                           const ViewportGridParams& grid) const
{
  if (descriptorSet == VK_NULL_HANDLE || width <= 0.0f || height <= 0.0f) {
    return;
  }

  vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, _viewportPipeline);
  vkCmdBindDescriptorSets(
      commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, _viewportPipelineLayout, 0, 1, &descriptorSet, 0, nullptr);

  ViewportCompositePushConstants pushConstants{};
  pushConstants.rect[2] = width;
  pushConstants.rect[3] = height;
  pushConstants.targetSize[0] = width;
  pushConstants.targetSize[1] = height;
  const CameraRayFrame& camera = grid.camera;
  std::copy(std::begin(camera.eye), std::end(camera.eye), std::begin(pushConstants.eye));
  std::copy(std::begin(camera.forward), std::end(camera.forward), std::begin(pushConstants.forward));
  std::copy(std::begin(camera.right), std::end(camera.right), std::begin(pushConstants.right));
  std::copy(std::begin(camera.up), std::end(camera.up), std::begin(pushConstants.up));
  pushConstants.eye[3] = camera.nearPlane;
  pushConstants.forward[3] = camera.farPlane;
  pushConstants.right[3] = camera.orthographic ? 1.0f : 0.0f;
  pushConstants.up[3] = grid.spacing;
  pushConstants.misc[0] = grid.opacity;
  pushConstants.misc[1] = grid.enabled ? 1.0f : 0.0f;

  vkCmdPushConstants(commandBuffer,
                     _viewportPipelineLayout,
                     VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                     0,
                     static_cast<uint32_t>(sizeof(ViewportCompositePushConstants)),
                     &pushConstants);
  vkCmdDraw(commandBuffer, 6, 1, 0, 0);
}

void VulkanDevice::_CreateHgi()
{
  _hgi = std::make_unique<pxr::HgiVulkan>();
  if (!_hgi || !_hgi->IsBackendSupported()) {
    throw std::runtime_error("Failed to create a supported HgiVulkan backend");
  }

  pxr::HgiVulkanInstance* hgiInstance = _hgi->GetVulkanInstance();
  if (hgiInstance == nullptr || !hgiInstance->HasPresentation()) {
    throw std::runtime_error("HgiVulkan instance was created without presentation support");
  }
}

void VulkanDevice::_AdoptHgiDevice()
{
  pxr::HgiVulkanInstance* hgiInstance = _hgi != nullptr ? _hgi->GetVulkanInstance() : nullptr;
  pxr::HgiVulkanDevice* hgiDevice = _hgi != nullptr ? _hgi->GetPrimaryDevice() : nullptr;
  if (hgiInstance == nullptr || hgiDevice == nullptr) {
    throw std::runtime_error("Failed to access HgiVulkan instance or device");
  }

  _instance = hgiInstance->GetVulkanInstance();
  _physicalDevice = hgiDevice->GetVulkanPhysicalDevice();
  _device = hgiDevice->GetVulkanDevice();
  _allocator = hgiDevice->GetVulkanMemoryAllocator();

  if (!DeviceSupportsExtension(_physicalDevice, VK_KHR_SWAPCHAIN_EXTENSION_NAME)) {
    throw std::runtime_error("HgiVulkan device does not support VK_KHR_swapchain");
  }

  _queueFamilies.graphicsFamily = hgiDevice->GetGfxQueueFamilyIndex();
  _queueFamilies.presentFamily = _queueFamilies.graphicsFamily;

  pxr::HgiVulkanCommandQueue* commandQueue = hgiDevice->GetCommandQueue();
  if (commandQueue == nullptr) {
    throw std::runtime_error("Failed to access HgiVulkan command queue");
  }
  _graphicsQueue = commandQueue->GetVulkanGraphicsQueue();
  _presentQueue = _graphicsQueue;
}

void VulkanDevice::_CreateSurface()
{
#if defined(VK_USE_PLATFORM_XLIB_KHR)
  // HgiVulkan loads VK_KHR_xlib_surface (not VK_KHR_xcb_surface).
  // GLFW's X11 platform prefers XCB for surface creation, which would fail
  // with the HGI instance.  Create the surface via vkCreateXlibSurfaceKHR
  // directly so the extension matches what HgiVulkan actually enabled.
  Display* xdisplay = glfwGetX11Display();
  ::Window xwindow = glfwGetX11Window(_window);
  VkXlibSurfaceCreateInfoKHR createInfo{VK_STRUCTURE_TYPE_XLIB_SURFACE_CREATE_INFO_KHR};
  createInfo.dpy = xdisplay;
  createInfo.window = xwindow;
  CheckVk(vkCreateXlibSurfaceKHR(_instance, &createInfo, nullptr, &_surface), "Failed to create Xlib Vulkan surface");
#else
  const VkResult result = glfwCreateWindowSurface(_instance, _window, nullptr, &_surface);
  if (result != VK_SUCCESS) {
    const char* glfwDescription = nullptr;
    const int glfwError = glfwGetError(&glfwDescription);
    throw std::runtime_error(std::string("Failed to create GLFW Vulkan surface (VkResult=") +
                             std::to_string(static_cast<int>(result)) + ", GLFW error=" + std::to_string(glfwError) +
                             ": " + (glfwDescription != nullptr ? glfwDescription : "none") + ")");
  }
#endif
}

void VulkanDevice::_VerifyPresentationSupport()
{
  VkBool32 presentSupport = VK_FALSE;
  vkGetPhysicalDeviceSurfaceSupportKHR(_physicalDevice, _queueFamilies.graphicsFamily, _surface, &presentSupport);
  if (presentSupport != VK_TRUE) {
    throw std::runtime_error("HgiVulkan graphics queue does not support presenting to this surface");
  }
}

void VulkanDevice::_CreateSwapchain(uint32_t width, uint32_t height)
{
  const SwapchainSupportDetails support = _QuerySwapchainSupport(_physicalDevice);
  const VkSurfaceFormatKHR surfaceFormat = _ChooseSurfaceFormat(support.formats);
  const VkPresentModeKHR presentMode = _ChoosePresentMode(support.presentModes);
  _swapchainExtent = _ChooseSwapchainExtent(width, height, support.capabilities);

  uint32_t imageCount = support.capabilities.minImageCount + 1;
  if (support.capabilities.maxImageCount > 0 && imageCount > support.capabilities.maxImageCount) {
    imageCount = support.capabilities.maxImageCount;
  }

  const uint32_t queueFamilies[] = {_queueFamilies.graphicsFamily, _queueFamilies.presentFamily};

  VkSwapchainCreateInfoKHR createInfo{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
  createInfo.surface = _surface;
  createInfo.minImageCount = imageCount;
  createInfo.imageFormat = surfaceFormat.format;
  createInfo.imageColorSpace = surfaceFormat.colorSpace;
  createInfo.imageExtent = _swapchainExtent;
  createInfo.imageArrayLayers = 1;
  createInfo.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
  if (_queueFamilies.graphicsFamily != _queueFamilies.presentFamily) {
    createInfo.imageSharingMode = VK_SHARING_MODE_CONCURRENT;
    createInfo.queueFamilyIndexCount = 2;
    createInfo.pQueueFamilyIndices = queueFamilies;
  }
  else {
    createInfo.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
  }
  createInfo.preTransform = support.capabilities.currentTransform;
  createInfo.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
  createInfo.presentMode = presentMode;
  createInfo.clipped = VK_TRUE;

  CheckVk(vkCreateSwapchainKHR(_device, &createInfo, nullptr, &_swapchain), "Failed to create swapchain");

  uint32_t swapchainImageCount = 0;
  CheckVk(vkGetSwapchainImagesKHR(_device, _swapchain, &swapchainImageCount, nullptr),
          "Failed to query swapchain images");
  _swapchainImages.resize(swapchainImageCount);
  CheckVk(vkGetSwapchainImagesKHR(_device, _swapchain, &swapchainImageCount, _swapchainImages.data()),
          "Failed to get swapchain images");

  VkAttachmentDescription color{};
  color.format = surfaceFormat.format;
  color.samples = VK_SAMPLE_COUNT_1_BIT;
  color.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
  color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
  color.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
  color.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
  color.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
  color.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;

  const VkAttachmentReference attachment{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
  VkSubpassDescription subpass{};
  subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
  subpass.colorAttachmentCount = 1;
  subpass.pColorAttachments = &attachment;

  // The acquire semaphore waits at COLOR_ATTACHMENT_OUTPUT, including the initial transition.
  VkSubpassDependency acquire{};
  acquire.srcSubpass = VK_SUBPASS_EXTERNAL;
  acquire.dstSubpass = 0;
  acquire.srcStageMask = acquire.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
  acquire.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;

  VkRenderPassCreateInfo pass{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
  pass.attachmentCount = 1;
  pass.pAttachments = &color;
  pass.subpassCount = 1;
  pass.pSubpasses = &subpass;
  pass.dependencyCount = 1;
  pass.pDependencies = &acquire;
  CheckVk(vkCreateRenderPass(_device, &pass, nullptr, &_renderPass), "Failed to create swapchain render pass");

  VkFramebufferCreateInfo framebuffer{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
  framebuffer.renderPass = _renderPass;
  framebuffer.attachmentCount = 1;
  framebuffer.width = _swapchainExtent.width;
  framebuffer.height = _swapchainExtent.height;
  framebuffer.layers = 1;
  VkSemaphoreCreateInfo semaphore{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
  _framebuffers.resize(swapchainImageCount);
  _renderFinished.resize(swapchainImageCount);
  for (uint32_t i = 0; i < swapchainImageCount; ++i) {
    _swapchainImageViews.push_back(_CreateImageView(_swapchainImages[i], surfaceFormat.format));
    framebuffer.pAttachments = &_swapchainImageViews.back();
    CheckVk(vkCreateFramebuffer(_device, &framebuffer, nullptr, &_framebuffers[i]), "Failed to create framebuffer");
    CheckVk(vkCreateSemaphore(_device, &semaphore, nullptr, &_renderFinished[i]), "Failed to create present semaphore");
  }
}

void VulkanDevice::_DestroySwapchain()
{
  for (VkSemaphore semaphore : _renderFinished) {
    vkDestroySemaphore(_device, semaphore, nullptr);
  }
  _renderFinished.clear();
  for (VkFramebuffer framebuffer : _framebuffers) {
    vkDestroyFramebuffer(_device, framebuffer, nullptr);
  }
  _framebuffers.clear();
  if (_renderPass != VK_NULL_HANDLE) {
    vkDestroyRenderPass(_device, _renderPass, nullptr);
    _renderPass = VK_NULL_HANDLE;
  }
  for (VkImageView imageView : _swapchainImageViews) {
    vkDestroyImageView(_device, imageView, nullptr);
  }
  _swapchainImageViews.clear();
  _swapchainImages.clear();

  if (_swapchain != VK_NULL_HANDLE) {
    vkDestroySwapchainKHR(_device, _swapchain, nullptr);
    _swapchain = VK_NULL_HANDLE;
  }
}

void VulkanDevice::_CreateCommandPool()
{
  VkCommandPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
  poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
  poolInfo.queueFamilyIndex = _queueFamilies.graphicsFamily;
  CheckVk(vkCreateCommandPool(_device, &poolInfo, nullptr, &_commandPool), "Failed to create command pool");
}

void VulkanDevice::_CreateCommandBuffer()
{
  VkCommandBufferAllocateInfo allocateInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
  allocateInfo.commandPool = _commandPool;
  allocateInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
  allocateInfo.commandBufferCount = 1;
  CheckVk(vkAllocateCommandBuffers(_device, &allocateInfo, &_commandBuffer), "Failed to allocate command buffer");
}

void VulkanDevice::_CreateSyncObjects()
{
  VkSemaphoreCreateInfo semaphoreInfo{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
  VkFenceCreateInfo fenceInfo{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
  fenceInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT;

  CheckVk(vkCreateSemaphore(_device, &semaphoreInfo, nullptr, &_frameSync.imageAvailable),
          "Failed to create image available semaphore");
  CheckVk(vkCreateFence(_device, &fenceInfo, nullptr, &_frameSync.inFlight), "Failed to create in-flight fence");
}

void VulkanDevice::_CreateDescriptorPool()
{
  VkDescriptorPoolSize poolSize{};
  poolSize.type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
  poolSize.descriptorCount = 256;

  VkDescriptorPoolCreateInfo createInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
  createInfo.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
  createInfo.maxSets = 256;
  createInfo.poolSizeCount = 1;
  createInfo.pPoolSizes = &poolSize;

  CheckVk(vkCreateDescriptorPool(_device, &createInfo, nullptr, &_descriptorPool), "Failed to create descriptor pool");
}

void VulkanDevice::_CreateDescriptorSetLayout()
{
  VkDescriptorSetLayoutBinding binding{};
  binding.binding = 0;
  binding.descriptorCount = 1;
  binding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
  binding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

  VkDescriptorSetLayoutCreateInfo createInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
  createInfo.bindingCount = 1;
  createInfo.pBindings = &binding;

  CheckVk(vkCreateDescriptorSetLayout(_device, &createInfo, nullptr, &_sampledImageDescriptorSetLayout),
          "Failed to create descriptor set layout");

  std::array<VkDescriptorSetLayoutBinding, 2> viewportBindings{};
  for (uint32_t i = 0; i < viewportBindings.size(); ++i) {
    viewportBindings[i].binding = i;
    viewportBindings[i].descriptorCount = 1;
    viewportBindings[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    viewportBindings[i].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
  }

  VkDescriptorSetLayoutCreateInfo viewportCreateInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
  viewportCreateInfo.bindingCount = static_cast<uint32_t>(viewportBindings.size());
  viewportCreateInfo.pBindings = viewportBindings.data();

  CheckVk(vkCreateDescriptorSetLayout(_device, &viewportCreateInfo, nullptr, &_viewportDescriptorSetLayout),
          "Failed to create viewport descriptor set layout");
}

void VulkanDevice::_CreateSampler()
{
  VkSamplerCreateInfo createInfo{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
  createInfo.magFilter = VK_FILTER_LINEAR;
  createInfo.minFilter = VK_FILTER_LINEAR;
  createInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
  createInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  createInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  createInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  createInfo.maxLod = 1.0f;

  CheckVk(vkCreateSampler(_device, &createInfo, nullptr, &_linearSampler), "Failed to create sampler");

  createInfo.magFilter = VK_FILTER_NEAREST;
  createInfo.minFilter = VK_FILTER_NEAREST;
  createInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
  CheckVk(vkCreateSampler(_device, &createInfo, nullptr, &_nearestSampler), "Failed to create nearest sampler");
}

void VulkanDevice::_CreatePipelines()
{
  auto createLayout = [this](VkPipelineLayout& layout, VkDescriptorSetLayout descriptorSetLayout, uint32_t pushSize) {
    VkPushConstantRange pushRange{};
    pushRange.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    pushRange.size = pushSize;

    VkPipelineLayoutCreateInfo createInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    if (descriptorSetLayout != VK_NULL_HANDLE) {
      createInfo.setLayoutCount = 1;
      createInfo.pSetLayouts = &descriptorSetLayout;
    }
    createInfo.pushConstantRangeCount = 1;
    createInfo.pPushConstantRanges = &pushRange;
    CheckVk(vkCreatePipelineLayout(_device, &createInfo, nullptr, &layout), "Failed to create pipeline layout");
  };

  createLayout(_rectPipelineLayout, VK_NULL_HANDLE, sizeof(RectPushConstants));
  createLayout(_textPipelineLayout, _sampledImageDescriptorSetLayout, sizeof(TextPushConstants));
  createLayout(_blitPipelineLayout, _sampledImageDescriptorSetLayout, sizeof(BlitPushConstants));
  createLayout(_imagePipelineLayout, _sampledImageDescriptorSetLayout, sizeof(ImagePushConstants));
  createLayout(_viewportPipelineLayout, _viewportDescriptorSetLayout, sizeof(ViewportCompositePushConstants));

  // Each Slang source compiles to one SPIR-V module exposing "vertexMain" and/or "fragmentMain".
  // The vertex and fragment stages may come from the same module or from different ones.
  auto createPipeline = [this](const std::filesystem::path& vertPath,
                               const std::filesystem::path& fragPath,
                               VkPipelineLayout layout,
                               VkPipeline& pipeline) {
    const VkShaderModule vertModule = _CreateShaderModule(vertPath);
    const VkShaderModule fragModule = vertPath == fragPath ? vertModule : _CreateShaderModule(fragPath);

    std::array<VkPipelineShaderStageCreateInfo, 2> shaderStages{};
    shaderStages[0] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    shaderStages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    shaderStages[0].module = vertModule;
    shaderStages[0].pName = "vertexMain";
    shaderStages[1] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    shaderStages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    shaderStages[1].module = fragModule;
    shaderStages[1].pName = "fragmentMain";

    VkPipelineVertexInputStateCreateInfo vertexInput{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo inputAssembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    inputAssembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    VkPipelineViewportStateCreateInfo viewportState{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    viewportState.viewportCount = 1;
    viewportState.scissorCount = 1;

    VkPipelineRasterizationStateCreateInfo rasterizer{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rasterizer.polygonMode = VK_POLYGON_MODE_FILL;
    rasterizer.cullMode = VK_CULL_MODE_NONE;
    rasterizer.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rasterizer.lineWidth = 1.0f;

    VkPipelineMultisampleStateCreateInfo multisampling{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    multisampling.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    VkPipelineColorBlendAttachmentState blendAttachment{};
    blendAttachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT |
                                     VK_COLOR_COMPONENT_A_BIT;
    blendAttachment.blendEnable = VK_TRUE;
    blendAttachment.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
    blendAttachment.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    blendAttachment.colorBlendOp = VK_BLEND_OP_ADD;
    blendAttachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    blendAttachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    blendAttachment.alphaBlendOp = VK_BLEND_OP_ADD;

    VkPipelineColorBlendStateCreateInfo colorBlend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    colorBlend.attachmentCount = 1;
    colorBlend.pAttachments = &blendAttachment;

    const std::array<VkDynamicState, 2> dynamicStates = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamicState{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dynamicState.dynamicStateCount = static_cast<uint32_t>(dynamicStates.size());
    dynamicState.pDynamicStates = dynamicStates.data();

    VkGraphicsPipelineCreateInfo createInfo{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    createInfo.stageCount = static_cast<uint32_t>(shaderStages.size());
    createInfo.pStages = shaderStages.data();
    createInfo.pVertexInputState = &vertexInput;
    createInfo.pInputAssemblyState = &inputAssembly;
    createInfo.pViewportState = &viewportState;
    createInfo.pRasterizationState = &rasterizer;
    createInfo.pMultisampleState = &multisampling;
    createInfo.pColorBlendState = &colorBlend;
    createInfo.pDynamicState = &dynamicState;
    createInfo.layout = layout;
    createInfo.renderPass = _renderPass;
    createInfo.subpass = 0;

    CheckVk(vkCreateGraphicsPipelines(_device, VK_NULL_HANDLE, 1, &createInfo, nullptr, &pipeline),
            "Failed to create graphics pipeline");
    vkDestroyShaderModule(_device, vertModule, nullptr);
    if (fragModule != vertModule) {
      vkDestroyShaderModule(_device, fragModule, nullptr);
    }
  };

  createPipeline(_shaderDirectory / "panel_rect.spv",
                 _shaderDirectory / "panel_rect.spv",
                 _rectPipelineLayout,
                 _rectPipeline);
  createPipeline(_shaderDirectory / "panel_text.spv",
                 _shaderDirectory / "panel_text.spv",
                 _textPipelineLayout,
                 _textPipeline);
  createPipeline(_shaderDirectory / "panel_image.spv",
                 _shaderDirectory / "panel_image.spv",
                 _imagePipelineLayout,
                 _imagePipeline);
  createPipeline(_shaderDirectory / "composite.spv",
                 _shaderDirectory / "composite.spv",
                 _blitPipelineLayout,
                 _blitPipeline);
  createPipeline(_shaderDirectory / "composite.spv",
                 _shaderDirectory / "viewport_composite.spv",
                 _viewportPipelineLayout,
                 _viewportPipeline);
}

void VulkanDevice::_DestroyPipelines()
{
  if (_viewportPipeline != VK_NULL_HANDLE) {
    vkDestroyPipeline(_device, _viewportPipeline, nullptr);
    _viewportPipeline = VK_NULL_HANDLE;
  }
  if (_viewportPipelineLayout != VK_NULL_HANDLE) {
    vkDestroyPipelineLayout(_device, _viewportPipelineLayout, nullptr);
    _viewportPipelineLayout = VK_NULL_HANDLE;
  }
  if (_imagePipeline != VK_NULL_HANDLE) {
    vkDestroyPipeline(_device, _imagePipeline, nullptr);
    _imagePipeline = VK_NULL_HANDLE;
  }
  if (_imagePipelineLayout != VK_NULL_HANDLE) {
    vkDestroyPipelineLayout(_device, _imagePipelineLayout, nullptr);
    _imagePipelineLayout = VK_NULL_HANDLE;
  }
  if (_blitPipeline != VK_NULL_HANDLE) {
    vkDestroyPipeline(_device, _blitPipeline, nullptr);
    _blitPipeline = VK_NULL_HANDLE;
  }
  if (_textPipeline != VK_NULL_HANDLE) {
    vkDestroyPipeline(_device, _textPipeline, nullptr);
    _textPipeline = VK_NULL_HANDLE;
  }
  if (_rectPipeline != VK_NULL_HANDLE) {
    vkDestroyPipeline(_device, _rectPipeline, nullptr);
    _rectPipeline = VK_NULL_HANDLE;
  }
  if (_blitPipelineLayout != VK_NULL_HANDLE) {
    vkDestroyPipelineLayout(_device, _blitPipelineLayout, nullptr);
    _blitPipelineLayout = VK_NULL_HANDLE;
  }
  if (_textPipelineLayout != VK_NULL_HANDLE) {
    vkDestroyPipelineLayout(_device, _textPipelineLayout, nullptr);
    _textPipelineLayout = VK_NULL_HANDLE;
  }
  if (_rectPipelineLayout != VK_NULL_HANDLE) {
    vkDestroyPipelineLayout(_device, _rectPipelineLayout, nullptr);
    _rectPipelineLayout = VK_NULL_HANDLE;
  }
}

void VulkanDevice::_LoadFontAtlas(const std::filesystem::path& fontPath)
{
  using namespace msdfgen;

  FreetypeHandle* freetype = initializeFreetype();
  if (freetype == nullptr) {
    throw std::runtime_error("Failed to initialize msdfgen freetype handle");
  }

  FontHandle* font = loadFont(freetype, fontPath.string().c_str());
  if (font == nullptr) {
    deinitializeFreetype(freetype);
    throw std::runtime_error("Failed to load font: " + fontPath.string());
  }

  FontMetrics metrics{};
  if (!getFontMetrics(metrics, font, FONT_SCALING_EM_NORMALIZED)) {
    destroyFont(font);
    deinitializeFreetype(freetype);
    throw std::runtime_error("Failed to query font metrics: " + fontPath.string());
  }
  _fontAtlas.lineHeight = static_cast<float>(metrics.lineHeight);
  _fontAtlas.ascender = static_cast<float>(metrics.ascenderY);
  _fontAtlas.pxRange = 4.0f;

  constexpr int glyphCellSize = 48;
  constexpr double glyphPadding = 6.0;
  constexpr double glyphUvInset = 0.5;
  constexpr int columns = 16;
  constexpr int firstGlyph = 32;
  constexpr int lastGlyph = 126;
  const int glyphCount = lastGlyph - firstGlyph + 1;
  const int rows = static_cast<int>(std::ceil(static_cast<float>(glyphCount) / static_cast<float>(columns)));

  _fontAtlas.width = static_cast<uint32_t>(columns * glyphCellSize);
  _fontAtlas.height = static_cast<uint32_t>(rows * glyphCellSize);

  std::vector<unsigned char> atlasPixels(static_cast<size_t>(_fontAtlas.width) * _fontAtlas.height * 4, 0);

  for (int characterCode = firstGlyph; characterCode <= lastGlyph; ++characterCode) {
    const int glyphIndex = characterCode - firstGlyph;
    const int cellX = (glyphIndex % columns) * glyphCellSize;
    const int cellY = (glyphIndex / columns) * glyphCellSize;

    Shape shape;
    double advance = 0.6;
    const bool loaded = loadGlyph(
        shape, font, static_cast<unicode_t>(characterCode), FONT_SCALING_EM_NORMALIZED, &advance);

    GlyphInfo glyphInfo{};
    glyphInfo.advance = static_cast<float>(advance);
    glyphInfo.u0 = static_cast<float>(static_cast<double>(cellX) + glyphUvInset) / static_cast<float>(_fontAtlas.width);
    glyphInfo.v0 = static_cast<float>(static_cast<double>(cellY) + glyphUvInset) /
                   static_cast<float>(_fontAtlas.height);
    glyphInfo.u1 = static_cast<float>(static_cast<double>(cellX + glyphCellSize) - glyphUvInset) /
                   static_cast<float>(_fontAtlas.width);
    glyphInfo.v1 = static_cast<float>(static_cast<double>(cellY + glyphCellSize) - glyphUvInset) /
                   static_cast<float>(_fontAtlas.height);

    if (loaded && !shape.contours.empty()) {
      shape.normalize();
      shape.inverseYAxis = true;
      edgeColoringSimple(shape, 3.0);

      double left = 0.0;
      double bottom = 0.0;
      double right = 0.0;
      double top = 0.0;
      {
        const msdfgen::Shape::Bounds b = shape.getBounds();
        left = b.l;
        bottom = b.b;
        right = b.r;
        top = b.t;
      }

      const double glyphWidth = std::max(right - left, 1e-4);
      const double glyphHeight = std::max(top - bottom, 1e-4);
      const double usableSize = static_cast<double>(glyphCellSize) - glyphPadding * 2.0;
      const double scale = usableSize / std::max(glyphWidth, glyphHeight);
      const Vector2 translate(glyphPadding / scale - left, glyphPadding / scale - bottom);
      const SDFTransformation transformation(Projection(scale, translate), Range(_fontAtlas.pxRange / scale));

      glyphInfo.planeLeft = static_cast<float>(left - (glyphPadding - glyphUvInset) / scale);
      glyphInfo.planeBottom = static_cast<float>(bottom - (glyphPadding - glyphUvInset) / scale);
      glyphInfo.planeRight = static_cast<float>(
          left + (static_cast<double>(glyphCellSize) - glyphPadding - glyphUvInset) / scale);
      glyphInfo.planeTop = static_cast<float>(
          bottom + (static_cast<double>(glyphCellSize) - glyphPadding - glyphUvInset) / scale);

      Bitmap<float, 3> bitmap(glyphCellSize, glyphCellSize);
      generateMSDF(bitmap, shape, transformation);

      for (int y = 0; y < glyphCellSize; ++y) {
        for (int x = 0; x < glyphCellSize; ++x) {
          const size_t atlasIndex = (static_cast<size_t>(cellY + y) * _fontAtlas.width +
                                     static_cast<size_t>(cellX + x)) *
                                    4;
          atlasPixels[atlasIndex + 0] = static_cast<unsigned char>(Clamp01(bitmap(x, y)[0]) * 255.0f);
          atlasPixels[atlasIndex + 1] = static_cast<unsigned char>(Clamp01(bitmap(x, y)[1]) * 255.0f);
          atlasPixels[atlasIndex + 2] = static_cast<unsigned char>(Clamp01(bitmap(x, y)[2]) * 255.0f);
          atlasPixels[atlasIndex + 3] = 255;
        }
      }
    }

    _fontAtlas.glyphs.emplace(static_cast<char>(characterCode), glyphInfo);
  }

  destroyFont(font);
  deinitializeFreetype(freetype);

  _UploadRgbaImage(_fontAtlas.width,
                   _fontAtlas.height,
                   atlasPixels.data(),
                   _fontAtlas.image,
                   _fontAtlas.allocation,
                   _fontAtlas.imageView);

  VkDescriptorSetAllocateInfo allocateInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
  allocateInfo.descriptorPool = _descriptorPool;
  allocateInfo.descriptorSetCount = 1;
  allocateInfo.pSetLayouts = &_sampledImageDescriptorSetLayout;
  CheckVk(vkAllocateDescriptorSets(_device, &allocateInfo, &_fontAtlas.descriptorSet),
          "Failed to allocate font atlas descriptor set");

  VkDescriptorImageInfo imageInfo{};
  imageInfo.sampler = _linearSampler;
  imageInfo.imageView = _fontAtlas.imageView;
  imageInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

  VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
  write.dstSet = _fontAtlas.descriptorSet;
  write.dstBinding = 0;
  write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
  write.descriptorCount = 1;
  write.pImageInfo = &imageInfo;
  vkUpdateDescriptorSets(_device, 1, &write, 0, nullptr);
}

void VulkanDevice::_UploadRgbaImage(uint32_t width,
                                    uint32_t height,
                                    const uint8_t* pixels,
                                    VkImage& image,
                                    VmaAllocation& allocation,
                                    VkImageView& imageView) const
{
  const VkDeviceSize byteSize = static_cast<VkDeviceSize>(width) * height * 4;

  VkBuffer stagingBuffer = VK_NULL_HANDLE;
  VmaAllocation stagingAllocation = nullptr;
  _CreateBuffer(byteSize,
                VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                stagingBuffer,
                stagingAllocation);

  void* mappedMemory = nullptr;
  CheckVk(vmaMapMemory(_allocator, stagingAllocation, &mappedMemory), "Failed to map image staging buffer");
  std::memcpy(mappedMemory, pixels, static_cast<size_t>(byteSize));
  vmaUnmapMemory(_allocator, stagingAllocation);

  _CreateImage(width,
               height,
               kPanelColorFormat,
               VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
               image,
               allocation);
  _TransitionImageLayout(image, kPanelColorFormat, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
  _CopyBufferToImage(stagingBuffer, image, width, height);
  _TransitionImageLayout(
      image, kPanelColorFormat, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);

  vmaDestroyBuffer(_allocator, stagingBuffer, stagingAllocation);

  imageView = _CreateImageView(image, kPanelColorFormat);
}

void VulkanDevice::_DestroyImages()
{
  if (_device != VK_NULL_HANDLE) {
    for (PanelImage& image : _images) {
      FreeDescriptorSet(image.descriptorSet);
      if (image.imageView != VK_NULL_HANDLE) {
        vkDestroyImageView(_device, image.imageView, nullptr);
      }
      if (image.image != VK_NULL_HANDLE) {
        vmaDestroyImage(_allocator, image.image, image.allocation);
      }
    }
  }
  _images.clear();
  _imageLookup.clear();
}

void VulkanDevice::_DestroyFontAtlas()
{
  if (_device == VK_NULL_HANDLE) {
    _fontAtlas = FontAtlas{};
    return;
  }

  if (_fontAtlas.descriptorSet != VK_NULL_HANDLE) {
    vkFreeDescriptorSets(_device, _descriptorPool, 1, &_fontAtlas.descriptorSet);
    _fontAtlas.descriptorSet = VK_NULL_HANDLE;
  }

  if (_fontAtlas.imageView != VK_NULL_HANDLE) {
    vkDestroyImageView(_device, _fontAtlas.imageView, nullptr);
  }
  if (_fontAtlas.image != VK_NULL_HANDLE) {
    vmaDestroyImage(_allocator, _fontAtlas.image, _fontAtlas.allocation);
  }

  _fontAtlas = FontAtlas{};
}

void VulkanDevice::_RecreateSwapchain(uint32_t width, uint32_t height)
{
  if (_window != nullptr) {
    float scaleX = 1.0f;
    float scaleY = 1.0f;
    glfwGetWindowContentScale(_window, &scaleX, &scaleY);
    _contentScale = scaleX > scaleY ? scaleX : scaleY;
  }

  vkDeviceWaitIdle(_device);
  _DestroyPipelines();
  _DestroySwapchain();
  _CreateSwapchain(width, height);
  _CreatePipelines();
}

VulkanDevice::QueueFamilyIndices VulkanDevice::_FindQueueFamilies(VkPhysicalDevice device) const
{
  QueueFamilyIndices indices{};

  uint32_t queueFamilyCount = 0;
  vkGetPhysicalDeviceQueueFamilyProperties(device, &queueFamilyCount, nullptr);
  std::vector<VkQueueFamilyProperties> queueFamilies(queueFamilyCount);
  vkGetPhysicalDeviceQueueFamilyProperties(device, &queueFamilyCount, queueFamilies.data());

  for (uint32_t index = 0; index < queueFamilyCount; ++index) {
    if ((queueFamilies[index].queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0) {
      indices.graphicsFamily = index;
    }

    VkBool32 presentSupport = VK_FALSE;
    vkGetPhysicalDeviceSurfaceSupportKHR(device, index, _surface, &presentSupport);
    if (presentSupport == VK_TRUE) {
      indices.presentFamily = index;
    }

    if (indices.IsComplete()) {
      break;
    }
  }

  return indices;
}

VulkanDevice::SwapchainSupportDetails VulkanDevice::_QuerySwapchainSupport(VkPhysicalDevice device) const
{
  SwapchainSupportDetails details{};
  vkGetPhysicalDeviceSurfaceCapabilitiesKHR(device, _surface, &details.capabilities);

  uint32_t formatCount = 0;
  vkGetPhysicalDeviceSurfaceFormatsKHR(device, _surface, &formatCount, nullptr);
  if (formatCount > 0) {
    details.formats.resize(formatCount);
    vkGetPhysicalDeviceSurfaceFormatsKHR(device, _surface, &formatCount, details.formats.data());
  }

  uint32_t presentModeCount = 0;
  vkGetPhysicalDeviceSurfacePresentModesKHR(device, _surface, &presentModeCount, nullptr);
  if (presentModeCount > 0) {
    details.presentModes.resize(presentModeCount);
    vkGetPhysicalDeviceSurfacePresentModesKHR(device, _surface, &presentModeCount, details.presentModes.data());
  }

  return details;
}

uint32_t VulkanDevice::_FindMemoryType(uint32_t typeFilter, VkMemoryPropertyFlags properties) const
{
  VkPhysicalDeviceMemoryProperties memoryProperties{};
  vkGetPhysicalDeviceMemoryProperties(_physicalDevice, &memoryProperties);

  for (uint32_t memoryTypeIndex = 0; memoryTypeIndex < memoryProperties.memoryTypeCount; ++memoryTypeIndex) {
    if ((typeFilter & (1u << memoryTypeIndex)) != 0 &&
        (memoryProperties.memoryTypes[memoryTypeIndex].propertyFlags & properties) == properties)
    {
      return memoryTypeIndex;
    }
  }

  throw std::runtime_error("Failed to find suitable Vulkan memory type");
}

VkShaderModule VulkanDevice::_CreateShaderModule(const std::filesystem::path& shaderPath) const
{
  const std::vector<char> shaderBytes = ReadBinaryFile(shaderPath);

  VkShaderModuleCreateInfo createInfo{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
  createInfo.codeSize = shaderBytes.size();
  createInfo.pCode = reinterpret_cast<const uint32_t*>(shaderBytes.data());

  VkShaderModule shaderModule = VK_NULL_HANDLE;
  CheckVk(vkCreateShaderModule(_device, &createInfo, nullptr, &shaderModule), "Failed to create shader module");
  return shaderModule;
}

VkExtent2D VulkanDevice::_ChooseSwapchainExtent(uint32_t width,
                                                uint32_t height,
                                                const VkSurfaceCapabilitiesKHR& capabilities) const
{
  if (capabilities.currentExtent.width != std::numeric_limits<uint32_t>::max()) {
    return capabilities.currentExtent;
  }

  VkExtent2D extent{};
  extent.width = std::clamp(width, capabilities.minImageExtent.width, capabilities.maxImageExtent.width);
  extent.height = std::clamp(height, capabilities.minImageExtent.height, capabilities.maxImageExtent.height);
  return extent;
}

VkSurfaceFormatKHR VulkanDevice::_ChooseSurfaceFormat(const std::vector<VkSurfaceFormatKHR>& formats) const
{
  for (const VkSurfaceFormatKHR& format : formats) {
    if (format.format == VK_FORMAT_B8G8R8A8_UNORM && format.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
      return format;
    }
  }

  return formats.front();
}

VkPresentModeKHR VulkanDevice::_ChoosePresentMode(const std::vector<VkPresentModeKHR>& presentModes) const
{
  for (VkPresentModeKHR presentMode : presentModes) {
    if (presentMode == VK_PRESENT_MODE_MAILBOX_KHR) {
      return presentMode;
    }
  }

  return VK_PRESENT_MODE_FIFO_KHR;
}

VulkanDevice::GlyphInfo VulkanDevice::_ResolveGlyph(char codepoint) const
{
  if (const auto iterator = _fontAtlas.glyphs.find(codepoint); iterator != _fontAtlas.glyphs.end()) {
    return iterator->second;
  }
  if (const auto fallback = _fontAtlas.glyphs.find('?'); fallback != _fontAtlas.glyphs.end()) {
    return fallback->second;
  }
  return GlyphInfo{};
}

void VulkanDevice::_CreateImage(uint32_t width,
                                uint32_t height,
                                VkFormat format,
                                VkImageUsageFlags usage,
                                VkImage& image,
                                VmaAllocation& allocation) const
{
  VkImageCreateInfo createInfo{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
  createInfo.imageType = VK_IMAGE_TYPE_2D;
  createInfo.extent = {width, height, 1};
  createInfo.mipLevels = 1;
  createInfo.arrayLayers = 1;
  createInfo.format = format;
  createInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
  createInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
  createInfo.usage = usage;
  createInfo.samples = VK_SAMPLE_COUNT_1_BIT;
  createInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

  VmaAllocationCreateInfo allocationInfo{};
  allocationInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
  allocationInfo.requiredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;

  CheckVk(vmaCreateImage(_allocator, &createInfo, &allocationInfo, &image, &allocation, nullptr),
          "Failed to create image");
}

VkImageView VulkanDevice::_CreateImageView(VkImage image, VkFormat format) const
{
  VkImageViewCreateInfo createInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
  createInfo.image = image;
  createInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
  createInfo.format = format;
  createInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
  createInfo.subresourceRange.levelCount = 1;
  createInfo.subresourceRange.layerCount = 1;

  VkImageView imageView = VK_NULL_HANDLE;
  CheckVk(vkCreateImageView(_device, &createInfo, nullptr, &imageView), "Failed to create image view");
  return imageView;
}

void VulkanDevice::_CreateBuffer(VkDeviceSize size,
                                 VkBufferUsageFlags usage,
                                 VkMemoryPropertyFlags properties,
                                 VkBuffer& buffer,
                                 VmaAllocation& allocation) const
{
  VkBufferCreateInfo createInfo{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
  createInfo.size = size;
  createInfo.usage = usage;
  createInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

  VmaAllocationCreateInfo allocationInfo{};
  allocationInfo.usage = VMA_MEMORY_USAGE_AUTO;
  allocationInfo.requiredFlags = properties;
  if ((properties & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) != 0) {
    allocationInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT;
  }

  CheckVk(vmaCreateBuffer(_allocator, &createInfo, &allocationInfo, &buffer, &allocation, nullptr),
          "Failed to create buffer");
}

void VulkanDevice::_CopyBufferToImage(VkBuffer buffer, VkImage image, uint32_t width, uint32_t height) const
{
  VkCommandBuffer commandBuffer = VK_NULL_HANDLE;
  _BeginSingleUseCommands(commandBuffer);

  VkBufferImageCopy region{};
  region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
  region.imageSubresource.mipLevel = 0;
  region.imageSubresource.layerCount = 1;
  region.imageExtent = {width, height, 1};

  vkCmdCopyBufferToImage(commandBuffer, buffer, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
  _EndSingleUseCommands(commandBuffer);
}

void VulkanDevice::_TransitionImageLayout(VkImage image,
                                          VkFormat,
                                          VkImageLayout oldLayout,
                                          VkImageLayout newLayout) const
{
  VkCommandBuffer commandBuffer = VK_NULL_HANDLE;
  _BeginSingleUseCommands(commandBuffer);
  _RecordImageBarrier(commandBuffer, image, oldLayout, newLayout);
  _EndSingleUseCommands(commandBuffer);
}

void VulkanDevice::_RecordImageBarrier(VkCommandBuffer commandBuffer,
                                       VkImage image,
                                       VkImageLayout oldLayout,
                                       VkImageLayout newLayout) const
{
  if (oldLayout == newLayout) {
    return;
  }

  VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
  barrier.oldLayout = oldLayout;
  barrier.newLayout = newLayout;
  barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  barrier.image = image;
  barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
  barrier.subresourceRange.levelCount = 1;
  barrier.subresourceRange.layerCount = 1;

  VkPipelineStageFlags sourceStage = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
  VkPipelineStageFlags destinationStage = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;

  if (oldLayout == VK_IMAGE_LAYOUT_UNDEFINED && newLayout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL) {
    barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    destinationStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
  }
  else if (oldLayout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL && newLayout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL) {
    barrier.srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
    barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    sourceStage = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    destinationStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
  }
  else if (oldLayout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL && newLayout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) {
    barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    sourceStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
    destinationStage = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
  }
  else if (newLayout == VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL) {
    if (oldLayout == VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL) {
      barrier.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
      sourceStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    }
    else if (oldLayout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) {
      barrier.srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
      sourceStage = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    }
    else if (oldLayout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL) {
      barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
      sourceStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
    }
    barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    destinationStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
  }
  else if ((oldLayout == VK_IMAGE_LAYOUT_UNDEFINED || oldLayout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) &&
           newLayout == VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL)
  {
    barrier.srcAccessMask = oldLayout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL ? VK_ACCESS_SHADER_READ_BIT : 0;
    barrier.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    sourceStage = oldLayout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL ? VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT :
                                                                          VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
    destinationStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
  }
  else if (oldLayout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL && newLayout == VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL) {
    barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    sourceStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
    destinationStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
  }
  else if (oldLayout == VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL &&
           newLayout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
  {
    barrier.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    sourceStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    destinationStage = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
  }
  else if (oldLayout == VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL && newLayout == VK_IMAGE_LAYOUT_PRESENT_SRC_KHR) {
    barrier.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    sourceStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    destinationStage = VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT;
  }
  else {
    sourceStage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    destinationStage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
  }

  vkCmdPipelineBarrier(commandBuffer, sourceStage, destinationStage, 0, 0, nullptr, 0, nullptr, 1, &barrier);
}

void VulkanDevice::_BeginSingleUseCommands(VkCommandBuffer& commandBuffer) const
{
  VkCommandBufferAllocateInfo allocateInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
  allocateInfo.commandPool = _commandPool;
  allocateInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
  allocateInfo.commandBufferCount = 1;
  CheckVk(vkAllocateCommandBuffers(_device, &allocateInfo, &commandBuffer),
          "Failed to allocate single-use command buffer");

  VkCommandBufferBeginInfo beginInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
  beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  CheckVk(vkBeginCommandBuffer(commandBuffer, &beginInfo), "Failed to begin single-use command buffer");
}

void VulkanDevice::_EndSingleUseCommands(VkCommandBuffer commandBuffer) const
{
  CheckVk(vkEndCommandBuffer(commandBuffer), "Failed to end single-use command buffer");

  VkSubmitInfo submitInfo{VK_STRUCTURE_TYPE_SUBMIT_INFO};
  submitInfo.commandBufferCount = 1;
  submitInfo.pCommandBuffers = &commandBuffer;

  CheckVk(vkQueueSubmit(_graphicsQueue, 1, &submitInfo, VK_NULL_HANDLE), "Failed to submit single-use command buffer");
  CheckVk(vkQueueWaitIdle(_graphicsQueue), "Failed to wait for queue idle");
  vkFreeCommandBuffers(_device, _commandPool, 1, &commandBuffer);
}

void VulkanDevice::_RecordRectDraw(VkCommandBuffer commandBuffer,
                                   const VkExtent2D& targetSize,
                                   const RectCommand& command) const
{
  RectPushConstants pushConstants{};
  pushConstants.rect[0] = command.x;
  pushConstants.rect[1] = command.y;
  pushConstants.rect[2] = command.width;
  pushConstants.rect[3] = command.height;
  pushConstants.color[0] = command.color.r;
  pushConstants.color[1] = command.color.g;
  pushConstants.color[2] = command.color.b;
  pushConstants.color[3] = command.color.a;
  pushConstants.canvasSize[0] = static_cast<float>(targetSize.width);
  pushConstants.canvasSize[1] = static_cast<float>(targetSize.height);

  vkCmdPushConstants(commandBuffer,
                     _rectPipelineLayout,
                     VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                     0,
                     static_cast<uint32_t>(sizeof(RectPushConstants)),
                     &pushConstants);
  vkCmdDraw(commandBuffer, 6, 1, 0, 0);
}

void VulkanDevice::_RecordImageDraw(VkCommandBuffer commandBuffer,
                                    const VkExtent2D& targetSize,
                                    const ImageCommand& command) const
{
  ImagePushConstants pushConstants{};
  pushConstants.rect[0] = command.x;
  pushConstants.rect[1] = command.y;
  pushConstants.rect[2] = command.width;
  pushConstants.rect[3] = command.height;
  pushConstants.color[0] = command.tint.r;
  pushConstants.color[1] = command.tint.g;
  pushConstants.color[2] = command.tint.b;
  pushConstants.color[3] = command.tint.a;
  pushConstants.canvasSize[0] = static_cast<float>(targetSize.width);
  pushConstants.canvasSize[1] = static_cast<float>(targetSize.height);

  vkCmdPushConstants(commandBuffer,
                     _imagePipelineLayout,
                     VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                     0,
                     static_cast<uint32_t>(sizeof(ImagePushConstants)),
                     &pushConstants);
  vkCmdDraw(commandBuffer, 6, 1, 0, 0);
}

void VulkanDevice::_RecordTextDraw(VkCommandBuffer commandBuffer,
                                   const VkExtent2D& targetSize,
                                   const TextCommand& command) const
{
  float penX = command.x;
  float penY = command.y + command.pixelSize * _fontAtlas.ascender;

  for (char character : command.text) {
    if (character == '\n') {
      penX = command.x;
      penY += command.pixelSize * _fontAtlas.lineHeight;
      continue;
    }

    const GlyphInfo glyph = _ResolveGlyph(character);
    const float glyphWidth = (glyph.planeRight - glyph.planeLeft) * command.pixelSize;
    const float glyphHeight = (glyph.planeTop - glyph.planeBottom) * command.pixelSize;

    if (glyphWidth > 0.0f && glyphHeight > 0.0f) {
      TextPushConstants pushConstants{};
      pushConstants.rect[0] = penX + glyph.planeLeft * command.pixelSize;
      pushConstants.rect[1] = penY - glyph.planeTop * command.pixelSize;
      pushConstants.rect[2] = glyphWidth;
      pushConstants.rect[3] = glyphHeight;
      pushConstants.uvRect[0] = glyph.u0;
      pushConstants.uvRect[1] = glyph.v0;
      pushConstants.uvRect[2] = glyph.u1;
      pushConstants.uvRect[3] = glyph.v1;
      pushConstants.color[0] = command.color.r;
      pushConstants.color[1] = command.color.g;
      pushConstants.color[2] = command.color.b;
      pushConstants.color[3] = command.color.a;
      pushConstants.canvasSize[0] = static_cast<float>(targetSize.width);
      pushConstants.canvasSize[1] = static_cast<float>(targetSize.height);
      pushConstants.pxRange = _fontAtlas.pxRange;

      vkCmdPushConstants(commandBuffer,
                         _textPipelineLayout,
                         VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                         0,
                         static_cast<uint32_t>(sizeof(TextPushConstants)),
                         &pushConstants);
      vkCmdDraw(commandBuffer, 6, 1, 0, 0);
    }

    penX += glyph.advance * command.pixelSize;
  }
}

}  // namespace wolfi::render
