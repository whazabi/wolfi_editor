#pragma once

#include "render/hydra/cameraLight.h"
#include "render/hydra/rendererSettings.h"

#include <pxr/base/gf/matrix4d.h>
#include <pxr/base/gf/vec4f.h>
#include <pxr/base/tf/token.h>
#include <pxr/base/vt/value.h>
#include <pxr/usd/sdf/path.h>
#include <pxr/usd/usd/stage.h>
#include <pxr/usd/usd/timeCode.h>

#include <vulkan/vulkan.h>

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace wolfi::render {

class VulkanDevice;

// What a viewport wants to see: everything besides the stage that influences its image.
struct ViewportViewState {
  uint32_t width = 1;
  uint32_t height = 1;
  pxr::GfMatrix4d viewMatrix{1.0};
  pxr::GfMatrix4d projectionMatrix{1.0};
  pxr::UsdTimeCode time = pxr::UsdTimeCode::Default();
  // Linear color, before display encoding.
  pxr::GfVec4f clearColor{0.0f, 0.0f, 0.0f, 1.0f};
  // Length of the vertical guide axis in world units.
  double guideSize = 0.0;
  // Highlighted prims.
  pxr::SdfPathVector selectedPaths;
  // Light attached to the camera, for stages without lights of their own.
  std::optional<hydra::WolfiHydraCameraLight> cameraLight;
};

// An image to show in the viewport. The views can be sampled until the end of the current device frame.
struct ViewportFrame {
  // Display-encoded (sRGB) color in Hydra's bottom-up row order; null when there is no image to show.
  VkImageView color = VK_NULL_HANDLE;
  // Hydra window depth; null when the backend provides none.
  VkImageView depth = VK_NULL_HANDLE;
  // The camera the image was rendered with. A backend may return an image older than the requested state.
  pxr::GfMatrix4d viewMatrix{1.0};
  pxr::GfMatrix4d projectionMatrix{1.0};
};

struct ViewportPickRequest {
  // Frustum around the picked point or rectangle.
  pxr::GfMatrix4d viewMatrix{1.0};
  pxr::GfMatrix4d projectionMatrix{1.0};
  // True for every prim in the frustum, including hidden ones; false for the nearest prim only.
  bool allPrims = false;
};

// Paths of the picked prims; empty when nothing was hit.
using ViewportPickCallback = std::function<void(const pxr::SdfPathVector&)>;

// Renders a stage for one viewport. Viewport handles input, camera, tools and overlays and leaves producing
// the image to a backend. Used from the main thread only.
class ViewportBackend {
 public:
  virtual ~ViewportBackend() = default;

  // Id under which the backend is registered (see ViewportBackendRegistry) and its settings are stored.
  [[nodiscard]] virtual pxr::TfToken GetId() const = 0;

  // Sets the stage to render. Returns false when the backend cannot switch to it; it must then be replaced
  // by a new one. Picks that are still pending are dropped without calling their callbacks.
  [[nodiscard]] virtual bool SetStage(const pxr::UsdStageRefPtr& stage) = 0;

  // Returns the image to show for `state`. Called once per device frame, outside of rendering.
  [[nodiscard]] virtual ViewportFrame Render(VulkanDevice& device, const ViewportViewState& state) = 0;

  // Finds the prims in a frustum. `callback` runs either before Pick returns or during a later Render, in the
  // order of the requests. It never runs after the backend was destroyed.
  virtual void Pick(const ViewportPickRequest& request, ViewportPickCallback callback) = 0;

  // Render settings offered by the renderer.
  [[nodiscard]] virtual hydra::WolfiHydraRendererSettingsList GetSettings() const = 0;
  [[nodiscard]] virtual pxr::VtValue GetSetting(const pxr::TfToken& key) const = 0;
  virtual void SetSetting(const pxr::TfToken& key, const pxr::VtValue& value) = 0;

  // Message shown over the viewport, e.g. while there is no connection to a renderer; usually empty.
  [[nodiscard]] virtual std::string GetStatusText() const
  {
    return {};
  }
  // Additional label / value lines for the FPS overlay.
  [[nodiscard]] virtual std::vector<std::pair<std::string, std::string>> GetStatistics() const
  {
    return {};
  }
};

}  // namespace wolfi::render
