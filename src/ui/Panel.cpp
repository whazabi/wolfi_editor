#include "ui/Panel.h"

#include "render/Canvas.h"
#include "render/VulkanContext.h"

#include <algorithm>

namespace wolfi::ui {

Panel::Panel(int x, int y, int width, int height) : _bounds{x, y, width, height} {}

Panel::Panel(const PanelBounds& bounds) : _bounds(bounds) {}

Panel::~Panel() = default;

void Panel::SetBounds(int x, int y, int width, int height)
{
  _bounds = PanelBounds{x, y, width, height};
}

void Panel::SetBounds(const PanelBounds& bounds)
{
  _bounds = bounds;
}

int Panel::GetX() const
{
  return _bounds.x;
}

int Panel::GetY() const
{
  return _bounds.y;
}

int Panel::GetWidth() const
{
  return _bounds.width;
}

int Panel::GetHeight() const
{
  return _bounds.height;
}

const PanelBounds& Panel::GetBounds() const
{
  return _bounds;
}

render::Canvas& Panel::EnsureCanvas(render::VulkanContext& context)
{
  if (_canvas == nullptr) {
    _canvas = std::make_unique<render::Canvas>();
  }

  _canvas->EnsureResources(
      context, static_cast<uint32_t>(std::max(_bounds.width, 1)), static_cast<uint32_t>(std::max(_bounds.height, 1)));
  OnCanvasReady(context);
  return *_canvas;
}

render::Canvas* Panel::GetCanvas()
{
  return _canvas.get();
}

const render::Canvas* Panel::GetCanvas() const
{
  return _canvas.get();
}

void Panel::ReleaseCanvas()
{
  _canvas.reset();
}

void Panel::SetStage(pxr::UsdStageRefPtr stage)
{
  _stage = stage;
}

pxr::UsdStageRefPtr Panel::GetStage() const
{
  return _stage;
}

void Panel::OnCanvasReady(render::VulkanContext&) {}

void Panel::Draw()
{
  if (_canvas == nullptr) {
    return;
  }

  const float width = static_cast<float>(_canvas->GetWidth());
  const float height = static_cast<float>(_canvas->GetHeight());
  const float border = 2.0f;

  _canvas->Draw(0.0f, 0.0f, width, height, render::Color{0.11f, 0.12f, 0.15f, 1.0f});
  _canvas->Draw(0.0f, 0.0f, width, border, render::Color{0.28f, 0.33f, 0.42f, 1.0f});
  _canvas->Draw(0.0f, 0.0f, border, height, render::Color{0.28f, 0.33f, 0.42f, 1.0f});

  if (!_header.label.empty()) {
    _canvas->Draw(0.0f, 0.0f, width, _header.size, render::Color{0.15f, 0.18f, 0.23f, 1.0f});
    _canvas->DrawText(_header.label.c_str(), 12.0f, 6.0f, 18.0f, render::Color{0.95f, 0.97f, 0.98f, 1.0f});
  }
}

void Panel::OnCursorPos(double, double) {}

void Panel::OnMouseButton(int, int) {}

void Panel::OnScroll(double) {}

}  // namespace wolfi::ui
