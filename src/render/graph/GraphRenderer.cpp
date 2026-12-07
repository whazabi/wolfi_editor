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
constexpr Color kDeclaredPortText{0.54f, 0.60f, 0.70f, 1.0f};
constexpr Color kDeclaredPortMetaText{0.38f, 0.44f, 0.54f, 1.0f};
constexpr Color kDeclaredInputPortColor{0.25f, 0.36f, 0.50f, 1.0f};
constexpr Color kDeclaredOutputPortColor{0.50f, 0.38f, 0.26f, 1.0f};
constexpr Color kDeclaredPortRowColor{0.14f, 0.16f, 0.21f, 1.0f};
constexpr Color kToggleColor{0.22f, 0.26f, 0.34f, 1.0f};
constexpr Color kPortRowColor{0.17f, 0.20f, 0.27f, 1.0f};
constexpr Color kLinkPreviewColor{0.78f, 0.84f, 0.94f, 1.0f};
constexpr Color kLinkValidColor{0.50f, 0.86f, 0.52f, 1.0f};
constexpr Color kLinkInvalidColor{0.92f, 0.42f, 0.38f, 1.0f};
constexpr Color kConnectedPortOutline{0.94f, 0.96f, 0.98f, 1.0f};
constexpr float kBorderWidth = 2.0f;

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

std::string PortKey(const std::string& nodeId, const std::string& portId)
{
  return nodeId + '\n' + portId;
}

// Key of one socket: a pass-through port has two, and each is marked connected separately.
std::string SocketKey(const std::string& nodeId, const std::string& portId, GraphPortSide side)
{
  return PortKey(nodeId, portId) + (side == GraphPortSide::Left ? "\nL" : "\nR");
}

// Side of the socket an edge end uses; ends without a visible port use the node's side.
GraphPortSide EdgeEndSide(const GraphModel& model, const std::string& nodeId, const std::string& portId, bool providing)
{
  if (const GraphNode* node = model.FindNode(nodeId); node != nullptr && !portId.empty()) {
    if (const std::optional<size_t> index = node->FindPortIndex(portId); index.has_value()) {
      return node->ports[*index].SideFor(providing);
    }
  }
  return providing ? GraphPortSide::Right : GraphPortSide::Left;
}

Color Brighten(const Color& color, float amount)
{
  return Color{color.r + (1.0f - color.r) * amount,
               color.g + (1.0f - color.g) * amount,
               color.b + (1.0f - color.b) * amount,
               color.a};
}

GraphPoint Bezier(const GraphPoint& p0, const GraphPoint& p1, const GraphPoint& p2, const GraphPoint& p3, float t)
{
  const float u = 1.0f - t;
  const float a = u * u * u;
  const float b = 3.0f * u * u * t;
  const float c = 3.0f * u * t * t;
  const float d = t * t * t;
  return GraphPoint{a * p0.x + b * p1.x + c * p2.x + d * p3.x, a * p0.y + b * p1.y + c * p2.y + d * p3.y};
}

float Distance(const GraphPoint& a, const GraphPoint& b)
{
  return std::hypot(b.x - a.x, b.y - a.y);
}

// Cubic curve from `start` to `end` with horizontal tangents pointing out of each socket's side, so a link
// always visibly leaves and enters the socket it belongs to, even when it has to loop back.
void DrawSocketCurve(GraphDrawList& drawList,
                     const GraphPoint& start,
                     float startDirection,
                     const GraphPoint& end,
                     float endDirection,
                     float zoom,
                     float thickness,
                     const Color& color)
{
  const float dx = std::abs(end.x - start.x);
  const float dy = std::abs(end.y - start.y);
  const float reach = std::max({40.0f * zoom, dx * 0.5f, std::min(dy * 0.5f, 120.0f * zoom)});
  const GraphPoint control0{start.x + startDirection * reach, start.y};
  const GraphPoint control1{end.x + endDirection * reach, end.y};

  const float approximateLength = Distance(start, control0) + Distance(control0, control1) + Distance(control1, end);
  const int segments = std::clamp(static_cast<int>(approximateLength / 10.0f), 6, 64);
  GraphPoint previous = start;
  for (int index = 1; index <= segments; ++index) {
    const GraphPoint point = Bezier(start, control0, control1, end, static_cast<float>(index) / static_cast<float>(segments));
    drawList.Line(previous, point, thickness, color);
    previous = point;
  }
}

}  // namespace

