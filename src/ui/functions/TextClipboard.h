#pragma once

#include <string>
#include <string_view>

namespace wolfi::ui::functions {

// The system clipboard for text (copy/paste in text fields). Unrelated to Clipboard, the scene undo history.
[[nodiscard]] std::string GetClipboardText();
void SetClipboardText(std::string_view text);

}  // namespace wolfi::ui::functions
