#pragma once

#include "render/DrawCommands.h"
#include "render/graph/GraphInteraction.h"
#include "render/graph/GraphModel.h"

#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace wolfi::render::graph {

struct GraphDrawList {
  std::vector<RectCommand>& rects;
  std::vector<TextCommand>& texts;
  float contentScale = 1.0f;

  void Rect(float x, float y, float width, float height, const Color& color);
  // Straight line of the given thickness at any angle (a rotated rect, slightly extended past both ends
  // so consecutive segments join without gaps).
  void Line(const GraphPoint& from, const GraphPoint& to, float thickness, const Color& color);
  void Text(const std::string& text, float x, float y, float pixelSize, const Color& color);
};

// A link being dragged from a port; points are panel-local.
struct GraphLinkPreview {
  GraphPoint start;
  GraphPoint end;
  // Whether the port under the cursor accepts the link (only meaningful with hasTarget).
  bool hasTarget = false;
  bool targetValid = false;
};

struct GraphRenderState {
  std::string selectedNodeId;
  std::string hoveredNodeId;
  // Optional search highlighting; not owned.
  const std::unordered_set<std::string>* searchMatchIds = nullptr;
  std::string activeSearchMatchId;
  std::optional<GraphLinkPreview> linkPreview;
  // Draw the expansion toggle in node headers (only where the panel lets nodes collapse).
  bool showExpansionToggles = false;
};

class GraphRenderer {
 public:
  void Draw(GraphDrawList& drawList,
            const GraphModel& model,
            const GraphInteraction& interaction,
            const GraphRenderState& state) const;

 private:
  // Panel-local end points of an edge and the side each one leaves its node on (-1 left, +1 right).
  struct EdgeEnds {
    GraphPoint start;
    float startDirection = 1.0f;
    GraphPoint end;
    float endDirection = -1.0f;
  };

  void _DrawGrid(GraphDrawList& drawList, const GraphInteraction& interaction) const;
  [[nodiscard]] std::optional<EdgeEnds> _ComputeEdgeEnds(const GraphModel& model,
                                                         const GraphInteraction& interaction,
                                                         const GraphEdge& edge) const;
  // Edges between ports are curves that leave and enter each socket from its open side; edges without
  // ports (the stage hierarchy) stay cheap orthogonal lines.
  void _DrawEdge(GraphDrawList& drawList,
                 const GraphInteraction& interaction,
                 const GraphEdge& edge,
                 const EdgeEnds& ends,
                 float thickness,
                 const Color& color) const;
  void _DrawLinkPreview(GraphDrawList& drawList,
                        const GraphInteraction& interaction,
                        const GraphLinkPreview& preview) const;
  // connectedPorts: "nodeId\nportId" -> color of a link attached to that port. focusedPorts: the same for
  // the links of the hovered or selected node; their rows are tinted so both ends are easy to find.
  void _DrawNode(GraphDrawList& drawList,
                 const GraphInteraction& interaction,
                 const GraphNode& node,
                 const GraphRenderState& state,
                 const std::unordered_map<std::string, Color>& connectedPorts,
                 const std::unordered_map<std::string, Color>& focusedPorts) const;
};

}  // namespace wolfi::render::graph
