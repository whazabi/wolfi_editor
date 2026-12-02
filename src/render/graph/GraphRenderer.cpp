#include "render/graph/GraphRenderer.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace wolfi::render::graph {
namespace {

constexpr Color kContentBackground{0.10f, 0.12f, 0.16f, 1.0f};
constexpr Color kGridMajor{0.17f, 0.20f, 0.26f, 1.0f};
constexpr Color kGridMinor{0.13f, 0.15f, 0.20f, 1.0f};
constexpr Color kNodeBorder{0.31f, 0.38f, 0.50f, 1.0f};
constexpr Color kNodeHoverBorder{0.63f, 0.73f, 0.88f, 1.0f};
constexpr Color kNodeSelectedBorder{0.78f, 0.86f, 1.0f, 1.0f};
constexpr Color kNodeSearchMatchBorder{0.45f, 0.70f, 0.40f, 1.0f};
constexpr Color kNodeSearchActiveBorder{0.62f, 0.92f, 0.50f, 1.0f};
constexpr Color kNodeHeader{0.15f, 0.18f, 0.24f, 1.0f};
constexpr Color kNodeText{0.94f, 0.96f, 0.98f, 1.0f};
constexpr Color kNodeSubtext{0.60f, 0.67f, 0.78f, 1.0f};
constexpr Color kPortText{0.82f, 0.86f, 0.92f, 1.0f};
constexpr Color kPortMetaText{0.48f, 0.56f, 0.68f, 1.0f};
constexpr Color kInputPortColor{0.37f, 0.60f, 0.88f, 1.0f};
constexpr Color kOutputPortColor{0.90f, 0.62f, 0.34f, 1.0f};
constexpr Color kPortRowColor{0.17f, 0.20f, 0.27f, 1.0f};
constexpr float kBorderWidth = 2.0f;
constexpr float kHeaderHeight = 30.0f;
constexpr float kPortRowHeight = 22.0f;

bool Intersects(const GraphRect& a, const GraphRect& b)
{
  return a.x <= b.x + b.width && a.x + a.width >= b.x && a.y <= b.y + b.height && a.y + a.height >= b.y;
}

std::string FitText(std::string text, float maxWidth, float pixelSize)
{
  const float estimatedCharWidth = pixelSize * 0.52f;
  if (estimatedCharWidth <= 0.0f || static_cast<float>(text.size()) * estimatedCharWidth <= maxWidth) {
    return text;
  }

  const size_t maxChars = static_cast<size_t>(std::max(1.0f, maxWidth / estimatedCharWidth));
  if (maxChars <= 3) {
    return text.substr(0, maxChars);
  }
  text.resize(maxChars - 3);
  text += "...";
  return text;
}

void DrawLineRect(GraphDrawList& drawList, float x0, float y0, float x1, float y1, float thickness, const Color& color)
{
  if (std::abs(x1 - x0) >= std::abs(y1 - y0)) {
    const float x = std::min(x0, x1);
    drawList.Rect(x, y0 - thickness * 0.5f, std::max(thickness, std::abs(x1 - x0)), thickness, color);
  }
  else {
    const float y = std::min(y0, y1);
    drawList.Rect(x0 - thickness * 0.5f, y, thickness, std::max(thickness, std::abs(y1 - y0)), color);
  }
}

}  // namespace

void GraphDrawList::Rect(float x, float y, float width, float height, const Color& color)
{
  rects.push_back(RectCommand{x * contentScale, y * contentScale, width * contentScale, height * contentScale, color});
}

void GraphDrawList::Text(const std::string& text, float x, float y, float pixelSize, const Color& color)
{
  texts.push_back(TextCommand{text, x * contentScale, y * contentScale, pixelSize * contentScale, color});
}

