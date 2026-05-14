#pragma once

#include "render/hydra/api.h"

#include "pxr/base/tf/token.h"
#include "pxr/base/vt/value.h"
#include "pxr/pxr.h"

#include <string>
#include <vector>

PXR_NAMESPACE_USING_DIRECTIVE

namespace wolfi::hydra {

/// \class WolfiHydraRendererSetting
///
/// Describes a single renderer setting exposed by an HdRenderDelegate,
/// together with a UI type hint for presentation.
///
struct WolfiHydraRendererSetting {
  enum Type {
    TYPE_FLAG = 0,
    TYPE_INT = 1,
    TYPE_FLOAT = 2,
    TYPE_STRING = 3,
  };

  /// Human-readable display name.
  std::string name;
  /// Key used with GetRendererSetting() / SetRendererSetting().
  TfToken key;
  /// Default value; its held C++ type determines the Type above.
  VtValue defValue;
  /// Suggested widget type inferred from defValue.
  Type type = TYPE_FLAG;
};

using WolfiHydraRendererSettingsList = std::vector<WolfiHydraRendererSetting>;

}  // namespace wolfi::hydra
