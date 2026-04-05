#pragma once

namespace wolfi::app {
class Panel {
 public:
  Panel(int x, int y, int width, int height) : posX(x), posY(y), width(width), height(height) {};
  ~Panel() = default;

 private:
  int posX = 0;
  int posY = 0;
  int width = 0;
  int height = 0;
};
}  // namespace wolfi::app
