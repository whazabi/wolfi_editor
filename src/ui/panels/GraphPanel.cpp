#include "ui/panels/GraphPanel.h"

#include <GLFW/glfw3.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace wolfi::ui {
namespace {

constexpr float kContentTopPadding = 4.0f;
constexpr float kFramePadding = 64.0f;
constexpr float kWheelZoomIn = 1.12f;
constexpr float kWheelZoomOut = 1.0f / kWheelZoomIn;
constexpr render::Color kEmptyTextColor{0.48f, 0.54f, 0.64f, 1.0f};
// Pointer travel (local units) before a press on a node or port becomes a drag.
constexpr float kDragThreshold = 3.0f;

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

  _dragMode = DragMode::None;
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

  // Keep a dragged node under the pointer even if the model was rebuilt during the drag.
  if (_dragMode == DragMode::Node) {
    _UpdateDrag();
  }

  _selectedNodeId = GetExternalSelectionId();
  _UpdateHover();

  render::graph::GraphRenderState renderState{_selectedNodeId, _hoveredNodeId};
  renderState.linkPreview = _CurrentLinkPreview();
  renderState.showExpansionToggles = CanChangeNodeExpansion();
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
  if (_dragMode != DragMode::None) {
    _UpdateDrag();
  }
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

  if (button == GLFW_MOUSE_BUTTON_LEFT && action == GLFW_RELEASE) {
    if (_dragMode == DragMode::None) {
      return false;
    }
    _FinishDrag();
    return true;
  }

  if (button != GLFW_MOUSE_BUTTON_LEFT || action != GLFW_PRESS || !_LocalPointInContent(_lastLocalPoint)) {
    return false;
  }

  _dragStartLocal = _lastLocalPoint;
  _dragMoved = false;

  // A press on a port marker starts a link; anywhere else on a node selects (and drags) the node.
  if (CanEditConnections()) {
    if (const std::optional<render::graph::GraphPortRef> port =
            _interaction.HitTestPort(_graphModel, _lastLocalPoint, false);
        port.has_value())
    {
      _dragMode = DragMode::Link;
      _dragLinkStart = *port;
      _linkPreviewTarget.reset();
      return true;
    }
  }

  const std::optional<std::string> hitNode = _interaction.HitTestNode(_graphModel, _lastLocalPoint);

  // The header toggle cycles the node's expansion state without selecting or dragging it.
  if (hitNode.has_value() && CanChangeNodeExpansion()) {
    if (const render::graph::GraphNode* node = _graphModel.FindNode(*hitNode); node != nullptr) {
      const render::graph::GraphRect toggle = render::graph::GetExpansionToggleRect(*node);
      const render::graph::GraphPoint graphPoint = _interaction.LocalToGraph(_lastLocalPoint);
      if (graphPoint.x >= toggle.x && graphPoint.x <= toggle.x + toggle.width && graphPoint.y >= toggle.y &&
          graphPoint.y <= toggle.y + toggle.height)
      {
        if (SetNodeExpansion(*hitNode, render::graph::NextExpansion(node->expansion))) {
          _OnGraphEdited();
        }
        return true;
      }
    }
  }

  _selectedNodeId = hitNode.value_or(std::string());
  OnGraphSelectionChanged(_selectedNodeId);

