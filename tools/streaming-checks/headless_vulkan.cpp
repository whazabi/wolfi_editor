// Lets an unmodified HgiVulkan start without a display server.
//
// HgiVulkan opens the X display whenever Vulkan offers window surfaces, and
// crashes if there is none. Without surfaces it never asks. The functions below
// replace the Vulkan loader's for the whole process, because the dynamic linker
// looks for symbols in the executable first, and hide the window extensions.
// This needs ENABLE_EXPORTS on the executable and works on Linux only.

#include <vulkan/vulkan.h>

#include <dlfcn.h>

#include <algorithm>
#include <cstring>
#include <vector>

namespace {

// Calls `enumerate` like Vulkan's two-step enumeration functions, leaving out every extension whose name contains
// `hidden`.
template<typename Enumerate>
VkResult _EnumerateWithout(const char* hidden, uint32_t* count, VkExtensionProperties* properties, Enumerate enumerate)
{
  uint32_t available = 0;
  VkResult result = enumerate(&available, nullptr);
  if (result != VK_SUCCESS) {
    return result;
  }
  std::vector<VkExtensionProperties> extensions(available);
  result = enumerate(&available, extensions.data());
  if (result != VK_SUCCESS) {
    return result;
  }
  extensions.resize(available);
  std::erase_if(extensions, [hidden](const VkExtensionProperties& extension) {
    return std::strstr(extension.extensionName, hidden) != nullptr;
  });

  const uint32_t found = static_cast<uint32_t>(extensions.size());
  if (properties == nullptr) {
    *count = found;
    return VK_SUCCESS;
  }
  *count = std::min(*count, found);
  std::copy_n(extensions.begin(), *count, properties);
  return *count < found ? VK_INCOMPLETE : VK_SUCCESS;
}

}  // namespace

extern "C" {

VKAPI_ATTR VkResult VKAPI_CALL vkEnumerateInstanceExtensionProperties(const char* layer,
                                                                      uint32_t* count,
                                                                      VkExtensionProperties* properties)
{
  static const auto next = reinterpret_cast<PFN_vkEnumerateInstanceExtensionProperties>(
      dlsym(RTLD_NEXT, "vkEnumerateInstanceExtensionProperties"));
  if (next == nullptr) {
    return VK_ERROR_INITIALIZATION_FAILED;
  }
  return _EnumerateWithout(
      "surface", count, properties, [layer](uint32_t* n, VkExtensionProperties* p) { return next(layer, n, p); });
}

// Swapchains depend on surfaces, so they have to go too.
VKAPI_ATTR VkResult VKAPI_CALL vkEnumerateDeviceExtensionProperties(VkPhysicalDevice device,
                                                                    const char* layer,
                                                                    uint32_t* count,
                                                                    VkExtensionProperties* properties)
{
  static const auto next = reinterpret_cast<PFN_vkEnumerateDeviceExtensionProperties>(
      dlsym(RTLD_NEXT, "vkEnumerateDeviceExtensionProperties"));
  if (next == nullptr) {
    return VK_ERROR_INITIALIZATION_FAILED;
  }
  return _EnumerateWithout("swapchain", count, properties, [device, layer](uint32_t* n, VkExtensionProperties* p) {
    return next(device, layer, n, p);
  });
}

}  // extern "C"
