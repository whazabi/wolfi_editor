#include "render/ImageLoader.h"

#include "logging/Logger.h"

#include <png.h>

// The vcpkg NanoSVG package compiles the implementations into NanoSVG::nanosvg / NanoSVG::nanosvgrast,
// so only the declarations are included here.
#include <cstdio>
#include <nanosvg.h>
#include <nanosvgrast.h>

#include <algorithm>
#include <cctype>
#include <memory>
#include <string>

namespace wolfi::render {
namespace {

std::string LowerExtension(const std::filesystem::path& path)
{
  std::string extension = path.extension().string();
  std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char c) {
    return static_cast<char>(std::tolower(c));
  });
  return extension;
}

void LogFailure(std::string_view what, const std::filesystem::path& path)
{
  logging::Logger::Error(std::string("[image] ") + std::string(what) + ": " + path.string());
}

}  // namespace

bool IsVectorImage(const std::filesystem::path& path)
{
  return LowerExtension(path) == ".svg";
}

std::optional<ImageData> LoadPng(const std::filesystem::path& path)
{
  png_image image{};
  image.version = PNG_IMAGE_VERSION;

  if (png_image_begin_read_from_file(&image, path.string().c_str()) == 0) {
    LogFailure(std::string("Failed to open PNG (") + image.message + ")", path);
    return std::nullopt;
  }

  image.format = PNG_FORMAT_RGBA;
  ImageData data;
  data.width = image.width;
  data.height = image.height;
  data.rgba.resize(PNG_IMAGE_SIZE(image));

  if (png_image_finish_read(&image, nullptr, data.rgba.data(), 0, nullptr) == 0) {
    LogFailure(std::string("Failed to decode PNG (") + image.message + ")", path);
    png_image_free(&image);
    return std::nullopt;
  }

  if (data.width == 0 || data.height == 0) {
    LogFailure("PNG has no pixels", path);
    return std::nullopt;
  }
  return data;
}

std::optional<ImageData> RasterizeSvg(const std::filesystem::path& path, uint32_t width, uint32_t height)
{
  if (width == 0 || height == 0) {
    return std::nullopt;
  }

  std::unique_ptr<NSVGimage, decltype(&nsvgDelete)> svg(nsvgParseFromFile(path.string().c_str(), "px", 96.0f),
                                                       &nsvgDelete);
  if (!svg || svg->width <= 0.0f || svg->height <= 0.0f) {
    LogFailure("Failed to parse SVG", path);
    return std::nullopt;
  }

  std::unique_ptr<NSVGrasterizer, decltype(&nsvgDeleteRasterizer)> rasterizer(nsvgCreateRasterizer(),
                                                                              &nsvgDeleteRasterizer);
  if (!rasterizer) {
    LogFailure("Failed to create SVG rasterizer", path);
    return std::nullopt;
  }

  const float scale = std::min(static_cast<float>(width) / svg->width, static_cast<float>(height) / svg->height);
  const float offsetX = (static_cast<float>(width) - svg->width * scale) * 0.5f;
  const float offsetY = (static_cast<float>(height) - svg->height * scale) * 0.5f;

  ImageData data;
  data.width = width;
  data.height = height;
  data.rgba.assign(static_cast<size_t>(width) * height * 4, 0);
  nsvgRasterize(rasterizer.get(),
                svg.get(),
                offsetX,
                offsetY,
                scale,
                data.rgba.data(),
                static_cast<int>(width),
                static_cast<int>(height),
                static_cast<int>(width * 4));
  return data;
}

std::optional<ImageData> LoadImageFile(const std::filesystem::path& path, uint32_t width, uint32_t height)
{
  std::error_code error;
  if (!std::filesystem::is_regular_file(path, error)) {
    LogFailure("Image file not found", path);
    return std::nullopt;
  }

  const std::string extension = LowerExtension(path);
  if (extension == ".svg") {
    return RasterizeSvg(path, width, height);
  }
  if (extension == ".png") {
    return LoadPng(path);
  }

  LogFailure("Unsupported image format", path);
  return std::nullopt;
}

}  // namespace wolfi::render
