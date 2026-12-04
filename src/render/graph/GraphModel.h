#pragma once

#include "render/DrawCommands.h"

#include <optional>
#include <string>
#include <vector>

namespace wolfi::render::graph {

// Node geometry shared by drawing, hit testing and edge routing (graph units).
inline constexpr float kNodeHeaderHeight = 30.0f;
inline constexpr float kPortRowTopInset = 4.0f;
inline constexpr float kPortRowHeight = 22.0f;

struct GraphPoint {
  float x = 0.0f;
  float y = 0.0f;
};

struct GraphSize {
  float width = 0.0f;
  float height = 0.0f;
};

struct GraphRect {
  float x = 0.0f;
  float y = 0.0f;
  float width = 0.0f;
  float height = 0.0f;
};

enum class GraphPortDirection { Input, Output };

// Side of a node a socket sits on.
enum class GraphPortSide { Left, Right };

// How much of a node is shown (UsdUINodeGraphNodeAPI expansionState: open, minimized, closed).
enum class GraphNodeExpansion {
  Open,       // all ports
  Minimized,  // only ports with a link
  Closed,     // header only
};

struct GraphPort {
  std::string id;
  std::string label;
  std::string kind;
  std::string typeText;
  std::string valueText;
  GraphPortDirection direction = GraphPortDirection::Input;
  // False for ports that are only declared (e.g. by the shader definition) and do not exist in the
  // scene yet; they are drawn dimmed and created on first connection.
  bool authored = true;
  // Socket on both sides: the left one receives, the right one provides. Used by the boundary of a nested
  // node graph, whose ports are wired from outside on one side and to its contents on the other.
  bool passThrough = false;

  // The side a link uses: a pass-through port depends on whether the link provides from it or into it;
  // otherwise inputs sit on the left and outputs on the right.
  [[nodiscard]] GraphPortSide SideFor(bool providing) const
  {
    if (passThrough) {
      return providing ? GraphPortSide::Right : GraphPortSide::Left;
    }
    return direction == GraphPortDirection::Output ? GraphPortSide::Right : GraphPortSide::Left;
  }
};

struct GraphNode {
  std::string id;
  std::string label;
  std::string subtitle;
  GraphPoint position;
  GraphSize size{180.0f, 72.0f};
  Color color{0.20f, 0.25f, 0.34f, 1.0f};
  std::vector<GraphPort> ports;
  int stackingOrder = 0;
  bool hasAuthoredPosition = false;
  GraphNodeExpansion expansion = GraphNodeExpansion::Open;
  // Ports removed by ApplyNodeExpansion().
  size_t hiddenPortCount = 0;

  [[nodiscard]] std::optional<size_t> FindPortIndex(const std::string& portId) const;
};

// Identifies one port of one node.
struct GraphPortRef {
  std::string nodeId;
  std::string portId;

  [[nodiscard]] bool operator==(const GraphPortRef&) const = default;
};

class GraphModel;

// Clickable button at the right end of the node header that cycles the expansion state.
[[nodiscard]] GraphRect GetExpansionToggleRect(const GraphNode& node);
[[nodiscard]] GraphNodeExpansion NextExpansion(GraphNodeExpansion expansion);

// Removes the ports each node's expansion state hides. Call after all edges were added.
void ApplyNodeExpansion(GraphModel& model);

// Rect of the port's row, or nullopt if the row does not fit into the node and is not drawn.
[[nodiscard]] std::optional<GraphRect> GetPortRowRect(const GraphNode& node, size_t portIndex);
// Centre of the port marker on the given side of the node.
[[nodiscard]] GraphPoint GetPortAnchor(const GraphNode& node, size_t portIndex, GraphPortSide side);

struct GraphEdge {
  std::string id;
  std::string sourceNodeId;
  std::string sourcePortId;
  std::string targetNodeId;
  std::string targetPortId;
  Color color{0.34f, 0.42f, 0.56f, 1.0f};
};

class GraphModel {
 public:
  void Clear();

  [[nodiscard]] bool Empty() const;
  [[nodiscard]] GraphNode* FindNode(const std::string& id);
  [[nodiscard]] const GraphNode* FindNode(const std::string& id) const;
  [[nodiscard]] std::optional<GraphRect> GetBounds() const;

  std::vector<GraphNode> nodes;
  std::vector<GraphEdge> edges;
};

}  // namespace wolfi::render::graph
