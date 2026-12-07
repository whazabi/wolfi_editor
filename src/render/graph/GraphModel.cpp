#include "render/graph/GraphModel.h"

#include <algorithm>
#include <string>
#include <unordered_set>

namespace wolfi::render::graph {

std::optional<size_t> GraphNode::FindPortIndex(const std::string& portId) const
{
  for (size_t index = 0; index < ports.size(); ++index) {
    if (ports[index].id == portId) {
      return index;
    }
  }
  return std::nullopt;
}

GraphRect GetExpansionToggleRect(const GraphNode& node)
{
  constexpr float kToggleSize = 20.0f;
  const float headerHeight = std::min(node.size.height, kNodeHeaderHeight);
  return GraphRect{node.position.x + node.size.width - kToggleSize - 5.0f,
                   node.position.y + (headerHeight - kToggleSize) * 0.5f,
                   kToggleSize,
                   kToggleSize};
}

GraphNodeExpansion NextExpansion(GraphNodeExpansion expansion)
{
  switch (expansion) {
    case GraphNodeExpansion::Open:
      return GraphNodeExpansion::Minimized;
    case GraphNodeExpansion::Minimized:
      return GraphNodeExpansion::Closed;
    case GraphNodeExpansion::Closed:
      break;
  }
  return GraphNodeExpansion::Open;
}

void ApplyNodeExpansion(GraphModel& model)
{
  std::unordered_set<std::string> linkedPorts;
  for (const GraphEdge& edge : model.edges) {
    linkedPorts.insert(edge.sourceNodeId + '\n' + edge.sourcePortId);
    linkedPorts.insert(edge.targetNodeId + '\n' + edge.targetPortId);
  }

  for (GraphNode& node : model.nodes) {
    if (node.expansion == GraphNodeExpansion::Open) {
      continue;
    }
    const size_t portCount = node.ports.size();
    if (node.expansion == GraphNodeExpansion::Closed) {
      node.ports.clear();
    }
    else {
      std::erase_if(node.ports, [&](const GraphPort& port) {
        return !linkedPorts.contains(node.id + '\n' + port.id);
      });
    }
    node.hiddenPortCount = portCount - node.ports.size();
  }
}

std::optional<GraphRect> GetPortRowRect(const GraphNode& node, size_t portIndex)
{
  const float headerHeight = std::min(node.size.height, kNodeHeaderHeight);
  const float rowY = node.position.y + headerHeight + kPortRowTopInset + static_cast<float>(portIndex) * kPortRowHeight;
  if (portIndex >= node.ports.size() || rowY + kPortRowHeight > node.position.y + node.size.height) {
    return std::nullopt;
  }
  return GraphRect{node.position.x, rowY, node.size.width, kPortRowHeight};
}

GraphPoint GetPortAnchor(const GraphNode& node, size_t portIndex, GraphPortSide side)
{
  const float headerHeight = std::min(node.size.height, kNodeHeaderHeight);
  const float rowY = node.position.y + headerHeight + kPortRowTopInset + static_cast<float>(portIndex) * kPortRowHeight;
  const float x = side == GraphPortSide::Right ? node.position.x + node.size.width : node.position.x;
  return GraphPoint{x, rowY + kPortRowHeight * 0.5f};
}

void GraphModel::Clear()
{
  nodes.clear();
  edges.clear();
}

bool GraphModel::Empty() const
{
  return nodes.empty();
}

GraphNode* GraphModel::FindNode(const std::string& id)
{
  const auto it = std::find_if(nodes.begin(), nodes.end(), [&id](const GraphNode& node) { return node.id == id; });
  return it != nodes.end() ? &(*it) : nullptr;
}

const GraphNode* GraphModel::FindNode(const std::string& id) const
{
  const auto it = std::find_if(nodes.begin(), nodes.end(), [&id](const GraphNode& node) { return node.id == id; });
  return it != nodes.end() ? &(*it) : nullptr;
}

std::optional<GraphRect> GraphModel::GetBounds() const
{
  if (nodes.empty()) {
    return std::nullopt;
  }

  float minX = nodes.front().position.x;
  float minY = nodes.front().position.y;
  float maxX = nodes.front().position.x + nodes.front().size.width;
  float maxY = nodes.front().position.y + nodes.front().size.height;

  for (const GraphNode& node : nodes) {
    minX = std::min(minX, node.position.x);
    minY = std::min(minY, node.position.y);
    maxX = std::max(maxX, node.position.x + node.size.width);
    maxY = std::max(maxY, node.position.y + node.size.height);
  }

  return GraphRect{minX, minY, maxX - minX, maxY - minY};
}

}  // namespace wolfi::render::graph
