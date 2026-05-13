#include "ui/LogPanel.h"

#include "render/Canvas.h"

namespace wolfi::ui {

void LogPanel::Draw()
{
  Panel::Draw();

  render::Canvas* canvas = GetCanvas();
  if (canvas == nullptr) {
    return;
  }

  canvas->DrawText("Vulkan canvas online", 12.0f, 42.0f, 20.0f, render::Color{0.86f, 0.88f, 0.92f, 1.0f});
  canvas->DrawText("> MSDF test text rendering", 12.0f, 70.0f, 16.0f, render::Color{0.60f, 0.86f, 0.64f, 1.0f});
}

}  // namespace wolfi::ui