void GraphDrawList::Line(const GraphPoint& from, const GraphPoint& to, float thickness, const Color& color)
{
  const float dx = to.x - from.x;
  const float dy = to.y - from.y;
  const float length = std::hypot(dx, dy);
  if (length < 1e-4f) {
    return;
  }

  const float ux = dx / length;
  const float uy = dy / length;
  const float extension = thickness * 0.5f;
  // Origin is the rect corner: step back along the line by the extension and sideways by half the thickness.
  const float originX = from.x - ux * extension + uy * thickness * 0.5f;
  const float originY = from.y - uy * extension - ux * thickness * 0.5f;
  rects.push_back(RectCommand{originX * contentScale,
                              originY * contentScale,
                              (length + extension * 2.0f) * contentScale,
                              thickness * contentScale,
                              color,
                              ux,
                              uy});
}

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

  const float zoom = interaction.GetViewport().zoom;
  const float thickness = std::max(1.5f, 2.2f * zoom);

  // End points are needed by all edge passes and by the socket markers, so compute them once.
  std::vector<std::pair<const GraphEdge*, EdgeEnds>> edges;
  edges.reserve(model.edges.size());
  std::unordered_map<std::string, Color> connectedPorts;
  for (const GraphEdge& edge : model.edges) {
    const std::optional<EdgeEnds> ends = _ComputeEdgeEnds(model, interaction, edge);
    if (!ends.has_value()) {
      continue;
    }
    edges.emplace_back(&edge, *ends);
    if (!edge.sourcePortId.empty()) {
      const GraphPortSide side = EdgeEndSide(model, edge.sourceNodeId, edge.sourcePortId, true);
      connectedPorts.try_emplace(SocketKey(edge.sourceNodeId, edge.sourcePortId, side), edge.color);
    }
    if (!edge.targetPortId.empty()) {
      const GraphPortSide side = EdgeEndSide(model, edge.targetNodeId, edge.targetPortId, false);
      connectedPorts.try_emplace(SocketKey(edge.targetNodeId, edge.targetPortId, side), edge.color);
    }
  }

  // Links of the hovered or selected node are drawn last, on top of everything.
  auto isFocused = [&state](const GraphEdge& edge) {
    auto touches = [&edge](const std::string& nodeId) {
      return !nodeId.empty() && (edge.sourceNodeId == nodeId || edge.targetNodeId == nodeId);
    };
    return touches(state.selectedNodeId) || touches(state.hoveredNodeId);
  };

  std::unordered_map<std::string, Color> focusedPorts;
  for (const auto& [edge, ends] : edges) {
    if (isFocused(*edge)) {
      focusedPorts.try_emplace(PortKey(edge->sourceNodeId, edge->sourcePortId), edge->color);
      focusedPorts.try_emplace(PortKey(edge->targetNodeId, edge->targetPortId), edge->color);
    }
  }

  for (const auto& [edge, ends] : edges) {
    if (!isFocused(*edge)) {
      _DrawEdge(drawList, interaction, *edge, ends, thickness, edge->color);
    }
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
    _DrawNode(drawList, interaction, *node, state, connectedPorts, focusedPorts);
  }

  for (const auto& [edge, ends] : edges) {
    if (!isFocused(*edge)) {
      continue;
    }
    const Color bright = Brighten(edge->color, 0.35f);
    _DrawEdge(drawList, interaction, *edge, ends, thickness * 1.7f, bright);
    // End caps mark exactly which sockets the highlighted link is attached to.
    const float cap = thickness * 3.2f;
    drawList.Rect(ends.start.x - cap * 0.5f, ends.start.y - cap * 0.5f, cap, cap, bright);
    drawList.Rect(ends.end.x - cap * 0.5f, ends.end.y - cap * 0.5f, cap, cap, bright);
  }

  if (state.linkPreview.has_value()) {
    _DrawLinkPreview(drawList, interaction, *state.linkPreview);
  }
}

