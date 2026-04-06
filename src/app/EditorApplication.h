#pragma once

#include "Workspace.h"

#include <GLFW/glfw3.h>

namespace wolfi::app {

class EditorApplication {
 public:
  EditorApplication();
  ~EditorApplication() = default;
  int Run();

 private:
  void _InitializeWindow();

  GLFWwindow* _window = nullptr;
  void* _windowHandle = nullptr;
  Workspace _workspace;

  int _framebufferWidth = 0;
  int _framebufferHeight = 0;
};
}  // namespace wolfi::app
