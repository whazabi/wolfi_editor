#pragma once

#include "Workspace.h"
#include "ui/MenuBar.h"

#include <GLFW/glfw3.h>

namespace wolfi::app {

class EditorApplication {
 public:
  EditorApplication();
  ~EditorApplication() = default;
  int Run();

 private:
  void _InitializeWindow();
  void _ConfigureMenuBar();

  static void _ScrollCallback(GLFWwindow* window, double xoffset, double yoffset);
  static void _CharCallback(GLFWwindow* window, unsigned int codepoint);
  static void _KeyCallback(GLFWwindow* window, int key, int scancode, int action, int mods);
  static void _CursorPosCallback(GLFWwindow* window, double xpos, double ypos);
  static void _MouseButtonCallback(GLFWwindow* window, int button, int action, int mods);

  GLFWwindow* _window = nullptr;
  void* _windowHandle = nullptr;
  // Declared before _workspace: the workspace holds a non-owning pointer to it.
  ui::MenuBar _menuBar;
  Workspace _workspace;

  int _framebufferWidth = 0;
  int _framebufferHeight = 0;
};
}  // namespace wolfi::app
