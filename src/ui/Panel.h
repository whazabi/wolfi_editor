#pragma once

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
  Panel(int x, int y, int width, int height) : _bounds{x, y, width, height} {}
  explicit Panel(const PanelBounds& bounds) : _bounds(bounds) {}
  ~Panel() = default;

  void SetBounds(int x, int y, int width, int height);
  void SetBounds(const PanelBounds& bounds);

  [[nodiscard]] int GetX() const;
  [[nodiscard]] int GetY() const;
  [[nodiscard]] int GetWidth() const;
  [[nodiscard]] int GetHeight() const;
  [[nodiscard]] const PanelBounds& GetBounds() const;

 private:
  PanelBounds _bounds{};
};

inline void Panel::SetBounds(int x, int y, int width, int height)
{
  _bounds = PanelBounds{x, y, width, height};
}

inline void Panel::SetBounds(const PanelBounds& bounds)
{
  _bounds = bounds;
}

inline int Panel::GetX() const
{
  return _bounds.x;
}

inline int Panel::GetY() const
{
  return _bounds.y;
}

inline int Panel::GetWidth() const
{
  return _bounds.width;
}

inline int Panel::GetHeight() const
{
  return _bounds.height;
}

inline const PanelBounds& Panel::GetBounds() const
{
  return _bounds;
}

}  // namespace wolfi::ui
