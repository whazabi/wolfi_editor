#pragma once

#include "render/graph/GraphModel.h"

namespace wolfi::render::graph {

class GraphLayout {
 public:
  static void ApplyTreeLayout(GraphModel& model);
  static void ApplyLayeredLayout(GraphModel& model);
};

}  // namespace wolfi::render::graph
