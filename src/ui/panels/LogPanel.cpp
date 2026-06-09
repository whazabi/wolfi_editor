#include "ui/panels/LogPanel.h"

namespace wolfi::ui {

void LogPanel::Draw()
{
  Panel::Draw();

  DrawText("Vulkan dynamic rendering online", 12.0f, _header.size + 14.0f, 20.0f,
           render::Color{0.86f, 0.88f, 0.92f, 1.0f});
  DrawText("> MSDF test text rendering", 12.0f, _header.size + 42.0f, 16.0f,
           render::Color{0.60f, 0.86f, 0.64f, 1.0f});

  DrawHeader();
}

}  // namespace wolfi::ui
