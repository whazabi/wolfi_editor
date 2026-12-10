#pragma once

#include "pxr/base/gf/matrix4d.h"
#include "pxr/pxr.h"

PXR_NAMESPACE_USING_DIRECTIVE

namespace wolfi::hydra {

/// Engine-local disk spot light attached to the viewing camera. It is injected
/// into this engine's Hydra scene only and never authored on the USD stage.
struct WolfiHydraCameraLight {
  GfMatrix4d transform{1.0};
  float radius = 0.05f;
  float intensity = 1.0f;
  float coneAngle = 45.0f;
  float coneSoftness = 0.25f;

  bool operator==(const WolfiHydraCameraLight&) const = default;
};

}  // namespace wolfi::hydra
