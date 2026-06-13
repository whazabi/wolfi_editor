#include "render/graph/GraphModel.h"

#include <algorithm>

namespace wolfi::render::graph {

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
