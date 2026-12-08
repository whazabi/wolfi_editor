#pragma once

namespace wolfi {

// Axis-aligned bounds in the caller's coordinate space. Edges are inclusive.
struct Bounds {
  float x = 0.0f;
  float y = 0.0f;
  float width = 0.0f;
  float height = 0.0f;

  [[nodiscard]] constexpr bool Contains(float pointX, float pointY) const
  {
    return pointX >= x && pointX <= x + width && pointY >= y && pointY <= y + height;
  }

  [[nodiscard]] constexpr bool Intersects(const Bounds& other) const
  {
    return x <= other.x + other.width && x + width >= other.x && y <= other.y + other.height && y + height >= other.y;
  }
};

}  // namespace wolfi
