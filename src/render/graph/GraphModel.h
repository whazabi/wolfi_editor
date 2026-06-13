#pragma once

#include "render/DrawCommands.h"

#include <optional>
#include <string>
#include <vector>

namespace wolfi::render::graph {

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

struct GraphPort {
  std::string id;
  std::string label;
  std::string kind;
  std::string typeText;
  std::string valueText;
  GraphPortDirection direction = GraphPortDirection::Input;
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
};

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
