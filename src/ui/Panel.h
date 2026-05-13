#pragma once

#include "render/Canvas.h"

#include <memory>

namespace wolfi::render {
class VulkanContext;
}  // namespace wolfi::render

namespace wolfi::ui {

struct PanelBounds {
  int x = 0;
  int y = 0;
  int width = 0;
  int height = 0;
};

class Panel {
 public:
  Panel() = default;
  Panel(int x, int y, int width, int height);
  explicit Panel(const PanelBounds& bounds);
  virtual ~Panel();

  void SetBounds(int x, int y, int width, int height);
  void SetBounds(const PanelBounds& bounds);

  [[nodiscard]] int GetX() const;
  [[nodiscard]] int GetY() const;
  [[nodiscard]] int GetWidth() const;
  [[nodiscard]] int GetHeight() const;
  [[nodiscard]] const PanelBounds& GetBounds() const;

  [[nodiscard]] render::Canvas& EnsureCanvas(render::VulkanContext& context);
  [[nodiscard]] render::Canvas* GetCanvas();
  [[nodiscard]] const render::Canvas* GetCanvas() const;
  virtual void ReleaseCanvas();

  virtual void OnCanvasReady(render::VulkanContext& context);
  virtual void Draw();
  virtual void OnCursorPos(double x, double y);
  virtual void OnMouseButton(int button, int action);
  virtual void OnScroll(double yoffset);

 private:
  PanelBounds _bounds{};
  std::unique_ptr<render::Canvas> _canvas;
};

}  // namespace wolfi::ui
