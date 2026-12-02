#include "ui/panels/GraphPanel.h"

#include <GLFW/glfw3.h>

#include <algorithm>
#include <utility>

namespace wolfi::ui {
namespace {

constexpr float kContentTopPadding = 4.0f;
constexpr float kFramePadding = 64.0f;
constexpr float kWheelZoomIn = 1.12f;
constexpr float kWheelZoomOut = 1.0f / kWheelZoomIn;
constexpr render::Color kEmptyTextColor{0.48f, 0.54f, 0.64f, 1.0f};

}  // namespace

GraphPanel::GraphPanel()
{
  _header.label = "Graph";
}

void GraphPanel::SetStage(pxr::UsdStageRefPtr stage)
{
  if (_stage == stage) {
    return;
  }

  Panel::SetStage(std::move(stage));
  MarkGraphDirty();
}

void GraphPanel::OnStageContentsChanged()
{
  MarkGraphDirty();
}

// ---------------------------------------------------------------------------
// Search
// ---------------------------------------------------------------------------

void GraphPanel::CollectSearchCandidates(std::vector<functions::SearchCandidate>& out)
{
  _RebuildGraphIfNeeded();
  out.reserve(out.size() + _graphModel.nodes.size());
  for (const render::graph::GraphNode& node : _graphModel.nodes) {
    out.push_back(functions::SearchCandidate{node.id, node.label});
  }
}

void GraphPanel::RevealSearchMatch(const std::string& id)
{
  _UpdateGraphContentRect();
  _RebuildGraphIfNeeded();
  (void)_FrameNode(id);
}

void GraphPanel::Draw()
{
  Panel::Draw();
  _UpdateGraphContentRect();
  _RebuildGraphIfNeeded();

  _selectedNodeId = GetExternalSelectionId();
  _UpdateHover();

  render::graph::GraphRenderState renderState{_selectedNodeId, _hoveredNodeId};
  if (IsSearchOpen()) {
    renderState.searchMatchIds = &GetSearch().MatchIds();
    if (const std::string* active = GetSearch().ActiveId(); active != nullptr) {
      renderState.activeSearchMatchId = *active;
    }
  }

  render::graph::GraphDrawList drawList{_rectCommands, _textCommands, std::max(GetContentScale(), 1.0f)};
  _renderer.Draw(drawList, _graphModel, _interaction, renderState);

  if (_graphModel.Empty()) {
    DrawText(GetEmptyGraphMessage(),
             14.0f,
             _interaction.GetViewport().contentRect.y + 12.0f,
             13.0f,
             kEmptyTextColor);
  }

  DrawHeader();
}

void GraphPanel::OnCursorPos(double x, double y)
{
  Panel::OnCursorPos(x, y);

  const render::graph::GraphPoint localPoint = _LocalPointFromScreen(x, y);
  if (_panning) {
    _interaction.Pan(localPoint.x - _lastPanPoint.x, localPoint.y - _lastPanPoint.y);
    _lastPanPoint = localPoint;
  }

  _lastLocalPoint = localPoint;
  _UpdateGraphContentRect();
  _UpdateHover();
}

bool GraphPanel::OnMouseButton(int button, int action, int mods)
{
  if (HandleHeaderMouseButton(button, action, mods)) {
    return true;
  }

  _UpdateGraphContentRect();
  _RebuildGraphIfNeeded();

  // Right-click is reserved for the context menu, so only the middle button pans.
  if (button == GLFW_MOUSE_BUTTON_MIDDLE && action == GLFW_PRESS && _LocalPointInContent(_lastLocalPoint)) {
    _panning = true;
    _lastPanPoint = _lastLocalPoint;
    return true;
  }

  if (button == GLFW_MOUSE_BUTTON_MIDDLE && action == GLFW_RELEASE) {
    const bool wasPanning = _panning;
    _panning = false;
    return wasPanning;
  }

  if (button != GLFW_MOUSE_BUTTON_LEFT || action != GLFW_PRESS || !_LocalPointInContent(_lastLocalPoint)) {
    return false;
  }

  const std::optional<std::string> hitNode = _interaction.HitTestNode(_graphModel, _lastLocalPoint);
  _selectedNodeId = hitNode.value_or(std::string());
  OnGraphSelectionChanged(_selectedNodeId);
  _UpdateHover();
  return true;
}

void GraphPanel::OnScroll(double yoffset)
{
  _UpdateGraphContentRect();
  if (!_LocalPointInContent(_lastLocalPoint)) {
    return;
  }

  const float factor = yoffset > 0.0 ? kWheelZoomIn : kWheelZoomOut;
  _interaction.ZoomAt(factor, _lastLocalPoint);
  _UpdateHover();
}

void GraphPanel::OnKey(int key, int action, int)
{
  if (key == GLFW_KEY_F && (action == GLFW_PRESS || action == GLFW_REPEAT)) {
    FrameSelectionOrGraph();
  }
}

std::string GraphPanel::GetExternalSelectionId() const
{
  return _selectedNodeId;
}

void GraphPanel::OnGraphSelectionChanged(const std::string& nodeId)
{
  _selectedNodeId = nodeId;
}

const char* GraphPanel::GetEmptyGraphMessage() const
{
  return "Empty graph";
}

void GraphPanel::MarkGraphDirty()
{
  _graphDirty = true;
  _hoveredNodeId.clear();
  InvalidateSearchResults();
}

void GraphPanel::FrameSelectionOrGraph()
{
  _UpdateGraphContentRect();
  _RebuildGraphIfNeeded();

  if (_FrameNode(GetExternalSelectionId())) {
    return;
  }

  _interaction.FrameModel(_graphModel, kFramePadding);
}

bool GraphPanel::_FrameNode(const std::string& nodeId)
{
  const render::graph::GraphNode* node = _graphModel.FindNode(nodeId);
  if (node == nullptr) {
    return false;
  }

  _interaction.FrameRect(
      render::graph::GraphRect{
          node->position.x,
          node->position.y,
          node->size.width,
          node->size.height,
      },
      kFramePadding);
  return true;
}

render::graph::GraphPoint GraphPanel::_LocalPointFromScreen(double x, double y) const
{
  const float scale = std::max(GetContentScale(), 1.0f);
  return render::graph::GraphPoint{(static_cast<float>(x) - static_cast<float>(_bounds.offset.x)) / scale,
                                   (static_cast<float>(y) - static_cast<float>(_bounds.offset.y)) / scale};
}

void GraphPanel::_UpdateGraphContentRect()
{
  const float y = GetContentTop() + kContentTopPadding;
  _interaction.SetContentRect(render::graph::GraphRect{
      0.0f,
      y,
      std::max(0.0f, GetContentWidth()),
      std::max(0.0f, GetContentHeight() - y),
  });
}

void GraphPanel::_RebuildGraphIfNeeded()
{
  if (!_graphDirty) {
    return;
  }

  _graphModel.Clear();
  BuildGraphModel(_graphModel);
  _graphDirty = false;
}

void GraphPanel::_UpdateHover()
{
  if (!_LocalPointInContent(_lastLocalPoint)) {
    _hoveredNodeId.clear();
    return;
  }

  const std::optional<std::string> hitNode = _interaction.HitTestNode(_graphModel, _lastLocalPoint);
  _hoveredNodeId = hitNode.value_or(std::string());
}

bool GraphPanel::_LocalPointInContent(const render::graph::GraphPoint& point) const
{
  const render::graph::GraphRect content = _interaction.GetViewport().contentRect;
  return point.x >= content.x && point.x <= content.x + content.width && point.y >= content.y &&
         point.y <= content.y + content.height;
}

}  // namespace wolfi::ui
