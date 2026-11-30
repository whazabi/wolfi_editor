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

void GraphPanel::Draw()
{
  Panel::Draw();
  _UpdateGraphContentRect();
  _RebuildGraphIfNeeded();

  _selectedNodeId = GetExternalSelectionId();
  _UpdateHover();

  render::graph::GraphDrawList drawList{_rectCommands, _textCommands, std::max(GetContentScale(), 1.0f)};
  _renderer.Draw(drawList, _graphModel, _interaction, render::graph::GraphRenderState{_selectedNodeId, _hoveredNodeId});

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

void GraphPanel::OnMouseButton(int button, int action, int mods)
{
  if (HandleHeaderMouseButton(button, action, mods)) {
    return;
  }

  _UpdateGraphContentRect();
  _RebuildGraphIfNeeded();

  if ((button == GLFW_MOUSE_BUTTON_MIDDLE || button == GLFW_MOUSE_BUTTON_RIGHT) && action == GLFW_PRESS &&
      _LocalPointInContent(_lastLocalPoint)) {
    _panning = true;
    _lastPanPoint = _lastLocalPoint;
    return;
  }

  if ((button == GLFW_MOUSE_BUTTON_MIDDLE || button == GLFW_MOUSE_BUTTON_RIGHT) && action == GLFW_RELEASE) {
    _panning = false;
    return;
  }

  if (button != GLFW_MOUSE_BUTTON_LEFT || action != GLFW_PRESS || !_LocalPointInContent(_lastLocalPoint)) {
    return;
  }

  const std::optional<std::string> hitNode = _interaction.HitTestNode(_graphModel, _lastLocalPoint);
  _selectedNodeId = hitNode.value_or(std::string());
  OnGraphSelectionChanged(_selectedNodeId);
  _UpdateHover();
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
}

void GraphPanel::FrameSelectionOrGraph()
{
  _UpdateGraphContentRect();
  _RebuildGraphIfNeeded();

  const render::graph::GraphNode* selectedNode = _graphModel.FindNode(GetExternalSelectionId());
  if (selectedNode != nullptr) {
    _interaction.FrameRect(render::graph::GraphRect{
                               selectedNode->position.x,
                               selectedNode->position.y,
                               selectedNode->size.width,
                               selectedNode->size.height,
                           },
                           kFramePadding);
    return;
  }

  _interaction.FrameModel(_graphModel, kFramePadding);
}

render::graph::GraphPoint GraphPanel::_LocalPointFromScreen(double x, double y) const
{
  const float scale = std::max(GetContentScale(), 1.0f);
  return render::graph::GraphPoint{(static_cast<float>(x) - static_cast<float>(_bounds.offset.x)) / scale,
                                   (static_cast<float>(y) - static_cast<float>(_bounds.offset.y)) / scale};
}

void GraphPanel::_UpdateGraphContentRect()
{
  const float y = _header.size + kContentTopPadding;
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
