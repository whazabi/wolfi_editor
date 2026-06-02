#pragma once

#include <string>

namespace wolfi::render {

struct Color {
  float r = 1.0f;
  float g = 1.0f;
  float b = 1.0f;
  float a = 1.0f;
};

struct RectCommand {
  float x = 0.0f;
  float y = 0.0f;
  float width = 0.0f;
  float height = 0.0f;
  Color color{};
};

struct TextCommand {
  std::string text;
  float x = 0.0f;
  float y = 0.0f;
  float pixelSize = 16.0f;
  Color color{};
};

}  // namespace wolfi::render
