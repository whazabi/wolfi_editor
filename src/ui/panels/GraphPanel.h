#pragma once

#include "render/graph/GraphInteraction.h"
#include "render/graph/GraphModel.h"
#include "render/graph/GraphRenderer.h"
#include "ui/Panel.h"

#include <optional>
#include <string>

namespace wolfi::ui {

class GraphPanel : public Panel {
 public:
  GraphPanel();

  using Panel::Draw;

  void Draw() override;
  void OnCursorPos(double x, double y) override;
  bool OnMouseButton(int button, int action, int mods) override;
  void OnScroll(double yoffset) override;
  void OnKey(int key, int action, int mods) override;
  void SetStage(pxr::UsdStageRefPtr stage) override;
  void OnStageContentsChanged() override;
  // Adds Expand / Minimize / Collapse for the node under the cursor when nodes can collapse.
  bool BuildContextMenu(float localX, float localY, std::vector<ContextMenuItem>& items) override;

 protected:
  virtual void BuildGraphModel(render::graph::GraphModel& model) = 0;
  [[nodiscard]] virtual std::string GetExternalSelectionId() const;
  virtual void OnGraphSelectionChanged(const std::string& nodeId);
  [[nodiscard]] virtual const char* GetEmptyGraphMessage() const;

  // --- Editing hooks. All are off by default; the graph is then read-only. -------------------
  // Node dragging. CommitNodeMove() is called once when a drag ends, with the model holding the moved
  // node's new position; return true if the stage was modified (the graph is then rebuilt).
  [[nodiscard]] virtual bool CanMoveNodes() const { return false; }
  virtual bool CommitNodeMove(const render::graph::GraphModel& model, const std::string& movedNodeId);
  // Link dragging between ports. The ports are given in drag order (from, to) and may be of either
  // direction; the panel decides which end receives the connection.
  [[nodiscard]] virtual bool CanEditConnections() const { return false; }
  [[nodiscard]] virtual bool CanConnectPorts(const render::graph::GraphPortRef& from,
                                             const render::graph::GraphPortRef& to) const;
  // Return true if the stage was modified.
  virtual bool ConnectPorts(const render::graph::GraphPortRef& from, const render::graph::GraphPortRef& to);
  // Called when a link drag from `port` ends on empty space.
  virtual bool DisconnectPort(const render::graph::GraphPortRef& port);
  // Node collapsing (header toggle and context menu). The panel builds nodes with their expansion state
  // and calls render::graph::ApplyNodeExpansion(); SetNodeExpansion() returns true if the stage changed.
  [[nodiscard]] virtual bool CanChangeNodeExpansion() const { return false; }
  virtual bool SetNodeExpansion(const std::string& nodeId, render::graph::GraphNodeExpansion expansion);

  void MarkGraphDirty();
  void FrameSelectionOrGraph();

  void CollectSearchCandidates(std::vector<functions::SearchCandidate>& out) override;
  void RevealSearchMatch(const std::string& id) override;

 private:
  bool _FrameNode(const std::string& nodeId);
  [[nodiscard]] render::graph::GraphPoint _LocalPointFromScreen(double x, double y) const;
  void _UpdateGraphContentRect();
  void _RebuildGraphIfNeeded();
  void _UpdateHover();
  [[nodiscard]] bool _LocalPointInContent(const render::graph::GraphPoint& point) const;
  void _UpdateDrag();
  void _FinishDrag();
  void _CancelDrag();
  // Called after an edit hook modified the stage.
  void _OnGraphEdited();
  [[nodiscard]] std::optional<render::graph::GraphLinkPreview> _CurrentLinkPreview();

  enum class DragMode { None, Node, Link };

  render::graph::GraphModel _graphModel;
  render::graph::GraphInteraction _interaction;
  render::graph::GraphRenderer _renderer;
  std::string _selectedNodeId;
  std::string _hoveredNodeId;
  render::graph::GraphPoint _lastLocalPoint{-1.0f, -1.0f};
  render::graph::GraphPoint _lastPanPoint{-1.0f, -1.0f};
  bool _graphDirty = true;
  bool _panning = false;

  DragMode _dragMode = DragMode::None;
  render::graph::GraphPoint _dragStartLocal;
  bool _dragMoved = false;
  // Node drag: the node and its position when the drag started.
  std::string _dragNodeId;
  render::graph::GraphPoint _dragNodeStart;
  // Link drag: the port the link starts at.
  render::graph::GraphPortRef _dragLinkStart;
  // Cached CanConnectPorts() answer for the port currently hovered during a link drag.
  std::optional<render::graph::GraphPortRef> _linkPreviewTarget;
  bool _linkPreviewTargetValid = false;
};

}  // namespace wolfi::ui