void GraphRenderer::Draw(GraphDrawList& drawList,
                         const GraphModel& model,
                         const GraphInteraction& interaction,
                         const GraphRenderState& state) const
{
  const GraphRect content = interaction.GetViewport().contentRect;
  drawList.Rect(content.x, content.y, content.width, content.height, kContentBackground);
  _DrawGrid(drawList, interaction);

  for (const GraphEdge& edge : model.edges) {
    _DrawEdge(drawList, model, interaction, edge);
  }

  std::vector<const GraphNode*> nodes;
  nodes.reserve(model.nodes.size());
  for (const GraphNode& node : model.nodes) {
    nodes.push_back(&node);
  }
  std::stable_sort(nodes.begin(), nodes.end(), [](const GraphNode* lhs, const GraphNode* rhs) {
    return lhs->stackingOrder < rhs->stackingOrder;
  });

  for (const GraphNode* node : nodes) {
    _DrawNode(drawList, interaction, *node, state);
  }
}

void GraphRenderer::_DrawGrid(GraphDrawList& drawList, const GraphInteraction& interaction) const
{
  const GraphViewport& viewport = interaction.GetViewport();
  const GraphRect content = viewport.contentRect;
  constexpr float kGridStep = 48.0f;
  const float step = kGridStep * viewport.zoom;
  if (step < 8.0f) {
    return;
  }

  const float originX = content.x + std::fmod(viewport.panX, step);
  const float originY = content.y + std::fmod(viewport.panY, step);

  for (float x = originX; x < content.x + content.width; x += step) {
    const bool major = static_cast<int>(std::round((x - content.x - viewport.panX) / step)) % 4 == 0;
    drawList.Rect(x, content.y, 1.0f, content.height, major ? kGridMajor : kGridMinor);
  }
  for (float y = originY; y < content.y + content.height; y += step) {
    const bool major = static_cast<int>(std::round((y - content.y - viewport.panY) / step)) % 4 == 0;
    drawList.Rect(content.x, y, content.width, 1.0f, major ? kGridMajor : kGridMinor);
  }
}

void GraphRenderer::_DrawEdge(GraphDrawList& drawList,
                              const GraphModel& model,
                              const GraphInteraction& interaction,
                              const GraphEdge& edge) const
{
  const GraphNode* source = model.FindNode(edge.sourceNodeId);
  const GraphNode* target = model.FindNode(edge.targetNodeId);
  if (source == nullptr || target == nullptr) {
    return;
  }

  const GraphPoint sourcePoint = _EndpointForEdge(*source, edge.sourcePortId, true, interaction);
  const GraphPoint targetPoint = _EndpointForEdge(*target, edge.targetPortId, false, interaction);
  const float midX = (sourcePoint.x + targetPoint.x) * 0.5f;
  const float thickness = std::max(1.0f, 2.0f * interaction.GetViewport().zoom);

  DrawLineRect(drawList, sourcePoint.x, sourcePoint.y, midX, sourcePoint.y, thickness, edge.color);
  DrawLineRect(drawList, midX, sourcePoint.y, midX, targetPoint.y, thickness, edge.color);
  DrawLineRect(drawList, midX, targetPoint.y, targetPoint.x, targetPoint.y, thickness, edge.color);
}

