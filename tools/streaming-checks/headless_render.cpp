// Checks that Hydra renders without a window or a display server, as the render
// server will inside its container. Uses the editor's own WolfiHydraEngine.

#include "render/hydra/HydraEngine.h"
#include "render/hydra/renderParams.h"

#include <pxr/base/gf/camera.h>
#include <pxr/base/gf/half.h>
#include <pxr/base/plug/registry.h>
#include <pxr/base/tf/errorMark.h>
#include <pxr/imaging/cameraUtil/framing.h>
#include <pxr/imaging/hd/tokens.h>
#include <pxr/imaging/hdx/tokens.h>
#include <pxr/imaging/hgi/blitCmds.h>
#include <pxr/imaging/hgi/blitCmdsOps.h>
#include <pxr/imaging/hgiVulkan/capabilities.h>
#include <pxr/imaging/hgiVulkan/device.h>
#include <pxr/imaging/hgiVulkan/hgi.h>
#include <pxr/usd/usdGeom/bboxCache.h>
#include <pxr/usd/usdGeom/mesh.h>
#include <pxr/usd/usdGeom/metrics.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

// Xlib, pulled in by HgiVulkan, defines these as macros.
#undef None
#undef Always

namespace {

using Clock = std::chrono::steady_clock;

double _SecondsSince(Clock::time_point start)
{
  return std::chrono::duration<double>(Clock::now() - start).count();
}

pxr::UsdStageRefPtr _MakeTestStage()
{
  pxr::UsdStageRefPtr stage = pxr::UsdStage::CreateInMemory();
  pxr::UsdGeomSetStageUpAxis(stage, pxr::UsdGeomTokens->y);
  // A mesh, not a UsdGeomCube: HdWolfi does not draw implicit shapes.
  pxr::UsdGeomMesh cube = pxr::UsdGeomMesh::Define(stage, pxr::SdfPath("/Cube"));
  cube.CreatePointsAttr(pxr::VtValue(pxr::VtVec3fArray{
      {-1, -1, -1}, {1, -1, -1}, {1, 1, -1}, {-1, 1, -1}, {-1, -1, 1}, {1, -1, 1}, {1, 1, 1}, {-1, 1, 1}}));
  cube.CreateFaceVertexCountsAttr(pxr::VtValue(pxr::VtIntArray(6, 4)));
  cube.CreateFaceVertexIndicesAttr(
      pxr::VtValue(pxr::VtIntArray{0, 3, 2, 1, 4, 5, 6, 7, 0, 1, 5, 4, 2, 3, 7, 6, 1, 2, 6, 5, 0, 4, 7, 3}));
  cube.CreateSubdivisionSchemeAttr(pxr::VtValue(pxr::UsdGeomTokens->none));
  cube.CreateExtentAttr(pxr::VtValue(pxr::VtVec3fArray{{-1, -1, -1}, {1, 1, 1}}));
  cube.CreateDisplayColorAttr(pxr::VtValue(pxr::VtVec3fArray{{0.9f, 0.4f, 0.1f}}));
  return stage;
}

// A camera that looks at the whole scene from the front, above and to the right.
pxr::GfCamera _FrameScene(const pxr::UsdStageRefPtr& stage, double aspect)
{
  pxr::UsdGeomBBoxCache cache(pxr::UsdTimeCode::EarliestTime(),
                              {pxr::UsdGeomTokens->default_, pxr::UsdGeomTokens->render});
  pxr::GfRange3d range = cache.ComputeWorldBound(stage->GetPseudoRoot()).ComputeAlignedRange();
  if (range.IsEmpty()) {
    range = pxr::GfRange3d(pxr::GfVec3d(-1), pxr::GfVec3d(1));
  }
  const double radius = std::max(range.GetSize().GetLength() * 0.5, 1e-4);
  const bool zUp = pxr::UsdGeomGetStageUpAxis(stage) == pxr::UsdGeomTokens->z;
  const pxr::GfVec3d up = zUp ? pxr::GfVec3d(0, 0, 1) : pxr::GfVec3d(0, 1, 0);
  const pxr::GfVec3d direction = (zUp ? pxr::GfVec3d(0.6, -1, 0.5) : pxr::GfVec3d(0.6, 0.5, 1)).GetNormalized();
  const double distance = radius / std::sin(pxr::GfDegreesToRadians(20.0));

  pxr::GfCamera camera;
  camera.SetPerspectiveFromAspectRatioAndFieldOfView(aspect, 40.0f, pxr::GfCamera::FOVVertical);
  camera.SetClippingRange(
      pxr::GfRange1f(static_cast<float>(distance * 0.01), static_cast<float>(distance + radius * 10)));
  camera.SetTransform(
      pxr::GfMatrix4d().SetLookAt(range.GetMidpoint() + direction * distance, range.GetMidpoint(), up).GetInverse());
  return camera;
}

// Copies the color image to the CPU and converts it to 8-bit RGB, top row first.
bool _ReadImage(
    pxr::Hgi& hgi, const pxr::HgiTextureHandle& texture, std::vector<unsigned char>& rgb, int& width, int& height)
{
  if (!texture) {
    std::printf("FAIL: the renderer returned no color image\n");
    return false;
  }
  const pxr::HgiTextureDesc& desc = texture->GetDescriptor();
  width = desc.dimensions[0];
  height = desc.dimensions[1];
  size_t texelSize = 0;
  if (desc.format == pxr::HgiFormatFloat16Vec4) {
    texelSize = 8;
  }
  else if (desc.format == pxr::HgiFormatFloat32Vec4) {
    texelSize = 16;
  }
  else if (desc.format == pxr::HgiFormatUNorm8Vec4) {
    texelSize = 4;
  }
  else {
    std::printf("FAIL: unexpected color format %d\n", static_cast<int>(desc.format));
    return false;
  }

  const size_t pixelCount = static_cast<size_t>(width) * static_cast<size_t>(height);
  std::vector<unsigned char> raw(pixelCount * texelSize);
  pxr::HgiTextureGpuToCpuOp op{};
  op.gpuSourceTexture = texture;
  op.cpuDestinationBuffer = raw.data();
  op.destinationBufferByteSize = raw.size();
  pxr::HgiBlitCmdsUniquePtr blit = hgi.CreateBlitCmds();
  blit->CopyTextureGpuToCpu(op);
  hgi.SubmitCmds(blit.get(), pxr::HgiSubmitWaitTypeWaitUntilCompleted);

  rgb.resize(pixelCount * 3);
  for (int y = 0; y < height; ++y) {
    for (int x = 0; x < width; ++x) {
      // Hydra images start at the bottom row.
      const size_t source = (static_cast<size_t>(height - 1 - y) * width + x) * texelSize;
      const size_t target = (static_cast<size_t>(y) * width + x) * 3;
      for (int channel = 0; channel < 3; ++channel) {
        float value = 0.0f;
        if (texelSize == 8) {
          pxr::GfHalf half;
          std::memcpy(&half, &raw[source + channel * 2], 2);
          value = half;
        }
        else if (texelSize == 16) {
          std::memcpy(&value, &raw[source + channel * 4], 4);
        }
        else {
          value = raw[source + channel] / 255.0f;
        }
        // Written so that NaN becomes 0.
        value = value > 0.0f ? std::min(value, 1.0f) : 0.0f;
        rgb[target + channel] = static_cast<unsigned char>(value * 255.0f + 0.5f);
      }
    }
  }
  return true;
}

int _Usage()
{
  std::printf(
      "headless_render [options]\n"
      "  --renderer <id>     HdWolfiPlugin (default) or HdStormRendererPlugin\n"
      "  --plugins <dir>     folder with USD plugins; may be repeated\n"
      "  --scene <file>      USD file; default is a built-in cube\n"
      "  --size <w> <h>      default 1920 1080\n"
      "  --seconds <n>       stop refining after this time, default 10\n"
      "  --output <file>     image to write, default headless.ppm\n");
  return 2;
}

}  // namespace

