#pragma once

#include <cstdint>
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
  // Unit direction of the rect's width edge; (1, 0) is axis-aligned. Other values rotate the rect around
  // (x, y), which is how lines at any angle are drawn. The height edge is perpendicular: (-axisY, axisX).
  float axisX = 1.0f;
  float axisY = 0.0f;
};

struct TextCommand {
  std::string text;
  float x = 0.0f;
  float y = 0.0f;
  float pixelSize = 16.0f;
  Color color{};
};

// Handle of a GPU image owned by VulkanDevice (see VulkanDevice::AcquireImage). 0 is invalid.
using ImageHandle = uint32_t;
constexpr ImageHandle kInvalidImage = 0;

struct ImageCommand {
  ImageHandle image = kInvalidImage;
  float x = 0.0f;
  float y = 0.0f;
  float width = 0.0f;
  float height = 0.0f;
  Color tint{};
};

}  // namespace wolfi::render