void GraphRenderer::_DrawNode(GraphDrawList& drawList,
                              const GraphInteraction& interaction,
                              const GraphNode& node,
                              const GraphRenderState& state) const
{
  const GraphPoint local = interaction.GraphToLocal(node.position);
  const float zoom = interaction.GetViewport().zoom;
  const float width = node.size.width * zoom;
  const float height = node.size.height * zoom;
  const GraphRect localRect{local.x, local.y, width, height};
  if (!Intersects(localRect, interaction.GetViewport().contentRect)) {
    return;
  }

  const bool selected = node.id == state.selectedNodeId;
  const bool hovered = node.id == state.hoveredNodeId;
  const bool activeSearchMatch = !state.activeSearchMatchId.empty() && node.id == state.activeSearchMatchId;
  const bool searchMatch = activeSearchMatch ||
                           (state.searchMatchIds != nullptr && state.searchMatchIds->count(node.id) > 0);
  Color borderColor = selected ? kNodeSelectedBorder : (hovered ? kNodeHoverBorder : kNodeBorder);
  if (activeSearchMatch) {
    borderColor = kNodeSearchActiveBorder;
  }
  else if (searchMatch && !selected) {
    borderColor = kNodeSearchMatchBorder;
  }
  // Search matches get a thicker border so they stand out at any zoom level.
  const float border = std::max(searchMatch ? 2.0f : 1.0f, (searchMatch ? 2.0f : 1.0f) * kBorderWidth * zoom);
  const float headerHeight = std::min(height, kHeaderHeight * zoom);

  drawList.Rect(local.x, local.y, width, height, node.color);
  drawList.Rect(local.x, local.y, width, headerHeight, kNodeHeader);
  drawList.Rect(local.x, local.y, width, border, borderColor);
  drawList.Rect(local.x, local.y + height - border, width, border, borderColor);
  drawList.Rect(local.x, local.y, border, height, borderColor);
  drawList.Rect(local.x + width - border, local.y, border, height, borderColor);

  if (zoom < 0.38f) {
    return;
  }

  const float pad = 10.0f * zoom;
  const float titleSize = std::max(9.0f, 14.0f * zoom);
  const float subtitleSize = std::max(8.0f, 12.0f * zoom);
  const float textWidth = std::max(8.0f, width - pad * 2.0f);
  drawList.Text(FitText(node.label, textWidth, titleSize), local.x + pad, local.y + 5.0f * zoom, titleSize, kNodeText);
  if (!node.subtitle.empty() && node.ports.empty() && height > 48.0f * zoom) {
    drawList.Text(
        FitText(node.subtitle, textWidth, subtitleSize), local.x + pad, local.y + 34.0f * zoom, subtitleSize, kNodeSubtext);
  }

  float rowY = local.y + headerHeight + 4.0f * zoom;
  const float rowHeight = kPortRowHeight * zoom;
  const float portSize = std::max(4.0f, 7.0f * zoom);
  const float labelSize = std::max(7.0f, 11.0f * zoom);
  const float metaSize = std::max(7.0f, 10.0f * zoom);

  for (const GraphPort& port : node.ports) {
    if (rowY + rowHeight > local.y + height) {
      break;
    }

    drawList.Rect(local.x + border, rowY, width - border * 2.0f, rowHeight, kPortRowColor);

    const bool input = port.direction == GraphPortDirection::Input;
    const float markerX = input ? local.x - portSize * 0.5f : local.x + width - portSize * 0.5f;
    const float markerY = rowY + (rowHeight - portSize) * 0.5f;
    drawList.Rect(markerX, markerY, portSize, portSize, input ? kInputPortColor : kOutputPortColor);

    const std::string leftText = port.kind.empty() ? port.label : port.kind + " " + port.label;
    const std::string metaText = port.valueText.empty() ? port.typeText : port.valueText;
    const float availableLabelWidth = std::max(20.0f, width * 0.58f - pad);
    const float availableMetaWidth = std::max(20.0f, width * 0.34f - pad);
    drawList.Text(FitText(leftText, availableLabelWidth, labelSize), local.x + pad, rowY + 5.0f * zoom, labelSize, kPortText);
    if (!metaText.empty()) {
      drawList.Text(FitText(metaText, availableMetaWidth, metaSize),
                    local.x + width * 0.62f,
                    rowY + 5.5f * zoom,
                    metaSize,
                    kPortMetaText);
    }

    rowY += rowHeight;
  }
}

GraphPoint GraphRenderer::_EndpointForEdge(const GraphNode& node,
                                           const std::string& portId,
                                           bool outputSide,
                                           const GraphInteraction& interaction) const
{
  float graphY = node.position.y + node.size.height * 0.5f;
  if (!portId.empty()) {
    for (size_t index = 0; index < node.ports.size(); ++index) {
      if (node.ports[index].id == portId) {
        graphY = node.position.y + kHeaderHeight + 4.0f + static_cast<float>(index) * kPortRowHeight + kPortRowHeight * 0.5f;
        break;
      }
    }
  }

  const float graphX = outputSide ? node.position.x + node.size.width : node.position.x;
  return interaction.GraphToLocal(GraphPoint{graphX, graphY});
}

}  // namespace wolfi::render::graph
