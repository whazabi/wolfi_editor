#pragma once

#include <GLFW/glfw3.h>

namespace wolfi::ui::functions {

// Matches the key that produces `letter` in the active keyboard layout (e.g. Z on QWERTZ layouts),
// falling back to the US key position for keys without a printable name.
[[nodiscard]] inline bool IsLayoutKey(int key, char letter, int usKey)
{
  if (const char* name = glfwGetKeyName(key, 0); name != nullptr && name[0] != '\0') {
    return name[1] == '\0' && (name[0] == letter || name[0] == letter - 'a' + 'A');
  }
  return key == usKey;
}

}  // namespace wolfi::ui::functions
