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

  const float w = static_cast<float>(canvas->GetWidth());

  canvas->Draw(0.0f, 0.0f, w, 28.0f, render::Color{0.15f, 0.18f, 0.23f, 1.0f});
  canvas->DrawText("LogPanel", 12.0f, 6.0f, 18.0f, render::Color{0.95f, 0.97f, 0.98f, 1.0f});
  canvas->DrawText("Vulkan canvas online", 12.0f, 42.0f, 20.0f, render::Color{0.86f, 0.88f, 0.92f, 1.0f});
  canvas->DrawText("> MSDF test text rendering", 12.0f, 70.0f, 16.0f, render::Color{0.60f, 0.86f, 0.64f, 1.0f});
}

}  // namespace wolfi::ui
