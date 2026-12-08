#include "ui/panels/UsdNodeGraphLayout.h"

#include <pxr/base/gf/vec2f.h>
#include <pxr/base/gf/vec3f.h>
#include <pxr/usd/usdUI/nodeGraphNodeAPI.h>

#include <algorithm>

namespace wolfi::ui {

void ApplyUsdNodeGraphLayout(render::graph::GraphNode& node, const pxr::UsdPrim& prim, const UsdNodeGraphSizes& sizes)
{
  if (!prim.HasAPI<pxr::UsdUINodeGraphNodeAPI>()) {
    return;
  }

  const pxr::UsdUINodeGraphNodeAPI nodeApi(prim);
  pxr::GfVec2f authoredPosition;
  if (nodeApi.GetPosAttr().Get(&authoredPosition)) {
    node.position = render::graph::GraphPoint{
        authoredPosition[0] * sizes.defaultSize.width,
        authoredPosition[1] * sizes.defaultSize.height,
    };
    node.hasAuthoredPosition = true;
  }

  pxr::GfVec2f authoredSize;
  if (nodeApi.GetSizeAttr().Get(&authoredSize)) {
    node.size = render::graph::GraphSize{
        std::max(sizes.minimumSize.width, authoredSize[0] * sizes.defaultSize.width),
        std::max(sizes.minimumSize.height, authoredSize[1] * sizes.defaultSize.height),
    };
  }

  pxr::GfVec3f authoredColor;
  if (nodeApi.GetDisplayColorAttr().Get(&authoredColor)) {
    node.color = render::Color{
        std::clamp(authoredColor[0], 0.0f, 1.0f),
        std::clamp(authoredColor[1], 0.0f, 1.0f),
        std::clamp(authoredColor[2], 0.0f, 1.0f),
        1.0f,
    };
  }

  int authoredStackingOrder = 0;
  if (nodeApi.GetStackingOrderAttr().Get(&authoredStackingOrder)) {
    node.stackingOrder = authoredStackingOrder;
  }
}

}  // namespace wolfi::ui