int main(int argc, char** argv)
{
  std::setvbuf(stdout, nullptr, _IOLBF, 0);
  std::string renderer = "HdWolfiPlugin";
  std::string scene;
  std::string output = "headless.ppm";
  std::vector<std::string> pluginDirs;
  int width = 1920;
  int height = 1080;
  double maxSeconds = 10.0;
  for (int i = 1; i < argc; ++i) {
    const std::string option = argv[i];
    const int remaining = argc - i - 1;
    if (option == "--renderer" && remaining >= 1) {
      renderer = argv[++i];
    }
    else if (option == "--plugins" && remaining >= 1) {
      pluginDirs.emplace_back(argv[++i]);
    }
    else if (option == "--scene" && remaining >= 1) {
      scene = argv[++i];
    }
    else if (option == "--output" && remaining >= 1) {
      output = argv[++i];
    }
    else if (option == "--seconds" && remaining >= 1) {
      maxSeconds = std::atof(argv[++i]);
    }
    else if (option == "--size" && remaining >= 2) {
      width = std::atoi(argv[++i]);
      height = std::atoi(argv[++i]);
    }
    else {
      return _Usage();
    }
  }
  if (width <= 0 || height <= 0) {
    return _Usage();
  }

  // Before the first Hydra call: USD looks for renderer plugins only once.
  if (!pluginDirs.empty()) {
    pxr::PlugRegistry::GetInstance().RegisterPlugins(pluginDirs);
  }

  const char* display = std::getenv("DISPLAY");
  std::printf("DISPLAY: %s\n", display != nullptr && *display != '\0' ? display : "(not set)");

  pxr::HgiVulkan hgi;
  pxr::HgiVulkanDevice* device = hgi.GetPrimaryDevice();
  if (device == nullptr || device->GetVulkanPhysicalDevice() == VK_NULL_HANDLE || !hgi.IsBackendSupported()) {
    std::printf("FAIL: HgiVulkan found no usable Vulkan 1.3 device\n");
    return 1;
  }
  const VkPhysicalDeviceProperties& properties = device->GetDeviceCapabilities().vkDeviceProperties2.properties;
  std::printf("GPU: %s (Vulkan %u.%u.%u)\n",
              properties.deviceName,
              VK_API_VERSION_MAJOR(properties.apiVersion),
              VK_API_VERSION_MINOR(properties.apiVersion),
              VK_API_VERSION_PATCH(properties.apiVersion));
  if (properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU) {
    std::printf("FAIL: this is a software device, the GPU is not visible\n");
    return 1;
  }

  const Clock::time_point loadStart = Clock::now();
  pxr::UsdStageRefPtr stage = scene.empty() ? _MakeTestStage() : pxr::UsdStage::Open(scene);
  if (!stage) {
    std::printf("FAIL: cannot open %s\n", scene.c_str());
    return 1;
  }
  std::printf(
      "Scene: %s, opened in %.2f s\n", scene.empty() ? "built-in cube" : scene.c_str(), _SecondsSince(loadStart));

  bool ok = false;
  {
    wolfi::hydra::WolfiHydraEngine engine{pxr::TfToken(renderer), &hgi};
    if (engine.GetCurrentRendererId() != pxr::TfToken(renderer)) {
      std::printf("FAIL: renderer %s is not available; found:\n", renderer.c_str());
      for (const pxr::TfToken& id : wolfi::hydra::WolfiHydraEngine::GetRendererPlugins()) {
        std::printf("  %s\n", id.GetText());
      }
      return 1;
    }
    std::printf("Renderer: %s\n", renderer.c_str());

    const pxr::GfVec2i size(width, height);
    const pxr::GfFrustum frustum = _FrameScene(stage, static_cast<double>(width) / height).GetFrustum();
    engine.SetEnablePresentation(false);
    engine.SetRendererAov(pxr::HdAovTokens->color);
    engine.SetRenderBufferSize(size);
    engine.SetFraming(pxr::CameraUtilFraming(pxr::GfRect2i(pxr::GfVec2i(0, 0), size)));
    engine.SetCameraState(frustum.ComputeViewMatrix(), frustum.ComputeProjectionMatrix());
    // A light at the camera, like the editor's, so that scenes without lights are visible too.
    const double distance = frustum.GetNearFar().GetMax() * 0.5;
    wolfi::hydra::WolfiHydraCameraLight light;
    light.transform = frustum.ComputeViewMatrix().GetInverse();
    light.radius = static_cast<float>(distance * 0.1);
    light.intensity = static_cast<float>(distance * distance);
    light.coneAngle = 90.0f;
    engine.SetCameraLight(light, true);

    wolfi::hydra::WolfiHydraRenderParams params;
    params.clearColor = pxr::GfVec4f(0.05f, 0.05f, 0.08f, 1.0f);
    params.colorCorrectionMode = pxr::HdxColorCorrectionTokens->sRGB;
    params.frame = pxr::UsdTimeCode::EarliestTime();

    const Clock::time_point renderStart = Clock::now();
    double firstFrameSeconds = 0.0;
    int frames = 0;
    do {
      hgi.StartFrame();
      engine.Render(stage->GetPseudoRoot(), params);
      hgi.EndFrame();
      if (frames++ == 0) {
        firstFrameSeconds = _SecondsSince(renderStart);
      }
    } while (!engine.IsConverged() && _SecondsSince(renderStart) < maxSeconds);
    std::printf("Rendered %d frames at %dx%d in %.2f s (first: %.2f s, converged: %s)\n",
                frames,
                width,
                height,
                _SecondsSince(renderStart),
                firstFrameSeconds,
                engine.IsConverged() ? "yes" : "no");

    std::vector<unsigned char> rgb;
    int imageWidth = 0;
    int imageHeight = 0;
    if (!_ReadImage(hgi, engine.GetAovTexture(pxr::HdAovTokens->color), rgb, imageWidth, imageHeight)) {
      return 1;
    }
    const auto [low, high] = std::minmax_element(rgb.begin(), rgb.end());
    if (*high - *low < 16) {
      std::printf("FAIL: the image is a single flat color\n");
    }
    else {
      ok = true;
    }
    std::FILE* file = std::fopen(output.c_str(), "wb");
    if (file == nullptr) {
      std::printf("FAIL: cannot write %s\n", output.c_str());
      return 1;
    }
    std::fprintf(file, "P6\n%d %d\n255\n", imageWidth, imageHeight);
    const bool written = std::fwrite(rgb.data(), 1, rgb.size(), file) == rgb.size();
    if (std::fclose(file) != 0 || !written) {
      std::printf("FAIL: cannot write %s\n", output.c_str());
      return 1;
    }
    std::printf("Image: %s\n", output.c_str());
  }
  std::printf("%s\n", ok ? "PASS" : "FAIL");
  return ok ? 0 : 1;
}
