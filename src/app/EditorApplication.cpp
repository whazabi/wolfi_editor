#include "EditorApplication.h"
#include "logging/Logger.h"

#include <cstdlib>
#include <stdexcept>
#include <string>
#include <string_view>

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

EditorApplication::EditorApplication()
{
  wolfi::logging::Logger::Log("WolfiKano init window");
  _InitializeWindow();
}

int EditorApplication::Run()
{
  while (!glfwWindowShouldClose(_window)) {
    glfwPollEvents();
  }

  glfwDestroyWindow(_window);
  _window = nullptr;
  glfwTerminate();
  return EXIT_SUCCESS;
}

void EditorApplication::_InitializeWindow()
{

  if (glfwInit() == GLFW_FALSE) {
    throw std::runtime_error("Failed to initialize GLFW");
  }

  glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);

  GLFWMonitor* primaryMonitor = glfwGetPrimaryMonitor();
  const GLFWvidmode* videoMode = primaryMonitor != nullptr ? glfwGetVideoMode(primaryMonitor) : nullptr;

  const int width = videoMode != nullptr ? videoMode->width : 1280;
  const int height = videoMode != nullptr ? videoMode->height : 720;

  _window = glfwCreateWindow(width, height, "WolfiKano", primaryMonitor, nullptr);
  if (_window == nullptr) {
    glfwTerminate();
    throw std::runtime_error("Failed to create GLFW window");
  }

#if defined(GLFW_EXPOSE_NATIVE_WIN32)
  HWND hwnd = glfwGetWin32Window(window);
  SetWindowLongPtr(hwnd, GWL_STYLE, GetWindowLongPtrA(hwnd, GWL_STYLE) & ~(WS_MAXIMIZEBOX | WS_MINIMIZEBOX));
  _windowHandle = (void*)hwnd;
#elif defined(GLFW_EXPOSE_NATIVE_X11)
  Display* display = glfwGetX11Display();
  Window x11Window = glfwGetX11Window(window);

  Atom wmState = XInternAtom(display, "_NET_WM_STATE", False);
  Atom wmStateAbove = XInternAtom(display, "_NET_WM_STATE_ABOVE", False);

  if (wmState != None && wmStateAbove != None) {
    XChangeProperty(display, x11Window, wmState, XA_ATOM, 32, PropModeReplace, (unsigned char*)&wmStateAbove, 1);
  }

  _windowHandle = (void*)x11Window;
#elif defined(GLFW_EXPOSE_NATIVE_WAYLAND)
  struct wl_display* display = glfwGetWaylandDisplay();
  struct wl_surface* surface = glfwGetWaylandWindow(window);
  // Set up Wayland-specific window attributes here
  _windowHandle = (void*)surface;
#endif

  // Set GLFW callbacks
  glfwSetWindowUserPointer(_window, this);
  glfwSetErrorCallback(_window, &Logger::_GlfwErrorCallback);
  glfwSetScrollCallback(_window, &EditorApplication::_ScrollCallback);
  glfwSetCharCallback(_window, &EditorApplication::_CharCallback);
  glfwSetKeyCallback(_window, &EditorApplication::_KeyCallback);
  glfwSetCursorPosCallback(_window, &EditorApplication::_CursorPosCallback);
  glfwSetMouseButtonCallback(_window, &EditorApplication::_MouseButtonCallback);
}

// initialize workspace
int width = 0;
int height = 0;
glfwGetFramebufferSize(_window, &width, &height);
_workspace.Init(width, height);

}  // namespace wolfi::app
