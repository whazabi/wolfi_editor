#include "EditorApplication.h"
#include "app/BuildInfo.h"
#include "app/PluginPathResolver.h"
#include "app/RuntimePaths.h"
#include "logging/Logger.h"
#include "render/ImageLoader.h"
#include "render/viewport/LocalViewportBackend.h"
#include "render/viewport/ViewportBackendRegistry.h"
#include "scripting/PythonHost.h"
#include "ui/FileDialog.h"

#include <pxr/usd/usdUtils/stageCache.h>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <vector>

#include <cstdlib>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

#if defined(_WIN32)
#  define GLFW_EXPOSE_NATIVE_WIN32
#  define GLFW_EXPOSE_NATIVE_WGL
#elif defined(__linux__) && defined(USE_WAYLAND)
#  define GLFW_EXPOSE_NATIVE_WAYLAND
#  define GLFW_EXPOSE_NATIVE_EGL
#elif defined(__linux__) && defined(USE_X11)
#  define GLFW_EXPOSE_NATIVE_X11
#endif

#include <GLFW/glfw3native.h>

namespace wolfi::app {
namespace {

std::pair<double, double> GetFramebufferCursorPosition(GLFWwindow* window, double xpos, double ypos)
{
  int windowWidth = 0;
  int windowHeight = 0;
  int framebufferWidth = 0;
  int framebufferHeight = 0;
  glfwGetWindowSize(window, &windowWidth, &windowHeight);
  glfwGetFramebufferSize(window, &framebufferWidth, &framebufferHeight);

  if (windowWidth <= 0 || windowHeight <= 0) {
    return {xpos, ypos};
  }

  return {xpos * static_cast<double>(framebufferWidth) / static_cast<double>(windowWidth),
          ypos * static_cast<double>(framebufferHeight) / static_cast<double>(windowHeight)};
}

std::pair<double, double> GetFramebufferCursorPosition(GLFWwindow* window)
{
  double xpos = 0.0;
  double ypos = 0.0;
  glfwGetCursorPos(window, &xpos, &ypos);
  return GetFramebufferCursorPosition(window, xpos, ypos);
}

// Sets the window/taskbar icon from assets/icons/app_icon.svg (X11, Windows).
// Wayland has no per-window icon API; compositors use the desktop file's icon.
void SetWindowIcon(GLFWwindow* window)
{
  if (glfwGetPlatform() == GLFW_PLATFORM_WAYLAND) {
    return;
  }

  const std::filesystem::path iconPath = AssetDirectory() / "icons" / "app_icon.svg";
  std::vector<render::ImageData> images;
  for (const uint32_t size : {16u, 32u, 48u, 64u, 128u, 256u}) {
    if (std::optional<render::ImageData> image = render::RasterizeSvg(iconPath, size, size)) {
      images.push_back(std::move(*image));
    }
  }
  if (images.empty()) {
    logging::Logger::Warning("Window icon not set: could not load " + iconPath.string());
    return;
  }

  // GLFWimage points into `images`, which is not modified from here on.
  std::vector<GLFWimage> glfwImages;
  glfwImages.reserve(images.size());
  for (render::ImageData& image : images) {
    glfwImages.push_back({static_cast<int>(image.width), static_cast<int>(image.height), image.rgba.data()});
  }
  glfwSetWindowIcon(window, static_cast<int>(glfwImages.size()), glfwImages.data());
}

}  // namespace

EditorApplication::EditorApplication()
{
  logging::Logger::Log(std::string(kEditorName) + " init window");
  _InitializeWindow();
}

int EditorApplication::Run()
{
  int framebufferWidth = 0;
  int framebufferHeight = 0;

  while (!glfwWindowShouldClose(_window)) {
    glfwPollEvents();
    // Results of native file dialogs, which run on worker threads, are handled here on the main thread.
    ui::PollFileDialogs();
    glfwGetFramebufferSize(_window, &framebufferWidth, &framebufferHeight);

    if (framebufferWidth == 0 || framebufferHeight == 0) {
      glfwWaitEvents();
      continue;
    }

    if (framebufferWidth != _framebufferWidth || framebufferHeight != _framebufferHeight) {
      _workspace.Resize(framebufferWidth, framebufferHeight);
      _framebufferWidth = framebufferWidth;
      _framebufferHeight = framebufferHeight;
    }

    _workspace.Render();
  }

  ui::CancelFileDialogs();
  _workspace.ReleaseRenderResources();
  // Stages are released with the workspace, not at static destruction after the renderer is gone.
  pxr::UsdUtilsStageCache::Get().Clear();
  scripting::PythonHost::Get().Shutdown();

  glfwDestroyWindow(_window);
  _window = nullptr;
  glfwTerminate();
  return EXIT_SUCCESS;
}

void EditorApplication::_InitializeWindow()
{
#if defined(__linux__)
  // HgiVulkan creates the VkInstance with VK_KHR_xlib_surface.  On a Wayland
  // session GLFW 3.4+ defaults to a Wayland window, which needs
  // VK_KHR_wayland_surface instead, causing glfwCreateWindowSurface to fail.
  // Force X11 so the surface extension matches what HgiVulkan enables.
  glfwInitHint(GLFW_PLATFORM, GLFW_PLATFORM_X11);
#endif
  if (glfwInit() == GLFW_FALSE) {
    throw std::runtime_error("Failed to initialize GLFW");
  }

  glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
  glfwWindowHint(GLFW_RESIZABLE, GLFW_TRUE);

  GLFWmonitor* primaryMonitor = glfwGetPrimaryMonitor();
  const GLFWvidmode* videoMode = primaryMonitor != nullptr ? glfwGetVideoMode(primaryMonitor) : nullptr;

  const int width = videoMode != nullptr ? videoMode->width : 1600;
  const int height = videoMode != nullptr ? videoMode->height : 900;
  const int aspectRatio = width / height;
  const std::string windowTitle = std::string(kEditorName) + ' ' + kEditorVersion;

  if (aspectRatio > 16 / 9) {
    _window = glfwCreateWindow(4 / 3 * height, 0.75f * height, windowTitle.c_str(), nullptr, nullptr);
  }
  else {
    _window = glfwCreateWindow(0.75f * width, 0.75f * height, windowTitle.c_str(), nullptr, nullptr);
  }
  if (_window == nullptr) {
    glfwTerminate();
    throw std::runtime_error("Failed to create GLFW window");
  }
  SetWindowIcon(_window);

#if defined(GLFW_EXPOSE_NATIVE_WIN32)
  HWND hwnd = glfwGetWin32Window(_window);
  SetWindowLongPtr(hwnd, GWL_STYLE, GetWindowLongPtrA(hwnd, GWL_STYLE));

  _windowHandle = (void*)hwnd;
#elif defined(GLFW_EXPOSE_NATIVE_X11)
  Display* display = glfwGetX11Display();
  Window x11Window = glfwGetX11Window(_window);

  Atom wmState = XInternAtom(display, "_NET_WM_STATE", False);
  Atom wmStateAbove = XInternAtom(display, "_NET_WM_STATE_ABOVE", False);

  if (wmState != None && wmStateAbove != None) {
    XChangeProperty(display, x11Window, wmState, XA_ATOM, 32, PropModeReplace, (unsigned char*)&wmStateAbove, 1);
  }

  _windowHandle = (void*)x11Window;
#elif defined(GLFW_EXPOSE_NATIVE_WAYLAND)
  struct wl_display* display = glfwGetWaylandDisplay();
  struct wl_surface* surface = glfwGetWaylandWindow(_window);
  // Set up Wayland-specific window attributes here
  _windowHandle = (void*)surface;
#endif

  // Set GLFW callbacks
  glfwSetWindowUserPointer(_window, this);
  glfwSetScrollCallback(_window, &EditorApplication::_ScrollCallback);
  glfwSetCharCallback(_window, &EditorApplication::_CharCallback);
  glfwSetKeyCallback(_window, &EditorApplication::_KeyCallback);
  glfwSetCursorPosCallback(_window, &EditorApplication::_CursorPosCallback);
  glfwSetMouseButtonCallback(_window, &EditorApplication::_MouseButtonCallback);

  _framebufferWidth = 0;
  _framebufferHeight = 0;
  glfwGetFramebufferSize(_window, &_framebufferWidth, &_framebufferHeight);

  PluginPathResolver::Initialize();
  // Before the first stage opens: USD must find our interpreter instead of starting its own.
  scripting::PythonHost::Get().Initialize();
  render::RegisterLocalViewportBackends(render::ViewportBackendRegistry::Get());
  _workspace.Init(_window, _framebufferWidth, _framebufferHeight);
}

void EditorApplication::_ScrollCallback(GLFWwindow* window, double /*xoffset*/, double yoffset)
{
  auto* app = static_cast<EditorApplication*>(glfwGetWindowUserPointer(window));
  if (app == nullptr) {
    return;
  }
  const auto [xpos, ypos] = GetFramebufferCursorPosition(window);
  app->_workspace.OnCursorPos(xpos, ypos);
  app->_workspace.OnScroll(yoffset);
}

void EditorApplication::_CharCallback(GLFWwindow* window, unsigned int codepoint)
{
  auto* app = static_cast<EditorApplication*>(glfwGetWindowUserPointer(window));
  if (app == nullptr) {
    return;
  }
  app->_workspace.OnChar(codepoint);
}

void EditorApplication::_KeyCallback(GLFWwindow* window, int key, int /*scancode*/, int action, int mods)
{
  auto* app = static_cast<EditorApplication*>(glfwGetWindowUserPointer(window));
  if (app == nullptr) {
    return;
  }
  app->_workspace.OnKey(key, action, mods);
}

void EditorApplication::_CursorPosCallback(GLFWwindow* window, double xpos, double ypos)
{
  auto* app = static_cast<EditorApplication*>(glfwGetWindowUserPointer(window));
  if (app == nullptr) {
    return;
  }
  const auto [framebufferX, framebufferY] = GetFramebufferCursorPosition(window, xpos, ypos);
  app->_workspace.OnCursorPos(framebufferX, framebufferY);
}

void EditorApplication::_MouseButtonCallback(GLFWwindow* window, int button, int action, int mods)
{
  auto* app = static_cast<EditorApplication*>(glfwGetWindowUserPointer(window));
  if (app == nullptr) {
    return;
  }
  const auto [xpos, ypos] = GetFramebufferCursorPosition(window);
  app->_workspace.OnCursorPos(xpos, ypos);
  app->_workspace.OnMouseButton(button, action, mods);
}

}  // namespace wolfi::app
