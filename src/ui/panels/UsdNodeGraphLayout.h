#pragma once

#include "render/graph/GraphModel.h"

#include <pxr/usd/usd/prim.h>

namespace wolfi::ui {

// Node size parameters of one graph. Authored UsdUI positions and sizes are stored in units of defaultSize.
struct UsdNodeGraphSizes {
  render::graph::GraphSize defaultSize;
  render::graph::GraphSize minimumSize;
};

// Applies the position, size, display color and stacking order authored through UsdUINodeGraphNodeAPI on prim.
// Values that are not authored leave node unchanged. Does nothing if prim lacks the API.
void ApplyUsdNodeGraphLayout(render::graph::GraphNode& node, const pxr::UsdPrim& prim, const UsdNodeGraphSizes& sizes);

}  // namespace wolfi::ui
