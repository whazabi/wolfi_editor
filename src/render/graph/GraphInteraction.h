#pragma once

#include "render/graph/GraphModel.h"

#include <optional>
#include <string>

namespace wolfi::render::graph {

struct GraphViewport {
  GraphRect contentRect;
  float panX = 40.0f;
  float panY = 40.0f;
  float zoom = 1.0f;
};

class GraphInteraction {
 public:
  void SetContentRect(const GraphRect& rect);
  [[nodiscard]] const GraphViewport& GetViewport() const;

  [[nodiscard]] GraphPoint LocalToGraph(const GraphPoint& point) const;
  [[nodiscard]] GraphPoint GraphToLocal(const GraphPoint& point) const;

  void Pan(float deltaX, float deltaY);
  void ZoomAt(float factor, const GraphPoint& localPoint);
  void FrameRect(const GraphRect& rect, float padding);
  void FrameModel(const GraphModel& model, float padding);

  [[nodiscard]] std::optional<std::string> HitTestNode(const GraphModel& model, const GraphPoint& localPoint) const;
  // Port whose marker is under localPoint. With includeRow, the whole port row counts as well
  // (a forgiving target for dropping a link).
  [[nodiscard]] std::optional<GraphPortRef> HitTestPort(const GraphModel& model,
                                                        const GraphPoint& localPoint,
                                                        bool includeRow) const;

 private:
  GraphViewport _viewport;
};

}  // namespace wolfi::render::graph
