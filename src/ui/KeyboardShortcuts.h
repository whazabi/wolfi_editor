#pragma once

#include <string>
#include <vector>

namespace wolfi::ui {

struct ShortcutEntry {
  std::string action;
  std::string keys;
};

struct ShortcutSection {
  std::string title;
  std::vector<ShortcutEntry> entries;
};

// The input bindings shown in Help > Keyboard Shortcuts, grouped by the panel they act in.
// The "General" section comes first and holds bindings that work anywhere.
// Keep this list in sync when a key binding is added or changed.
[[nodiscard]] const std::vector<ShortcutSection>& GetKeyboardShortcuts();

}  // namespace wolfi::ui
