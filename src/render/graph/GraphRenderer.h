#pragma once

#include "render/DrawCommands.h"
#include "render/graph/GraphInteraction.h"
#include "render/graph/GraphModel.h"

#include <string>
#include <vector>

namespace wolfi::render::graph {

struct GraphDrawList {
  std::vector<RectCommand>& rects;
  std::vector<TextCommand>& texts;
  float contentScale = 1.0f;

  void Rect(float x, float y, float width, float height, const Color& color);
  void Text(const std::string& text, float x, float y, float pixelSize, const Color& color);
};

struct GraphRenderState {
  std::string selectedNodeId;
  std::string hoveredNodeId;
};

class GraphRenderer {
 public:
  void Draw(GraphDrawList& drawList,
            const GraphModel& model,
            const GraphInteraction& interaction,
            const GraphRenderState& state) const;

 private:
  void _DrawGrid(GraphDrawList& drawList, const GraphInteraction& interaction) const;
  void _DrawEdge(GraphDrawList& drawList,
                 const GraphModel& model,
                 const GraphInteraction& interaction,
                 const GraphEdge& edge) const;
  void _DrawNode(GraphDrawList& drawList,
                 const GraphInteraction& interaction,
                 const GraphNode& node,
                 const GraphRenderState& state) const;
  [[nodiscard]] GraphPoint _EndpointForEdge(const GraphNode& node,
                                            const std::string& portId,
                                            bool outputSide,
                                            const GraphInteraction& interaction) const;
};

}  // namespace wolfi::render::graph
