#include "EditorApplication.h"
#include "app/PluginPathResolver.h"
#include "logging/Logger.h"
#include "scene/StageLoader.h"
#include "ui/FileDialog.h"

#include <cstdlib>
#include <initializer_list>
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

}  // namespace

EditorApplication::EditorApplication()
{
  wolfi::logging::Logger::Log("WolfiKano init window");
  _InitializeWindow();
}

int EditorApplication::Run()
{
  int framebufferWidth = 0;
  int framebufferHeight = 0;

  while (!glfwWindowShouldClose(_window)) {
    glfwPollEvents();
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

  _workspace.ReleaseRenderResources();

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

  if (aspectRatio > 16 / 9) {
    _window = glfwCreateWindow(4 / 3 * height, 0.75f * height, "WolfiKano", nullptr, nullptr);
  }
  else {
    _window = glfwCreateWindow(0.75f * width, 0.75f * height, "WolfiKano", nullptr, nullptr);
  }
  if (_window == nullptr) {
    glfwTerminate();
    throw std::runtime_error("Failed to create GLFW window");
  }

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
  _ConfigureMenuBar();
  _workspace.SetMenuBar(&_menuBar);
  _workspace.Init(_window, _framebufferWidth, _framebufferHeight);
}

void EditorApplication::_ConfigureMenuBar()
{
  // Adds a menu whose entries are placeholders that only log their selection.
  auto addPlaceholderMenu = [this](const std::string& menuLabel, std::initializer_list<std::string> itemLabels) {
    ui::Menu& menu = _menuBar.AddMenu(menuLabel);
    for (const std::string& itemLabel : itemLabels) {
      menu.items.push_back(ui::MenuItem{itemLabel, [message = "Menu: " + menuLabel + " > " + itemLabel] {
                                          wolfi::logging::Logger::Log(message);
                                        }});
    }
    return &menu;
  };

  ui::Menu* fileMenu = addPlaceholderMenu("File", {"New", "Open...", "Import...", "Save", "Save As...", "Exit"});
  fileMenu->items[1].onClick = [this] {
    const std::string path = ui::OpenUsdFileDialog();
    if (path.empty()) {
      return;
    }
    if (!ui::IsSupportedUsdFile(path)) {
      wolfi::logging::Logger::Log("Open: unsupported file type (only .usd, .usda and .usdc are supported): " + path);
      return;
    }

    pxr::UsdStageRefPtr stage = scene::OpenStageForYUpViewport(path);
    if (!stage) {
      wolfi::logging::Logger::Log("Open: failed to open USD stage: " + path);
      return;
    }

    wolfi::logging::Logger::Log("Open: loaded " + path);
    _workspace.SetStage(std::move(stage));
  };
  fileMenu->items[2].onClick = [this] {
    const std::string path = ui::OpenUsdFileDialog();
    if (path.empty()) {
      return;
    }
    if (!ui::IsSupportedUsdFile(path)) {
      wolfi::logging::Logger::Log("Import: unsupported file type (only .usd, .usda and .usdc are supported): " + path);
      return;
    }

    const pxr::SdfPath importedPath = scene::ImportIntoStage(_workspace.GetStage(), path);
    if (importedPath.IsEmpty()) {
      wolfi::logging::Logger::Log("Import: failed to import USD file: " + path);
      return;
    }

    wolfi::logging::Logger::Log("Import: added " + path + " at " + importedPath.GetString());
    _workspace.NotifyStageContentsChanged();
  };

  addPlaceholderMenu("Edit", {"Undo", "Redo", "Cut", "Copy", "Paste"});
  addPlaceholderMenu("Panels", {"Viewport", "Log", "Properties", "Stage Graph", "Material Graph", "Playback"});
  addPlaceholderMenu("Help", {"Documentation", "About"});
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
  (void)codepoint;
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
