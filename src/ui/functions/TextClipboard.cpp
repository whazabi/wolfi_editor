#include "ui/functions/TextClipboard.h"

#include <GLFW/glfw3.h>

namespace wolfi::ui::functions {

std::string GetClipboardText()
{
  // GLFW 3.3+ accepts a null window for the clipboard functions.
  const char* text = glfwGetClipboardString(nullptr);
  return text != nullptr ? std::string(text) : std::string();
}

void SetClipboardText(std::string_view text)
{
  const std::string copy(text);
  glfwSetClipboardString(nullptr, copy.c_str());
}

}  // namespace wolfi::ui::functions