  if (hitNode.has_value() && CanMoveNodes()) {
    if (const render::graph::GraphNode* node = _graphModel.FindNode(*hitNode); node != nullptr) {
      _dragMode = DragMode::Node;
      _dragNodeId = *hitNode;
      _dragNodeStart = node->position;
    }
  }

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
  if (key == GLFW_KEY_ESCAPE && action == GLFW_PRESS && _dragMode != DragMode::None) {
    _CancelDrag();
    return;
  }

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

bool GraphPanel::CommitNodeMove(const render::graph::GraphModel&, const std::string&)
{
  return false;
}

bool GraphPanel::CanConnectPorts(const render::graph::GraphPortRef&, const render::graph::GraphPortRef&) const
{
  return false;
}

bool GraphPanel::ConnectPorts(const render::graph::GraphPortRef&, const render::graph::GraphPortRef&)
{
  return false;
}

bool GraphPanel::DisconnectPort(const render::graph::GraphPortRef&)
{
  return false;
}

bool GraphPanel::SetNodeExpansion(const std::string&, render::graph::GraphNodeExpansion)
{
  return false;
}

bool GraphPanel::BuildContextMenu(float localX, float localY, std::vector<ContextMenuItem>& items)
{
  if (localY < GetContentTop()) {
    return false;
  }

  _UpdateGraphContentRect();
  _RebuildGraphIfNeeded();
  if (CanChangeNodeExpansion()) {
    const std::optional<std::string> hitNode =
        _interaction.HitTestNode(_graphModel, render::graph::GraphPoint{localX, localY});
    const render::graph::GraphNode* node = hitNode.has_value() ? _graphModel.FindNode(*hitNode) : nullptr;
    if (node != nullptr) {
      const render::graph::GraphNodeExpansion current = node->expansion;
      auto addItem = [&](const char* label, render::graph::GraphNodeExpansion expansion) {
        items.push_back(ContextMenuItem{
            label,
            [this, nodeId = node->id, expansion] {
              if (SetNodeExpansion(nodeId, expansion)) {
                _OnGraphEdited();
              }
            },
            current != expansion,
        });
      };
      addItem("Expand Node", render::graph::GraphNodeExpansion::Open);
      addItem("Minimize Node (linked ports)", render::graph::GraphNodeExpansion::Minimized);
      addItem("Collapse Node", render::graph::GraphNodeExpansion::Closed);
    }
  }

  Panel::BuildContextMenu(localX, localY, items);
  return !items.empty();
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

void GraphPanel::_UpdateDrag()
{
  const float deltaX = _lastLocalPoint.x - _dragStartLocal.x;
  const float deltaY = _lastLocalPoint.y - _dragStartLocal.y;
  if (!_dragMoved && std::hypot(deltaX, deltaY) < kDragThreshold) {
    return;
  }
  _dragMoved = true;

  if (_dragMode != DragMode::Node) {
    return;
  }

  render::graph::GraphNode* node = _graphModel.FindNode(_dragNodeId);
  if (node == nullptr) {
    return;
  }
  const float zoom = _interaction.GetViewport().zoom;
  node->position = render::graph::GraphPoint{_dragNodeStart.x + deltaX / zoom, _dragNodeStart.y + deltaY / zoom};
}

void GraphPanel::_FinishDrag()
{
  const DragMode mode = std::exchange(_dragMode, DragMode::None);
  if (!_dragMoved) {
    return;
  }

  if (mode == DragMode::Node) {
    if (_graphModel.FindNode(_dragNodeId) != nullptr && CommitNodeMove(_graphModel, _dragNodeId)) {
      _OnGraphEdited();
    }
    return;
  }

  if (mode != DragMode::Link) {
    return;
  }

  const std::optional<render::graph::GraphPortRef> target = _interaction.HitTestPort(_graphModel, _lastLocalPoint, true);
  if (target.has_value()) {
    if (*target != _dragLinkStart && ConnectPorts(_dragLinkStart, *target)) {
      _OnGraphEdited();
    }
    return;
  }

  // Dropped on empty canvas (not on a node or outside the content): pull the link off its port.
  if (_LocalPointInContent(_lastLocalPoint) && !_interaction.HitTestNode(_graphModel, _lastLocalPoint).has_value() &&
      DisconnectPort(_dragLinkStart))
  {
    _OnGraphEdited();
  }
}

void GraphPanel::_CancelDrag()
{
  if (_dragMode == DragMode::Node) {
    if (render::graph::GraphNode* node = _graphModel.FindNode(_dragNodeId); node != nullptr) {
      node->position = _dragNodeStart;
    }
  }
  _dragMode = DragMode::None;
  _dragMoved = false;
}

void GraphPanel::_OnGraphEdited()
{
  MarkGraphDirty();
  NotifyStageEdited();
}

std::optional<render::graph::GraphLinkPreview> GraphPanel::_CurrentLinkPreview()
{
  if (_dragMode != DragMode::Link || !_dragMoved) {
    return std::nullopt;
  }

  const render::graph::GraphNode* startNode = _graphModel.FindNode(_dragLinkStart.nodeId);
  const std::optional<size_t> startPort =
      startNode != nullptr ? startNode->FindPortIndex(_dragLinkStart.portId) : std::nullopt;
  if (!startPort.has_value()) {
    return std::nullopt;
  }

  // A port's socket side; for a two-sided (pass-through) port, the socket nearest to `localPoint`.
  auto socketSide = [this](const render::graph::GraphNode& node,
                           const render::graph::GraphPort& port,
                           const render::graph::GraphPoint& localPoint) {
    if (!port.passThrough) {
      return port.SideFor(port.direction == render::graph::GraphPortDirection::Output);
    }
    const float centerX = _interaction.GraphToLocal(node.position).x +
                          node.size.width * _interaction.GetViewport().zoom * 0.5f;
    return localPoint.x < centerX ? render::graph::GraphPortSide::Left : render::graph::GraphPortSide::Right;
  };

  const render::graph::GraphPortSide startSide =
      socketSide(*startNode, startNode->ports[*startPort], _dragStartLocal);
  render::graph::GraphLinkPreview preview;
  preview.start = _interaction.GraphToLocal(render::graph::GetPortAnchor(*startNode, *startPort, startSide));
  preview.end = _lastLocalPoint;

  const std::optional<render::graph::GraphPortRef> target = _interaction.HitTestPort(_graphModel, _lastLocalPoint, true);
  if (target.has_value() && *target != _dragLinkStart) {
    preview.hasTarget = true;
    // Ask the panel only when the hovered port changes; the answer may need stage queries.
    if (!_linkPreviewTarget.has_value() || *_linkPreviewTarget != *target) {
      _linkPreviewTarget = target;
      _linkPreviewTargetValid = CanConnectPorts(_dragLinkStart, *target);
    }
    preview.targetValid = _linkPreviewTargetValid;

    const render::graph::GraphNode* targetNode = _graphModel.FindNode(target->nodeId);
    if (targetNode != nullptr) {
      if (const std::optional<size_t> index = targetNode->FindPortIndex(target->portId); index.has_value()) {
        const render::graph::GraphPortSide side = socketSide(*targetNode, targetNode->ports[*index], _lastLocalPoint);
        preview.end = _interaction.GraphToLocal(render::graph::GetPortAnchor(*targetNode, *index, side));
      }
    }
  }
  else {
    _linkPreviewTarget.reset();
  }

  // Draw from the providing (right-hand) socket so the curve reads left to right.
  if (startSide != render::graph::GraphPortSide::Right) {
    std::swap(preview.start, preview.end);
  }
  return preview;
}

}  // namespace wolfi::ui
