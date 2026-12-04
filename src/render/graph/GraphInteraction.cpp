#include "render/graph/GraphInteraction.h"

#include <algorithm>

namespace wolfi::render::graph {
namespace {

constexpr float kMinZoom = 0.20f;
constexpr float kMaxZoom = 3.50f;
// Half width of the clickable area around a port marker, in local (screen) units.
constexpr float kPortMarkerHitRadius = 9.0f;

bool Contains(const GraphRect& rect, const GraphPoint& point)
{
  return point.x >= rect.x && point.x <= rect.x + rect.width && point.y >= rect.y && point.y <= rect.y + rect.height;
}

}  // namespace

void GraphInteraction::SetContentRect(const GraphRect& rect)
{
  _viewport.contentRect = rect;
}

const GraphViewport& GraphInteraction::GetViewport() const
{
  return _viewport;
}

GraphPoint GraphInteraction::LocalToGraph(const GraphPoint& point) const
{
  return GraphPoint{(point.x - _viewport.contentRect.x - _viewport.panX) / _viewport.zoom,
                    (point.y - _viewport.contentRect.y - _viewport.panY) / _viewport.zoom};
}

GraphPoint GraphInteraction::GraphToLocal(const GraphPoint& point) const
{
  return GraphPoint{_viewport.contentRect.x + _viewport.panX + point.x * _viewport.zoom,
                    _viewport.contentRect.y + _viewport.panY + point.y * _viewport.zoom};
}

void GraphInteraction::Pan(float deltaX, float deltaY)
{
  _viewport.panX += deltaX;
  _viewport.panY += deltaY;
}

void GraphInteraction::ZoomAt(float factor, const GraphPoint& localPoint)
{
  const float previousZoom = _viewport.zoom;
  const float nextZoom = std::clamp(previousZoom * factor, kMinZoom, kMaxZoom);
  if (nextZoom == previousZoom) {
    return;
  }

  const GraphPoint graphBefore = LocalToGraph(localPoint);
  _viewport.zoom = nextZoom;
  _viewport.panX = localPoint.x - _viewport.contentRect.x - graphBefore.x * _viewport.zoom;
  _viewport.panY = localPoint.y - _viewport.contentRect.y - graphBefore.y * _viewport.zoom;
}

void GraphInteraction::FrameRect(const GraphRect& rect, float padding)
{
  if (rect.width <= 0.0f || rect.height <= 0.0f || _viewport.contentRect.width <= 0.0f ||
      _viewport.contentRect.height <= 0.0f) {
    return;
  }

  const float availableWidth = std::max(1.0f, _viewport.contentRect.width - padding * 2.0f);
  const float availableHeight = std::max(1.0f, _viewport.contentRect.height - padding * 2.0f);
  _viewport.zoom = std::clamp(std::min(availableWidth / rect.width, availableHeight / rect.height), kMinZoom, kMaxZoom);

  const float graphCenterX = rect.x + rect.width * 0.5f;
  const float graphCenterY = rect.y + rect.height * 0.5f;
  _viewport.panX = _viewport.contentRect.width * 0.5f - graphCenterX * _viewport.zoom;
  _viewport.panY = _viewport.contentRect.height * 0.5f - graphCenterY * _viewport.zoom;
}

void GraphInteraction::FrameModel(const GraphModel& model, float padding)
{
  const std::optional<GraphRect> bounds = model.GetBounds();
  if (bounds.has_value()) {
    FrameRect(*bounds, padding);
  }
}

std::optional<std::string> GraphInteraction::HitTestNode(const GraphModel& model, const GraphPoint& localPoint) const
{
  if (!Contains(_viewport.contentRect, localPoint)) {
    return std::nullopt;
  }

  const GraphPoint graphPoint = LocalToGraph(localPoint);
  const GraphNode* hitNode = nullptr;
  for (const GraphNode& node : model.nodes) {
    const GraphRect nodeRect{node.position.x, node.position.y, node.size.width, node.size.height};
    if (!Contains(nodeRect, graphPoint)) {
      continue;
    }
    if (hitNode == nullptr || node.stackingOrder >= hitNode->stackingOrder) {
      hitNode = &node;
    }
  }

  if (hitNode == nullptr) {
    return std::nullopt;
  }
  return hitNode->id;
}

std::optional<GraphPortRef> GraphInteraction::HitTestPort(const GraphModel& model,
                                                          const GraphPoint& localPoint,
                                                          bool includeRow) const
{
  if (!Contains(_viewport.contentRect, localPoint)) {
    return std::nullopt;
  }

  const GraphPoint graphPoint = LocalToGraph(localPoint);
  const float markerRadius = kPortMarkerHitRadius / _viewport.zoom;
  const GraphNode* hitNode = nullptr;
  const GraphPort* hitPort = nullptr;
  for (const GraphNode& node : model.nodes) {
    if (hitNode != nullptr && node.stackingOrder < hitNode->stackingOrder) {
      continue;
    }
    for (size_t index = 0; index < node.ports.size(); ++index) {
      const std::optional<GraphRect> row = GetPortRowRect(node, index);
      if (!row.has_value()) {
        break;
      }
      auto onMarker = [&](GraphPortSide side) {
        const GraphPoint anchor = GetPortAnchor(node, index, side);
        return Contains(GraphRect{anchor.x - markerRadius, row->y, markerRadius * 2.0f, row->height}, graphPoint);
      };
      const GraphPort& port = node.ports[index];
      const bool hitMarker = port.passThrough ? onMarker(GraphPortSide::Left) || onMarker(GraphPortSide::Right) :
                                                onMarker(port.SideFor(port.direction == GraphPortDirection::Output));
      if (hitMarker || (includeRow && Contains(*row, graphPoint))) {
        hitNode = &node;
        hitPort = &node.ports[index];
        break;
      }
    }
  }

  if (hitNode == nullptr || hitPort == nullptr) {
    return std::nullopt;
  }
  return GraphPortRef{hitNode->id, hitPort->id};
}

}  // namespace wolfi::render::graph