void GraphRenderer::_DrawLinkPreview(GraphDrawList& drawList,
                                     const GraphInteraction& interaction,
                                     const GraphLinkPreview& preview) const
{
  const Color color = !preview.hasTarget ? kLinkPreviewColor : (preview.targetValid ? kLinkValidColor : kLinkInvalidColor);
  const float zoom = interaction.GetViewport().zoom;
  const float thickness = std::max(1.5f, 2.0f * zoom);
  // The preview starts at the output side (see GraphPanel), so it leaves to the right and enters from the left.
  DrawSocketCurve(drawList, preview.start, 1.0f, preview.end, -1.0f, zoom, thickness, color);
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

std::optional<GraphRenderer::EdgeEnds> GraphRenderer::_ComputeEdgeEnds(const GraphModel& model,
                                                                       const GraphInteraction& interaction,
                                                                       const GraphEdge& edge) const
{
  const GraphNode* source = model.FindNode(edge.sourceNodeId);
  const GraphNode* target = model.FindNode(edge.targetNodeId);
  if (source == nullptr || target == nullptr) {
    return std::nullopt;
  }

  // A socket faces outward from its side of the node (see GraphPort::SideFor). Without a visible port (no
  // port, or hidden by a collapsed node) the edge uses the middle of the node's side.
  auto endPoint = [&interaction](const GraphNode& node, const std::string& portId, bool sourceSide, float& direction) {
    if (!portId.empty()) {
      if (const std::optional<size_t> index = node.FindPortIndex(portId); index.has_value()) {
        const GraphPortSide side = node.ports[*index].SideFor(sourceSide);
        direction = side == GraphPortSide::Right ? 1.0f : -1.0f;
        return interaction.GraphToLocal(GetPortAnchor(node, *index, side));
      }
    }
    direction = sourceSide ? 1.0f : -1.0f;
    const float x = sourceSide ? node.position.x + node.size.width : node.position.x;
    return interaction.GraphToLocal(GraphPoint{x, node.position.y + node.size.height * 0.5f});
  };

  EdgeEnds ends;
  ends.start = endPoint(*source, edge.sourcePortId, true, ends.startDirection);
  ends.end = endPoint(*target, edge.targetPortId, false, ends.endDirection);
  return ends;
}

void GraphRenderer::_DrawEdge(GraphDrawList& drawList,
                              const GraphInteraction& interaction,
                              const GraphEdge& edge,
                              const EdgeEnds& ends,
                              float thickness,
                              const Color& color) const
{
  const float zoom = interaction.GetViewport().zoom;
  const GraphRect content = interaction.GetViewport().contentRect;

  // Skip edges whose curve (inside the hull of its control points) cannot reach the view.
  const float reach = std::max(160.0f * zoom, std::abs(ends.end.x - ends.start.x));
  const float minX = std::min(ends.start.x, ends.end.x) - reach;
  const float maxX = std::max(ends.start.x, ends.end.x) + reach;
  const float minY = std::min(ends.start.y, ends.end.y) - thickness;
  const float maxY = std::max(ends.start.y, ends.end.y) + thickness;
  if (!Intersects(GraphRect{minX, minY, maxX - minX, maxY - minY}, content)) {
    return;
  }

  if (edge.sourcePortId.empty() && edge.targetPortId.empty()) {
    const float midX = (ends.start.x + ends.end.x) * 0.5f;
    DrawLineRect(drawList, ends.start.x, ends.start.y, midX, ends.start.y, thickness, color);
    DrawLineRect(drawList, midX, ends.start.y, midX, ends.end.y, thickness, color);
    DrawLineRect(drawList, midX, ends.end.y, ends.end.x, ends.end.y, thickness, color);
    return;
  }

  DrawSocketCurve(drawList, ends.start, ends.startDirection, ends.end, ends.endDirection, zoom, thickness, color);
}

void GraphRenderer::_DrawNode(GraphDrawList& drawList,
                              const GraphInteraction& interaction,
                              const GraphNode& node,
                              const GraphRenderState& state,
                              const std::unordered_map<std::string, Color>& connectedPorts,
                              const std::unordered_map<std::string, Color>& focusedPorts) const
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
  const float headerHeight = std::min(height, kNodeHeaderHeight * zoom);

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
  float textWidth = std::max(8.0f, width - pad * 2.0f);
  float titleRight = local.x + width - pad;

  if (state.showExpansionToggles) {
    // Glyph shows the current state: '-' open, '=' minimized, '+' closed. A click cycles to the next one.
    const GraphRect toggle = GetExpansionToggleRect(node);
    const GraphPoint toggleLocal = interaction.GraphToLocal(GraphPoint{toggle.x, toggle.y});
    const float toggleSize = toggle.width * zoom;
    drawList.Rect(toggleLocal.x, toggleLocal.y, toggleSize, toggleSize, kToggleColor);
    const char* glyph = node.expansion == GraphNodeExpansion::Open      ? "-" :
                        node.expansion == GraphNodeExpansion::Minimized ? "=" :
                                                                          "+";
    drawList.Text(glyph, toggleLocal.x + toggleSize * 0.32f, toggleLocal.y + toggleSize * 0.12f, titleSize, kNodeText);
    titleRight = toggleLocal.x - 4.0f * zoom;
  }

  if (node.hiddenPortCount > 0) {
    const std::string hiddenText = "(" + std::to_string(node.hiddenPortCount) + ")";
    const float hiddenWidth = static_cast<float>(hiddenText.size()) * subtitleSize * 0.52f;
    titleRight -= hiddenWidth;
    drawList.Text(hiddenText, titleRight, local.y + 7.0f * zoom, subtitleSize, kNodeSubtext);
    titleRight -= 4.0f * zoom;
  }

  textWidth = std::max(8.0f, titleRight - local.x - pad);
  drawList.Text(FitText(node.label, textWidth, titleSize), local.x + pad, local.y + 5.0f * zoom, titleSize, kNodeText);
  textWidth = std::max(8.0f, width - pad * 2.0f);
  if (!node.subtitle.empty() && node.ports.empty() && height > 48.0f * zoom) {
    drawList.Text(
        FitText(node.subtitle, textWidth, subtitleSize), local.x + pad, local.y + 34.0f * zoom, subtitleSize, kNodeSubtext);
  }

  float rowY = local.y + headerHeight + kPortRowTopInset * zoom;
  const float rowHeight = kPortRowHeight * zoom;
  const float portSize = std::max(4.0f, 7.0f * zoom);
  const float labelSize = std::max(7.0f, 11.0f * zoom);
  const float metaSize = std::max(7.0f, 10.0f * zoom);

  for (const GraphPort& port : node.ports) {
    if (rowY + rowHeight > local.y + height) {
      break;
    }

    drawList.Rect(local.x + border, rowY, width - border * 2.0f, rowHeight, port.authored ? kPortRowColor : kDeclaredPortRowColor);
    if (const auto focused = focusedPorts.find(PortKey(node.id, port.id)); focused != focusedPorts.end()) {
      Color tint = focused->second;
      tint.a = 0.30f;
      drawList.Rect(local.x + border, rowY, width - border * 2.0f, rowHeight, tint);
    }

    const bool input = port.direction == GraphPortDirection::Input;
    const Color plainColor = port.authored ? (input ? kInputPortColor : kOutputPortColor) :
                                             (input ? kDeclaredInputPortColor : kDeclaredOutputPortColor);
    auto drawSocket = [&](GraphPortSide side) {
      const float centerX = side == GraphPortSide::Left ? local.x : local.x + width;
      const float centerY = rowY + rowHeight * 0.5f;
      const auto connected = connectedPorts.find(SocketKey(node.id, port.id, side));
      if (connected == connectedPorts.end()) {
        drawList.Rect(centerX - portSize * 0.5f, centerY - portSize * 0.5f, portSize, portSize, plainColor);
        return;
      }
      // Connected sockets are larger, outlined and take their link's color, so every attachment point
      // can be matched to its link.
      const float outline = portSize * 1.9f;
      const float inner = portSize * 1.3f;
      drawList.Rect(centerX - outline * 0.5f, centerY - outline * 0.5f, outline, outline, kConnectedPortOutline);
      drawList.Rect(centerX - inner * 0.5f, centerY - inner * 0.5f, inner, inner, connected->second);
    };
    if (port.passThrough) {
      drawSocket(GraphPortSide::Left);
      drawSocket(GraphPortSide::Right);
    }
    else {
      drawSocket(port.SideFor(!input));
    }

    const std::string leftText = port.kind.empty() ? port.label : port.kind + " " + port.label;
    const std::string metaText = port.valueText.empty() ? port.typeText : port.valueText;
    const float availableLabelWidth = std::max(20.0f, width * 0.58f - pad);
    const float availableMetaWidth = std::max(20.0f, width * 0.34f - pad);
    drawList.Text(FitText(leftText, availableLabelWidth, labelSize),
                  local.x + pad,
                  rowY + 5.0f * zoom,
                  labelSize,
                  port.authored ? kPortText : kDeclaredPortText);
    if (!metaText.empty()) {
      drawList.Text(FitText(metaText, availableMetaWidth, metaSize),
                    local.x + width * 0.62f,
                    rowY + 5.5f * zoom,
                    metaSize,
                    port.authored ? kPortMetaText : kDeclaredPortMetaText);
    }

    rowY += rowHeight;
  }
}

}  // namespace wolfi::render::graph
