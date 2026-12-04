#include "render/graph/GraphLayout.h"

#include <algorithm>
#include <functional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace wolfi::render::graph {
namespace {

constexpr float kDefaultNodeWidth = 180.0f;
constexpr float kDefaultNodeHeight = 72.0f;
constexpr float kColumnSpacing = 260.0f;
constexpr float kRowSpacing = 112.0f;
constexpr float kLayerColumnSpacing = 300.0f;
constexpr float kLayerRowSpacing = 150.0f;
constexpr float kHeaderHeight = 44.0f;
constexpr float kPortRowHeight = 22.0f;
constexpr float kNodeBottomPadding = 10.0f;

void EnsureNodeSize(GraphNode& node)
{
  if (node.size.width <= 0.0f) {
    node.size.width = kDefaultNodeWidth;
  }
  // Collapsed nodes take exactly the space of what they still show.
  if (node.expansion == GraphNodeExpansion::Closed) {
    node.size.height = kNodeHeaderHeight;
    return;
  }
  if (node.expansion == GraphNodeExpansion::Minimized) {
    node.size.height = node.ports.empty() ?
                           kNodeHeaderHeight :
                           kNodeHeaderHeight + kPortRowTopInset +
                               static_cast<float>(node.ports.size()) * kPortRowHeight + kPortRowTopInset;
    return;
  }
  const float portHeight = static_cast<float>(node.ports.size()) * kPortRowHeight;
  const float minimumHeight = std::max(kDefaultNodeHeight, kHeaderHeight + portHeight + kNodeBottomPadding);
  node.size.height = std::max(node.size.height, minimumHeight);
}

// Moves nodes without an authored position down their column until they cover neither a node with an
// authored position nor one placed before them. Covered nodes hide their sockets and links.
void ResolveOverlaps(GraphModel& model)
{
  constexpr float kMargin = 16.0f;
  auto overlaps = [](const GraphNode& a, const GraphNode& b) {
    return a.position.x < b.position.x + b.size.width + kMargin && b.position.x < a.position.x + a.size.width + kMargin &&
           a.position.y < b.position.y + b.size.height + kMargin && b.position.y < a.position.y + a.size.height + kMargin;
  };

  std::vector<const GraphNode*> placed;
  for (const GraphNode& node : model.nodes) {
    if (node.hasAuthoredPosition) {
      placed.push_back(&node);
    }
  }

  for (GraphNode& node : model.nodes) {
    if (node.hasAuthoredPosition) {
      continue;
    }
    // Each step moves below one blocker, so the loop ends after at most placed.size() steps.
    for (size_t step = 0; step <= placed.size(); ++step) {
      const auto blocker =
          std::find_if(placed.begin(), placed.end(), [&](const GraphNode* other) { return overlaps(node, *other); });
      if (blocker == placed.end()) {
        break;
      }
      node.position.y = (*blocker)->position.y + (*blocker)->size.height + kMargin;
    }
    placed.push_back(&node);
  }
}

}  // namespace

void GraphLayout::ApplyTreeLayout(GraphModel& model)
{
  std::unordered_map<std::string, size_t> nodeIndexById;
  nodeIndexById.reserve(model.nodes.size());
  for (size_t index = 0; index < model.nodes.size(); ++index) {
    nodeIndexById[model.nodes[index].id] = index;
    EnsureNodeSize(model.nodes[index]);
  }

  std::unordered_map<std::string, std::vector<std::string>> childrenById;
  std::unordered_set<std::string> nodesWithParents;
  for (const GraphEdge& edge : model.edges) {
    if (nodeIndexById.contains(edge.sourceNodeId) && nodeIndexById.contains(edge.targetNodeId)) {
      childrenById[edge.sourceNodeId].push_back(edge.targetNodeId);
      nodesWithParents.insert(edge.targetNodeId);
    }
  }

  std::vector<std::string> roots;
  for (const GraphNode& node : model.nodes) {
    if (!nodesWithParents.contains(node.id)) {
      roots.push_back(node.id);
    }
  }
  if (roots.empty()) {
    for (const GraphNode& node : model.nodes) {
      roots.push_back(node.id);
    }
  }

  std::unordered_set<std::string> visited;
  float nextRow = 0.0f;

  std::function<void(const std::string&, int)> placeNode = [&](const std::string& id, int depth) {
    if (visited.contains(id)) {
      return;
    }
    visited.insert(id);

    const auto nodeIt = nodeIndexById.find(id);
    if (nodeIt == nodeIndexById.end()) {
      return;
    }

    GraphNode& node = model.nodes[nodeIt->second];
    if (!node.hasAuthoredPosition) {
      node.position = GraphPoint{static_cast<float>(depth) * kColumnSpacing, nextRow * kRowSpacing};
    }
    nextRow += 1.0f;

    const auto childIt = childrenById.find(id);
    if (childIt == childrenById.end()) {
      return;
    }
    for (const std::string& childId : childIt->second) {
      placeNode(childId, depth + 1);
    }
  };

  for (const std::string& rootId : roots) {
    placeNode(rootId, 0);
  }

  for (const GraphNode& node : model.nodes) {
    if (!visited.contains(node.id)) {
      placeNode(node.id, 0);
    }
  }
}

void GraphLayout::ApplyLayeredLayout(GraphModel& model)
{
  std::unordered_map<std::string, size_t> nodeIndexById;
  nodeIndexById.reserve(model.nodes.size());
  for (size_t index = 0; index < model.nodes.size(); ++index) {
    nodeIndexById[model.nodes[index].id] = index;
    EnsureNodeSize(model.nodes[index]);
  }

  std::unordered_map<std::string, std::vector<std::string>> upstreamByNodeId;
  for (const GraphEdge& edge : model.edges) {
    if (nodeIndexById.contains(edge.sourceNodeId) && nodeIndexById.contains(edge.targetNodeId)) {
      upstreamByNodeId[edge.targetNodeId].push_back(edge.sourceNodeId);
    }
  }

  std::unordered_map<std::string, int> layerByNodeId;
  std::unordered_set<std::string> visiting;
  std::function<int(const std::string&)> computeLayer = [&](const std::string& id) -> int {
    const auto existingIt = layerByNodeId.find(id);
    if (existingIt != layerByNodeId.end()) {
      return existingIt->second;
    }
    if (visiting.contains(id)) {
      return 0;
    }
    visiting.insert(id);

    int layer = 0;
    const auto upstreamIt = upstreamByNodeId.find(id);
    if (upstreamIt != upstreamByNodeId.end()) {
      for (const std::string& upstreamId : upstreamIt->second) {
        layer = std::max(layer, computeLayer(upstreamId) + 1);
      }
    }

    visiting.erase(id);
    layerByNodeId[id] = layer;
    return layer;
  };

  for (const GraphNode& node : model.nodes) {
    computeLayer(node.id);
  }

  std::unordered_map<int, int> rowByLayer;
  for (GraphNode& node : model.nodes) {
    if (node.hasAuthoredPosition) {
      continue;
    }

    const int layer = layerByNodeId[node.id];
    const int row = rowByLayer[layer]++;
    node.position = GraphPoint{
        // Left to right: sources first, so links leave outputs (right edge) towards inputs (left edge).
        static_cast<float>(layer) * kLayerColumnSpacing,
        static_cast<float>(row) * kLayerRowSpacing,
    };
  }

  ResolveOverlaps(model);
}

}  // namespace wolfi::render::graph
