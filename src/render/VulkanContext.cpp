#include "render/VulkanContext.h"
#include "ui/Panel.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>
#include <set>
#include <stdexcept>
#include <vector>

#include <msdfgen-ext.h>
#include <msdfgen.h>

namespace wolfi::render {
namespace {

constexpr std::array<const char*, 1> kRequiredDeviceExtensions = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
constexpr VkFormat kPanelColorFormat = VK_FORMAT_R8G8B8A8_UNORM;

void CheckVk(VkResult result, const char* message)
{
  if (result != VK_SUCCESS) {
    throw std::runtime_error(message);
  }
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

VulkanContext::~VulkanContext()
{
  Shutdown();
}

void VulkanContext::Initialize(GLFWwindow* window,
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

  _CreateInstance();
  _CreateSurface();
  _PickPhysicalDevice();
  _CreateLogicalDevice();
  _CreateCommandPool();
  _CreateCommandBuffer();
  _CreateDescriptorPool();
  _CreateDescriptorSetLayout();
  _CreateSampler();
  _CreatePanelRenderPass();
  _CreateSwapchain(width, height);
  _CreateSwapchainRenderPass();
  _CreateSwapchainImageViews();
  _CreatePipelines();
  _CreateSwapchainFramebuffers();
  _CreateSyncObjects();
  _LoadFontAtlas(fontPath);
}

void VulkanContext::Shutdown()
{
  if (_device == VK_NULL_HANDLE) {
    _window = nullptr;
    return;
  }

  vkDeviceWaitIdle(_device);

  _DestroyFontAtlas();
  _DestroyPipelines();
  _DestroySwapchain();

  if (_panelRenderPass != VK_NULL_HANDLE) {
    vkDestroyRenderPass(_device, _panelRenderPass, nullptr);
    _panelRenderPass = VK_NULL_HANDLE;
  }
  if (_linearSampler != VK_NULL_HANDLE) {
    vkDestroySampler(_device, _linearSampler, nullptr);
    _linearSampler = VK_NULL_HANDLE;
  }
  if (_sampledImageDescriptorSetLayout != VK_NULL_HANDLE) {
    vkDestroyDescriptorSetLayout(_device, _sampledImageDescriptorSetLayout, nullptr);
    _sampledImageDescriptorSetLayout = VK_NULL_HANDLE;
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
  if (_frameSync.renderFinished != VK_NULL_HANDLE) {
    vkDestroySemaphore(_device, _frameSync.renderFinished, nullptr);
    _frameSync.renderFinished = VK_NULL_HANDLE;
  }
  if (_frameSync.inFlight != VK_NULL_HANDLE) {
    vkDestroyFence(_device, _frameSync.inFlight, nullptr);
    _frameSync.inFlight = VK_NULL_HANDLE;
  }

  vkDestroyDevice(_device, nullptr);
  _device = VK_NULL_HANDLE;

  if (_surface != VK_NULL_HANDLE) {
    vkDestroySurfaceKHR(_instance, _surface, nullptr);
    _surface = VK_NULL_HANDLE;
  }
  if (_instance != VK_NULL_HANDLE) {
    vkDestroyInstance(_instance, nullptr);
    _instance = VK_NULL_HANDLE;
  }

  _physicalDevice = VK_NULL_HANDLE;
  _graphicsQueue = VK_NULL_HANDLE;
  _presentQueue = VK_NULL_HANDLE;
  _frameBegun = false;
  _compositePassBegun = false;
  _contentScale = 1.0f;
  _window = nullptr;
}

bool VulkanContext::BeginFrame()
{
  if (_device == VK_NULL_HANDLE) {
    return false;
  }

  CheckVk(vkWaitForFences(_device, 1, &_frameSync.inFlight, VK_TRUE, UINT64_MAX), "Failed to wait for in-flight fence");

  VkResult acquireResult = vkAcquireNextImageKHR(
      _device, _swapchain, UINT64_MAX, _frameSync.imageAvailable, VK_NULL_HANDLE, &_activeSwapchainImageIndex);
  if (acquireResult == VK_ERROR_OUT_OF_DATE_KHR) {
    int width = 0;
    int height = 0;
    glfwGetFramebufferSize(_window, &width, &height);
    if (width > 0 && height > 0) {
      _RecreateSwapchain(static_cast<uint32_t>(width), static_cast<uint32_t>(height));
    }
    return false;
  }
  CheckVk(acquireResult, "Failed to acquire swapchain image");

  CheckVk(vkResetFences(_device, 1, &_frameSync.inFlight), "Failed to reset in-flight fence");
  CheckVk(vkResetCommandPool(_device, _commandPool, 0), "Failed to reset command pool");

  VkCommandBufferBeginInfo beginInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
  beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  CheckVk(vkBeginCommandBuffer(_commandBuffer, &beginInfo), "Failed to begin command buffer");

  _frameBegun = true;
  _compositePassBegun = false;
  return true;
}

void VulkanContext::RenderCanvas(Canvas& canvas)
{
  if (!_frameBegun || canvas._framebuffer == VK_NULL_HANDLE) {
    return;
  }

  if (canvas._usesExternalImage && canvas._rectCommands.empty() && canvas._textCommands.empty()) {
    return;
  }

  _RecordImageBarrier(
      _commandBuffer, canvas._colorImage, canvas._currentLayout, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);

  VkClearColorValue clearColor{};
  _BeginRenderPass(
      _commandBuffer, _panelRenderPass, canvas._framebuffer, VkExtent2D{canvas._width, canvas._height}, clearColor);

  VkViewport viewport{};
  viewport.width = static_cast<float>(canvas._width);
  viewport.height = static_cast<float>(canvas._height);
  viewport.maxDepth = 1.0f;
  vkCmdSetViewport(_commandBuffer, 0, 1, &viewport);

  VkRect2D scissor{};
  scissor.extent = {canvas._width, canvas._height};
  vkCmdSetScissor(_commandBuffer, 0, 1, &scissor);

  if (!canvas._rectCommands.empty()) {
    vkCmdBindPipeline(_commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, _rectPipeline);
    for (const RectCommand& command : canvas._rectCommands) {
      _RecordRectDraw(_commandBuffer, canvas, command);
    }
  }

  if (!canvas._textCommands.empty()) {
    vkCmdBindPipeline(_commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, _textPipeline);
    vkCmdBindDescriptorSets(_commandBuffer,
                            VK_PIPELINE_BIND_POINT_GRAPHICS,
                            _textPipelineLayout,
                            0,
                            1,
                            &_fontAtlas.descriptorSet,
                            0,
                            nullptr);
    for (const TextCommand& command : canvas._textCommands) {
      _RecordTextDraw(_commandBuffer, canvas, command);
    }
  }

  vkCmdEndRenderPass(_commandBuffer);
  canvas._currentLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
}

void VulkanContext::BeginCompositePass()
{
  if (!_frameBegun || _compositePassBegun) {
    return;
  }

  const VkClearColorValue clearColor{{0.05f, 0.06f, 0.08f, 1.0f}};
  _BeginRenderPass(_commandBuffer,
                   _swapchainRenderPass,
                   _swapchainFramebuffers[_activeSwapchainImageIndex],
                   _swapchainExtent,
                   clearColor);

  VkViewport viewport{};
  viewport.width = static_cast<float>(_swapchainExtent.width);
  viewport.height = static_cast<float>(_swapchainExtent.height);
  viewport.maxDepth = 1.0f;
  vkCmdSetViewport(_commandBuffer, 0, 1, &viewport);

  VkRect2D scissor{};
  scissor.extent = _swapchainExtent;
  vkCmdSetScissor(_commandBuffer, 0, 1, &scissor);

  _compositePassBegun = true;
}

void VulkanContext::ComposeCanvas(const Canvas& canvas, const wolfi::ui::PanelBounds& panelBounds)
{
  if (!_compositePassBegun) {
    return;
  }

  const auto drawDescriptor = [&](VkDescriptorSet descriptorSet) {
    if (descriptorSet == VK_NULL_HANDLE) {
      return;
    }

    vkCmdBindPipeline(_commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, _composePipeline);
    vkCmdBindDescriptorSets(_commandBuffer,
                            VK_PIPELINE_BIND_POINT_GRAPHICS,
                            _composePipelineLayout,
                            0,
                            1,
                            &descriptorSet,
                            0,
                            nullptr);

    ComposePushConstants pushConstants{};
    pushConstants.rect[0] = static_cast<float>(panelBounds.x);
    pushConstants.rect[1] = static_cast<float>(panelBounds.y);
    pushConstants.rect[2] = static_cast<float>(panelBounds.width);
    pushConstants.rect[3] = static_cast<float>(panelBounds.height);
    pushConstants.targetSize[0] = static_cast<float>(_swapchainExtent.width);
    pushConstants.targetSize[1] = static_cast<float>(_swapchainExtent.height);

    vkCmdPushConstants(_commandBuffer,
                       _composePipelineLayout,
                       VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                       0,
                       static_cast<uint32_t>(sizeof(ComposePushConstants)),
                       &pushConstants);
    vkCmdDraw(_commandBuffer, 6, 1, 0, 0);
  };

  if (canvas._usesExternalImage) {
    drawDescriptor(canvas._descriptorSet);
    if (!canvas._rectCommands.empty() || !canvas._textCommands.empty()) {
      drawDescriptor(canvas._ownedDescriptorSet);
    }
    return;
  }

  drawDescriptor(canvas._descriptorSet);
}

void VulkanContext::EndFrame()
{
  if (!_frameBegun) {
    return;
  }

  if (!_compositePassBegun) {
    BeginCompositePass();
  }

  vkCmdEndRenderPass(_commandBuffer);
  _compositePassBegun = false;
  CheckVk(vkEndCommandBuffer(_commandBuffer), "Failed to end command buffer");

  const VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
  VkSubmitInfo submitInfo{VK_STRUCTURE_TYPE_SUBMIT_INFO};
  submitInfo.waitSemaphoreCount = 1;
  submitInfo.pWaitSemaphores = &_frameSync.imageAvailable;
  submitInfo.pWaitDstStageMask = &waitStage;
  submitInfo.commandBufferCount = 1;
  submitInfo.pCommandBuffers = &_commandBuffer;
  submitInfo.signalSemaphoreCount = 1;
  submitInfo.pSignalSemaphores = &_frameSync.renderFinished;

  CheckVk(vkQueueSubmit(_graphicsQueue, 1, &submitInfo, _frameSync.inFlight), "Failed to submit frame");

  VkPresentInfoKHR presentInfo{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
  presentInfo.waitSemaphoreCount = 1;
  presentInfo.pWaitSemaphores = &_frameSync.renderFinished;
  presentInfo.swapchainCount = 1;
  presentInfo.pSwapchains = &_swapchain;
  presentInfo.pImageIndices = &_activeSwapchainImageIndex;

  const VkResult presentResult = vkQueuePresentKHR(_presentQueue, &presentInfo);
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

  _frameBegun = false;
}

void VulkanContext::Resize(uint32_t width, uint32_t height)
{
  if (_device == VK_NULL_HANDLE || width == 0 || height == 0) {
    return;
  }

  _RecreateSwapchain(width, height);
}

void VulkanContext::EnsureCanvasResources(Canvas& canvas, uint32_t width, uint32_t height)
{
  width = std::max(width, 1u);
  height = std::max(height, 1u);

  if (canvas._context == this && canvas._width == width && canvas._height == height &&
      canvas._framebuffer != VK_NULL_HANDLE)
  {
    return;
  }

  DestroyCanvasResources(canvas);

  canvas._context = this;
  canvas._width = width;
  canvas._height = height;

  _CreateImage(width,
               height,
               kPanelColorFormat,
               VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
               canvas._colorImage,
               canvas._colorImageMemory);
  canvas._colorImageView = _CreateImageView(canvas._colorImage, kPanelColorFormat);

  VkFramebufferCreateInfo framebufferInfo{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
  framebufferInfo.renderPass = _panelRenderPass;
  framebufferInfo.attachmentCount = 1;
  framebufferInfo.pAttachments = &canvas._colorImageView;
  framebufferInfo.width = width;
  framebufferInfo.height = height;
  framebufferInfo.layers = 1;
  CheckVk(vkCreateFramebuffer(_device, &framebufferInfo, nullptr, &canvas._framebuffer),
          "Failed to create panel framebuffer");

  VkDescriptorSetAllocateInfo allocateInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
  allocateInfo.descriptorPool = _descriptorPool;
  allocateInfo.descriptorSetCount = 1;
  allocateInfo.pSetLayouts = &_sampledImageDescriptorSetLayout;
  CheckVk(vkAllocateDescriptorSets(_device, &allocateInfo, &canvas._ownedDescriptorSet),
          "Failed to allocate panel descriptor set");
  canvas._descriptorSet = canvas._ownedDescriptorSet;

  VkDescriptorImageInfo imageInfo{};
  imageInfo.sampler = _linearSampler;
  imageInfo.imageView = canvas._colorImageView;
  imageInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

  VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
  write.dstSet = canvas._ownedDescriptorSet;
  write.dstBinding = 0;
  write.descriptorCount = 1;
  write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
  write.pImageInfo = &imageInfo;
  vkUpdateDescriptorSets(_device, 1, &write, 0, nullptr);

  canvas._currentLayout = VK_IMAGE_LAYOUT_UNDEFINED;
}

void VulkanContext::DestroyCanvasResources(Canvas& canvas)
{
  if (_device == VK_NULL_HANDLE) {
    canvas._context = nullptr;
    canvas._width = 0;
    canvas._height = 0;
    canvas._ownedDescriptorSet = VK_NULL_HANDLE;
    canvas._descriptorSet = VK_NULL_HANDLE;
    canvas._externalImage = VK_NULL_HANDLE;
    canvas._externalImageView = VK_NULL_HANDLE;
    canvas._usesExternalImage = false;
    canvas._currentLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    return;
  }

  if (canvas._ownedDescriptorSet != VK_NULL_HANDLE) {
    vkFreeDescriptorSets(_device, _descriptorPool, 1, &canvas._ownedDescriptorSet);
    canvas._ownedDescriptorSet = VK_NULL_HANDLE;
  }
  canvas._descriptorSet = VK_NULL_HANDLE;

  if (canvas._framebuffer != VK_NULL_HANDLE) {
    vkDestroyFramebuffer(_device, canvas._framebuffer, nullptr);
    canvas._framebuffer = VK_NULL_HANDLE;
  }
  if (canvas._colorImageView != VK_NULL_HANDLE) {
    vkDestroyImageView(_device, canvas._colorImageView, nullptr);
    canvas._colorImageView = VK_NULL_HANDLE;
  }
  if (canvas._colorImage != VK_NULL_HANDLE) {
    vkDestroyImage(_device, canvas._colorImage, nullptr);
    canvas._colorImage = VK_NULL_HANDLE;
  }
  if (canvas._colorImageMemory != VK_NULL_HANDLE) {
    vkFreeMemory(_device, canvas._colorImageMemory, nullptr);
    canvas._colorImageMemory = VK_NULL_HANDLE;
  }

  canvas._context = nullptr;
  canvas._width = 0;
  canvas._height = 0;
  canvas._externalImage = VK_NULL_HANDLE;
  canvas._externalImageView = VK_NULL_HANDLE;
  canvas._usesExternalImage = false;
  canvas._currentLayout = VK_IMAGE_LAYOUT_UNDEFINED;
}

void VulkanContext::CreatePixelTransferableImage(uint32_t width,
                                                 uint32_t height,
                                                 VkImage& image,
                                                 VkDeviceMemory& memory,
                                                 VkImageView& imageView)
{
  width = std::max(width, 1u);
  height = std::max(height, 1u);

  _CreateImage(width,
               height,
               kPanelColorFormat,
               VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
               image,
               memory);
  imageView = _CreateImageView(image, kPanelColorFormat);
}

void VulkanContext::DestroyPixelTransferableImage(VkImage& image, VkDeviceMemory& memory, VkImageView& imageView)
{
  if (_device == VK_NULL_HANDLE) {
    image = VK_NULL_HANDLE;
    memory = VK_NULL_HANDLE;
    imageView = VK_NULL_HANDLE;
    return;
  }

  if (imageView != VK_NULL_HANDLE) {
    vkDestroyImageView(_device, imageView, nullptr);
    imageView = VK_NULL_HANDLE;
  }
  if (image != VK_NULL_HANDLE) {
    vkDestroyImage(_device, image, nullptr);
    image = VK_NULL_HANDLE;
  }
  if (memory != VK_NULL_HANDLE) {
    vkFreeMemory(_device, memory, nullptr);
    memory = VK_NULL_HANDLE;
  }
}

VkDescriptorSet VulkanContext::CreateSampledImageDescriptorSet(VkImageView imageView)
{
  VkDescriptorSet descriptorSet = VK_NULL_HANDLE;

  VkDescriptorSetAllocateInfo allocateInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
  allocateInfo.descriptorPool = _descriptorPool;
  allocateInfo.descriptorSetCount = 1;
  allocateInfo.pSetLayouts = &_sampledImageDescriptorSetLayout;
  CheckVk(vkAllocateDescriptorSets(_device, &allocateInfo, &descriptorSet), "Failed to allocate image descriptor set");

  VkDescriptorImageInfo imageInfo{};
  imageInfo.sampler = _linearSampler;
  imageInfo.imageView = imageView;
  imageInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

  VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
  write.dstSet = descriptorSet;
  write.dstBinding = 0;
  write.descriptorCount = 1;
  write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
  write.pImageInfo = &imageInfo;
  vkUpdateDescriptorSets(_device, 1, &write, 0, nullptr);

  return descriptorSet;
}

void VulkanContext::FreeDescriptorSet(VkDescriptorSet& descriptorSet)
{
  if (_device != VK_NULL_HANDLE && descriptorSet != VK_NULL_HANDLE) {
    vkFreeDescriptorSets(_device, _descriptorPool, 1, &descriptorSet);
  }
  descriptorSet = VK_NULL_HANDLE;
}

void VulkanContext::UploadImagePixels(VkImage image,
                                      VkImageLayout& layout,
                                      const void* rgba8Pixels,
                                      uint32_t width,
                                      uint32_t height)
{
  if (image == VK_NULL_HANDLE || rgba8Pixels == nullptr || width == 0 || height == 0) {
    return;
  }

  const VkDeviceSize byteSize = static_cast<VkDeviceSize>(width) * static_cast<VkDeviceSize>(height) * 4;

  VkBuffer stagingBuffer = VK_NULL_HANDLE;
  VkDeviceMemory stagingMemory = VK_NULL_HANDLE;
  _CreateBuffer(byteSize,
                VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                stagingBuffer,
                stagingMemory);

  void* mappedMemory = nullptr;
  CheckVk(vkMapMemory(_device, stagingMemory, 0, byteSize, 0, &mappedMemory), "Failed to map image staging buffer");
  std::memcpy(mappedMemory, rgba8Pixels, static_cast<size_t>(byteSize));
  vkUnmapMemory(_device, stagingMemory);

  _TransitionImageLayout(image, kPanelColorFormat, layout, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
  _CopyBufferToImage(stagingBuffer, image, width, height);
  _TransitionImageLayout(
      image, kPanelColorFormat, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);

  layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

  vkDestroyBuffer(_device, stagingBuffer, nullptr);
  vkFreeMemory(_device, stagingMemory, nullptr);
}

void VulkanContext::_CreateInstance()
{
  uint32_t extensionCount = 0;
  const char** extensions = glfwGetRequiredInstanceExtensions(&extensionCount);
  if (extensions == nullptr) {
    throw std::runtime_error("Failed to query GLFW Vulkan extensions");
  }

  VkApplicationInfo applicationInfo{VK_STRUCTURE_TYPE_APPLICATION_INFO};
  applicationInfo.pApplicationName = "WolfiKano";
  applicationInfo.applicationVersion = VK_MAKE_VERSION(0, 1, 0);
  applicationInfo.pEngineName = "WolfiRenderer";
  applicationInfo.engineVersion = VK_MAKE_VERSION(0, 1, 0);
  applicationInfo.apiVersion = VK_API_VERSION_1_1;

  VkInstanceCreateInfo createInfo{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
  createInfo.pApplicationInfo = &applicationInfo;
  createInfo.enabledExtensionCount = extensionCount;
  createInfo.ppEnabledExtensionNames = extensions;

  CheckVk(vkCreateInstance(&createInfo, nullptr, &_instance), "Failed to create Vulkan instance");
}

void VulkanContext::_CreateSurface()
{
  CheckVk(glfwCreateWindowSurface(_instance, _window, nullptr, &_surface), "Failed to create GLFW Vulkan surface");
}

void VulkanContext::_PickPhysicalDevice()
{
  uint32_t deviceCount = 0;
  CheckVk(vkEnumeratePhysicalDevices(_instance, &deviceCount, nullptr), "Failed to enumerate physical devices");
  if (deviceCount == 0) {
    throw std::runtime_error("No Vulkan physical devices found");
  }

  std::vector<VkPhysicalDevice> devices(deviceCount);
  CheckVk(vkEnumeratePhysicalDevices(_instance, &deviceCount, devices.data()), "Failed to fetch physical devices");

  for (VkPhysicalDevice device : devices) {
    const QueueFamilyIndices indices = _FindQueueFamilies(device);
    const SwapchainSupportDetails swapchainSupport = _QuerySwapchainSupport(device);

    uint32_t extensionCount = 0;
    vkEnumerateDeviceExtensionProperties(device, nullptr, &extensionCount, nullptr);
    std::vector<VkExtensionProperties> availableExtensions(extensionCount);
    vkEnumerateDeviceExtensionProperties(device, nullptr, &extensionCount, availableExtensions.data());

    std::set<std::string> requiredExtensions(kRequiredDeviceExtensions.begin(), kRequiredDeviceExtensions.end());
    for (const VkExtensionProperties& extension : availableExtensions) {
      requiredExtensions.erase(extension.extensionName);
    }

    if (indices.IsComplete() && requiredExtensions.empty() && !swapchainSupport.formats.empty() &&
        !swapchainSupport.presentModes.empty())
    {
      _physicalDevice = device;
      _queueFamilies = indices;
      return;
    }
  }

  throw std::runtime_error("Failed to find a suitable Vulkan physical device");
}

void VulkanContext::_CreateLogicalDevice()
{
  std::set<uint32_t> queueFamilies = {_queueFamilies.graphicsFamily, _queueFamilies.presentFamily};
  std::vector<VkDeviceQueueCreateInfo> queueCreateInfos;
  float queuePriority = 1.0f;

  for (uint32_t queueFamily : queueFamilies) {
    VkDeviceQueueCreateInfo queueCreateInfo{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    queueCreateInfo.queueFamilyIndex = queueFamily;
    queueCreateInfo.queueCount = 1;
    queueCreateInfo.pQueuePriorities = &queuePriority;
    queueCreateInfos.push_back(queueCreateInfo);
  }

  VkPhysicalDeviceFeatures deviceFeatures{};

  VkDeviceCreateInfo createInfo{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
  createInfo.queueCreateInfoCount = static_cast<uint32_t>(queueCreateInfos.size());
  createInfo.pQueueCreateInfos = queueCreateInfos.data();
  createInfo.pEnabledFeatures = &deviceFeatures;
  createInfo.enabledExtensionCount = static_cast<uint32_t>(kRequiredDeviceExtensions.size());
  createInfo.ppEnabledExtensionNames = kRequiredDeviceExtensions.data();

  CheckVk(vkCreateDevice(_physicalDevice, &createInfo, nullptr, &_device), "Failed to create Vulkan device");
  vkGetDeviceQueue(_device, _queueFamilies.graphicsFamily, 0, &_graphicsQueue);
  vkGetDeviceQueue(_device, _queueFamilies.presentFamily, 0, &_presentQueue);
}

void VulkanContext::_CreateSwapchain(uint32_t width, uint32_t height)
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

  _swapchainImageFormat = surfaceFormat.format;
}

void VulkanContext::_DestroySwapchain()
{
  for (VkFramebuffer framebuffer : _swapchainFramebuffers) {
    vkDestroyFramebuffer(_device, framebuffer, nullptr);
  }
  _swapchainFramebuffers.clear();

  if (_swapchainRenderPass != VK_NULL_HANDLE) {
    vkDestroyRenderPass(_device, _swapchainRenderPass, nullptr);
    _swapchainRenderPass = VK_NULL_HANDLE;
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

void VulkanContext::_CreateSwapchainRenderPass()
{
  VkAttachmentDescription attachment{};
  attachment.format = _swapchainImageFormat;
  attachment.samples = VK_SAMPLE_COUNT_1_BIT;
  attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
  attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
  attachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
  attachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
  attachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
  attachment.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;

  VkAttachmentReference attachmentRef{};
  attachmentRef.attachment = 0;
  attachmentRef.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

  VkSubpassDescription subpass{};
  subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
  subpass.colorAttachmentCount = 1;
  subpass.pColorAttachments = &attachmentRef;

  VkSubpassDependency dependency{};
  dependency.srcSubpass = VK_SUBPASS_EXTERNAL;
  dependency.dstSubpass = 0;
  dependency.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
  dependency.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
  dependency.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;

  VkRenderPassCreateInfo renderPassInfo{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
  renderPassInfo.attachmentCount = 1;
  renderPassInfo.pAttachments = &attachment;
  renderPassInfo.subpassCount = 1;
  renderPassInfo.pSubpasses = &subpass;
  renderPassInfo.dependencyCount = 1;
  renderPassInfo.pDependencies = &dependency;

  CheckVk(vkCreateRenderPass(_device, &renderPassInfo, nullptr, &_swapchainRenderPass),
          "Failed to create swapchain render pass");
}

void VulkanContext::_CreatePanelRenderPass()
{
  VkAttachmentDescription attachment{};
  attachment.format = kPanelColorFormat;
  attachment.samples = VK_SAMPLE_COUNT_1_BIT;
  attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
  attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
  attachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
  attachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
  attachment.initialLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
  attachment.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

  VkAttachmentReference attachmentRef{};
  attachmentRef.attachment = 0;
  attachmentRef.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

  VkSubpassDescription subpass{};
  subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
  subpass.colorAttachmentCount = 1;
  subpass.pColorAttachments = &attachmentRef;

  std::array<VkSubpassDependency, 2> dependencies{};
  dependencies[0].srcSubpass = VK_SUBPASS_EXTERNAL;
  dependencies[0].dstSubpass = 0;
  dependencies[0].srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
  dependencies[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
  dependencies[0].srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
  dependencies[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;

  dependencies[1].srcSubpass = 0;
  dependencies[1].dstSubpass = VK_SUBPASS_EXTERNAL;
  dependencies[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
  dependencies[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
  dependencies[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
  dependencies[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;

  VkRenderPassCreateInfo renderPassInfo{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
  renderPassInfo.attachmentCount = 1;
  renderPassInfo.pAttachments = &attachment;
  renderPassInfo.subpassCount = 1;
  renderPassInfo.pSubpasses = &subpass;
  renderPassInfo.dependencyCount = static_cast<uint32_t>(dependencies.size());
  renderPassInfo.pDependencies = dependencies.data();

  CheckVk(vkCreateRenderPass(_device, &renderPassInfo, nullptr, &_panelRenderPass),
          "Failed to create panel render pass");
}

void VulkanContext::_CreateSwapchainImageViews()
{
  _swapchainImageViews.clear();
  _swapchainImageViews.reserve(_swapchainImages.size());

  for (VkImage image : _swapchainImages) {
    _swapchainImageViews.push_back(_CreateImageView(image, _swapchainImageFormat));
  }
}

void VulkanContext::_CreateSwapchainFramebuffers()
{
  _swapchainFramebuffers.clear();
  _swapchainFramebuffers.reserve(_swapchainImageViews.size());

  for (VkImageView imageView : _swapchainImageViews) {
    VkFramebufferCreateInfo framebufferInfo{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
    framebufferInfo.renderPass = _swapchainRenderPass;
    framebufferInfo.attachmentCount = 1;
    framebufferInfo.pAttachments = &imageView;
    framebufferInfo.width = _swapchainExtent.width;
    framebufferInfo.height = _swapchainExtent.height;
    framebufferInfo.layers = 1;

    VkFramebuffer framebuffer = VK_NULL_HANDLE;
    CheckVk(vkCreateFramebuffer(_device, &framebufferInfo, nullptr, &framebuffer),
            "Failed to create swapchain framebuffer");
    _swapchainFramebuffers.push_back(framebuffer);
  }
}

void VulkanContext::_CreateCommandPool()
{
  VkCommandPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
  poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
  poolInfo.queueFamilyIndex = _queueFamilies.graphicsFamily;
  CheckVk(vkCreateCommandPool(_device, &poolInfo, nullptr, &_commandPool), "Failed to create command pool");
}

void VulkanContext::_CreateCommandBuffer()
{
  VkCommandBufferAllocateInfo allocateInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
  allocateInfo.commandPool = _commandPool;
  allocateInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
  allocateInfo.commandBufferCount = 1;
  CheckVk(vkAllocateCommandBuffers(_device, &allocateInfo, &_commandBuffer), "Failed to allocate command buffer");
}

void VulkanContext::_CreateSyncObjects()
{
  VkSemaphoreCreateInfo semaphoreInfo{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
  VkFenceCreateInfo fenceInfo{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
  fenceInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT;

  CheckVk(vkCreateSemaphore(_device, &semaphoreInfo, nullptr, &_frameSync.imageAvailable),
          "Failed to create image available semaphore");
  CheckVk(vkCreateSemaphore(_device, &semaphoreInfo, nullptr, &_frameSync.renderFinished),
          "Failed to create render finished semaphore");
  CheckVk(vkCreateFence(_device, &fenceInfo, nullptr, &_frameSync.inFlight), "Failed to create in-flight fence");
}

void VulkanContext::_CreateDescriptorPool()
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

void VulkanContext::_CreateDescriptorSetLayout()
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
}

void VulkanContext::_CreateSampler()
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
}

void VulkanContext::_CreatePipelines()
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
  createLayout(_composePipelineLayout, _sampledImageDescriptorSetLayout, sizeof(ComposePushConstants));

  auto createPipeline = [this](const std::filesystem::path& vertPath,
                               const std::filesystem::path& fragPath,
                               VkRenderPass renderPass,
                               VkPipelineLayout layout,
                               VkPipeline& pipeline) {
    const VkShaderModule vertModule = _CreateShaderModule(vertPath);
    const VkShaderModule fragModule = _CreateShaderModule(fragPath);

    std::array<VkPipelineShaderStageCreateInfo, 2> shaderStages{};
    shaderStages[0] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    shaderStages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    shaderStages[0].module = vertModule;
    shaderStages[0].pName = "main";
    shaderStages[1] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    shaderStages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    shaderStages[1].module = fragModule;
    shaderStages[1].pName = "main";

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
    createInfo.renderPass = renderPass;
    createInfo.subpass = 0;

    CheckVk(vkCreateGraphicsPipelines(_device, VK_NULL_HANDLE, 1, &createInfo, nullptr, &pipeline),
            "Failed to create graphics pipeline");
    vkDestroyShaderModule(_device, vertModule, nullptr);
    vkDestroyShaderModule(_device, fragModule, nullptr);
  };

  createPipeline(_shaderDirectory / "panel_rect.vert.spv",
                 _shaderDirectory / "panel_rect.frag.spv",
                 _panelRenderPass,
                 _rectPipelineLayout,
                 _rectPipeline);
  createPipeline(_shaderDirectory / "panel_text.vert.spv",
                 _shaderDirectory / "panel_text.frag.spv",
                 _panelRenderPass,
                 _textPipelineLayout,
                 _textPipeline);
  createPipeline(_shaderDirectory / "composite.vert.spv",
                 _shaderDirectory / "composite.frag.spv",
                 _swapchainRenderPass,
                 _composePipelineLayout,
                 _composePipeline);
}

void VulkanContext::_DestroyPipelines()
{
  if (_composePipeline != VK_NULL_HANDLE) {
    vkDestroyPipeline(_device, _composePipeline, nullptr);
    _composePipeline = VK_NULL_HANDLE;
  }
  if (_textPipeline != VK_NULL_HANDLE) {
    vkDestroyPipeline(_device, _textPipeline, nullptr);
    _textPipeline = VK_NULL_HANDLE;
  }
  if (_rectPipeline != VK_NULL_HANDLE) {
    vkDestroyPipeline(_device, _rectPipeline, nullptr);
    _rectPipeline = VK_NULL_HANDLE;
  }
  if (_composePipelineLayout != VK_NULL_HANDLE) {
    vkDestroyPipelineLayout(_device, _composePipelineLayout, nullptr);
    _composePipelineLayout = VK_NULL_HANDLE;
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

void VulkanContext::_LoadFontAtlas(const std::filesystem::path& fontPath)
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
    glyphInfo.u0 = static_cast<float>(static_cast<double>(cellX) + glyphUvInset) /
                   static_cast<float>(_fontAtlas.width);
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
        left   = b.l;
        bottom = b.b;
        right  = b.r;
        top    = b.t;
      }

      const double glyphWidth = std::max(right - left, 1e-4);
      const double glyphHeight = std::max(top - bottom, 1e-4);
      const double usableSize = static_cast<double>(glyphCellSize) - glyphPadding * 2.0;
      const double scale = usableSize / std::max(glyphWidth, glyphHeight);
      const Vector2 translate(glyphPadding / scale - left, glyphPadding / scale - bottom);
      const SDFTransformation transformation(Projection(scale, translate), Range(_fontAtlas.pxRange / scale));

      glyphInfo.planeLeft = static_cast<float>(left - (glyphPadding - glyphUvInset) / scale);
      glyphInfo.planeBottom = static_cast<float>(bottom - (glyphPadding - glyphUvInset) / scale);
      glyphInfo.planeRight =
          static_cast<float>(left + (static_cast<double>(glyphCellSize) - glyphPadding - glyphUvInset) / scale);
      glyphInfo.planeTop =
          static_cast<float>(bottom + (static_cast<double>(glyphCellSize) - glyphPadding - glyphUvInset) / scale);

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

  VkBuffer stagingBuffer = VK_NULL_HANDLE;
  VkDeviceMemory stagingMemory = VK_NULL_HANDLE;
  _CreateBuffer(static_cast<VkDeviceSize>(atlasPixels.size()),
                VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                stagingBuffer,
                stagingMemory);

  void* mappedMemory = nullptr;
  CheckVk(vkMapMemory(_device, stagingMemory, 0, VK_WHOLE_SIZE, 0, &mappedMemory),
          "Failed to map font atlas staging buffer");
  std::memcpy(mappedMemory, atlasPixels.data(), atlasPixels.size());
  vkUnmapMemory(_device, stagingMemory);

  _CreateImage(_fontAtlas.width,
               _fontAtlas.height,
               kPanelColorFormat,
               VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
               _fontAtlas.image,
               _fontAtlas.memory);
  _TransitionImageLayout(
      _fontAtlas.image, kPanelColorFormat, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
  _CopyBufferToImage(stagingBuffer, _fontAtlas.image, _fontAtlas.width, _fontAtlas.height);
  _TransitionImageLayout(_fontAtlas.image,
                         kPanelColorFormat,
                         VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                         VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);

  vkDestroyBuffer(_device, stagingBuffer, nullptr);
  vkFreeMemory(_device, stagingMemory, nullptr);

  _fontAtlas.imageView = _CreateImageView(_fontAtlas.image, kPanelColorFormat);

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

void VulkanContext::_DestroyFontAtlas()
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
    vkDestroyImage(_device, _fontAtlas.image, nullptr);
  }
  if (_fontAtlas.memory != VK_NULL_HANDLE) {
    vkFreeMemory(_device, _fontAtlas.memory, nullptr);
  }

  _fontAtlas = FontAtlas{};
}

void VulkanContext::_RecreateSwapchain(uint32_t width, uint32_t height)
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
  _CreateSwapchainRenderPass();
  _CreateSwapchainImageViews();
  _CreatePipelines();
  _CreateSwapchainFramebuffers();
}

VulkanContext::QueueFamilyIndices VulkanContext::_FindQueueFamilies(VkPhysicalDevice device) const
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

VulkanContext::SwapchainSupportDetails VulkanContext::_QuerySwapchainSupport(VkPhysicalDevice device) const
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

uint32_t VulkanContext::_FindMemoryType(uint32_t typeFilter, VkMemoryPropertyFlags properties) const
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

VkShaderModule VulkanContext::_CreateShaderModule(const std::filesystem::path& shaderPath) const
{
  const std::vector<char> shaderBytes = ReadBinaryFile(shaderPath);

  VkShaderModuleCreateInfo createInfo{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
  createInfo.codeSize = shaderBytes.size();
  createInfo.pCode = reinterpret_cast<const uint32_t*>(shaderBytes.data());

  VkShaderModule shaderModule = VK_NULL_HANDLE;
  CheckVk(vkCreateShaderModule(_device, &createInfo, nullptr, &shaderModule), "Failed to create shader module");
  return shaderModule;
}

VkExtent2D VulkanContext::_ChooseSwapchainExtent(uint32_t width,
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

VkSurfaceFormatKHR VulkanContext::_ChooseSurfaceFormat(const std::vector<VkSurfaceFormatKHR>& formats) const
{
  for (const VkSurfaceFormatKHR& format : formats) {
    if (format.format == VK_FORMAT_B8G8R8A8_UNORM && format.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
      return format;
    }
  }

  return formats.front();
}

VkPresentModeKHR VulkanContext::_ChoosePresentMode(const std::vector<VkPresentModeKHR>& presentModes) const
{
  for (VkPresentModeKHR presentMode : presentModes) {
    if (presentMode == VK_PRESENT_MODE_MAILBOX_KHR) {
      return presentMode;
    }
  }

  return VK_PRESENT_MODE_FIFO_KHR;
}

VulkanContext::GlyphInfo VulkanContext::_ResolveGlyph(char codepoint) const
{
  if (const auto iterator = _fontAtlas.glyphs.find(codepoint); iterator != _fontAtlas.glyphs.end()) {
    return iterator->second;
  }
  if (const auto fallback = _fontAtlas.glyphs.find('?'); fallback != _fontAtlas.glyphs.end()) {
    return fallback->second;
  }
  return GlyphInfo{};
}

void VulkanContext::_CreateImage(uint32_t width,
                                 uint32_t height,
                                 VkFormat format,
                                 VkImageUsageFlags usage,
                                 VkImage& image,
                                 VkDeviceMemory& memory) const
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

  CheckVk(vkCreateImage(_device, &createInfo, nullptr, &image), "Failed to create image");

  VkMemoryRequirements memoryRequirements{};
  vkGetImageMemoryRequirements(_device, image, &memoryRequirements);

  VkMemoryAllocateInfo allocateInfo{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
  allocateInfo.allocationSize = memoryRequirements.size;
  allocateInfo.memoryTypeIndex = _FindMemoryType(memoryRequirements.memoryTypeBits,
                                                 VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);

  CheckVk(vkAllocateMemory(_device, &allocateInfo, nullptr, &memory), "Failed to allocate image memory");
  CheckVk(vkBindImageMemory(_device, image, memory, 0), "Failed to bind image memory");
}

VkImageView VulkanContext::_CreateImageView(VkImage image, VkFormat format) const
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

void VulkanContext::_CreateBuffer(VkDeviceSize size,
                                  VkBufferUsageFlags usage,
                                  VkMemoryPropertyFlags properties,
                                  VkBuffer& buffer,
                                  VkDeviceMemory& memory) const
{
  VkBufferCreateInfo createInfo{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
  createInfo.size = size;
  createInfo.usage = usage;
  createInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

  CheckVk(vkCreateBuffer(_device, &createInfo, nullptr, &buffer), "Failed to create buffer");

  VkMemoryRequirements memoryRequirements{};
  vkGetBufferMemoryRequirements(_device, buffer, &memoryRequirements);

  VkMemoryAllocateInfo allocateInfo{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
  allocateInfo.allocationSize = memoryRequirements.size;
  allocateInfo.memoryTypeIndex = _FindMemoryType(memoryRequirements.memoryTypeBits, properties);

  CheckVk(vkAllocateMemory(_device, &allocateInfo, nullptr, &memory), "Failed to allocate buffer memory");
  CheckVk(vkBindBufferMemory(_device, buffer, memory, 0), "Failed to bind buffer memory");
}

void VulkanContext::_CopyBufferToImage(VkBuffer buffer, VkImage image, uint32_t width, uint32_t height) const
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

void VulkanContext::_TransitionImageLayout(VkImage image,
                                           VkFormat,
                                           VkImageLayout oldLayout,
                                           VkImageLayout newLayout) const
{
  VkCommandBuffer commandBuffer = VK_NULL_HANDLE;
  _BeginSingleUseCommands(commandBuffer);
  _RecordImageBarrier(commandBuffer, image, oldLayout, newLayout);
  _EndSingleUseCommands(commandBuffer);
}

void VulkanContext::_RecordImageBarrier(VkCommandBuffer commandBuffer,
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
  else if (oldLayout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL &&
           newLayout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL)
  {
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
  else if ((oldLayout == VK_IMAGE_LAYOUT_UNDEFINED || oldLayout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) &&
           newLayout == VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL)
  {
    barrier.srcAccessMask = oldLayout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL ? VK_ACCESS_SHADER_READ_BIT : 0;
    barrier.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    sourceStage = oldLayout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL ? VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT :
                                                                          VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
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
  else {
    sourceStage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    destinationStage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
  }

  vkCmdPipelineBarrier(commandBuffer, sourceStage, destinationStage, 0, 0, nullptr, 0, nullptr, 1, &barrier);
}

void VulkanContext::_BeginSingleUseCommands(VkCommandBuffer& commandBuffer) const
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

void VulkanContext::_EndSingleUseCommands(VkCommandBuffer commandBuffer) const
{
  CheckVk(vkEndCommandBuffer(commandBuffer), "Failed to end single-use command buffer");

  VkSubmitInfo submitInfo{VK_STRUCTURE_TYPE_SUBMIT_INFO};
  submitInfo.commandBufferCount = 1;
  submitInfo.pCommandBuffers = &commandBuffer;

  CheckVk(vkQueueSubmit(_graphicsQueue, 1, &submitInfo, VK_NULL_HANDLE), "Failed to submit single-use command buffer");
  CheckVk(vkQueueWaitIdle(_graphicsQueue), "Failed to wait for queue idle");
  vkFreeCommandBuffers(_device, _commandPool, 1, &commandBuffer);
}

void VulkanContext::_BeginRenderPass(VkCommandBuffer commandBuffer,
                                     VkRenderPass renderPass,
                                     VkFramebuffer framebuffer,
                                     VkExtent2D extent,
                                     const VkClearColorValue& clearColor) const
{
  VkClearValue clearValue{};
  clearValue.color = clearColor;

  VkRenderPassBeginInfo beginInfo{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
  beginInfo.renderPass = renderPass;
  beginInfo.framebuffer = framebuffer;
  beginInfo.renderArea.extent = extent;
  beginInfo.clearValueCount = 1;
  beginInfo.pClearValues = &clearValue;

  vkCmdBeginRenderPass(commandBuffer, &beginInfo, VK_SUBPASS_CONTENTS_INLINE);
}

void VulkanContext::_RecordRectDraw(VkCommandBuffer commandBuffer,
                                    const Canvas& canvas,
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
  pushConstants.canvasSize[0] = static_cast<float>(canvas._width);
  pushConstants.canvasSize[1] = static_cast<float>(canvas._height);

  vkCmdPushConstants(commandBuffer,
                     _rectPipelineLayout,
                     VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                     0,
                     static_cast<uint32_t>(sizeof(RectPushConstants)),
                     &pushConstants);
  vkCmdDraw(commandBuffer, 6, 1, 0, 0);
}

void VulkanContext::_RecordTextDraw(VkCommandBuffer commandBuffer,
                                    const Canvas& canvas,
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
      pushConstants.canvasSize[0] = static_cast<float>(canvas._width);
      pushConstants.canvasSize[1] = static_cast<float>(canvas._height);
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
