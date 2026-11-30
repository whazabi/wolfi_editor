#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <vector>

namespace wolfi::render {

// Straight (non-premultiplied) RGBA8 pixels, row-major, top row first.
struct ImageData {
  uint32_t width = 0;
  uint32_t height = 0;
  std::vector<uint8_t> rgba;
};

[[nodiscard]] bool IsVectorImage(const std::filesystem::path& path);

// Loads a PNG at its native resolution.
[[nodiscard]] std::optional<ImageData> LoadPng(const std::filesystem::path& path);

// Rasterizes an SVG into a width x height bitmap. The drawing keeps its aspect ratio and is centered.
[[nodiscard]] std::optional<ImageData> RasterizeSvg(const std::filesystem::path& path, uint32_t width, uint32_t height);

// Dispatches on the file extension. width/height are only used for vector images.
[[nodiscard]] std::optional<ImageData> LoadImageFile(const std::filesystem::path& path,
                                                     uint32_t width,
                                                     uint32_t height);

}  // namespace wolfi::render
