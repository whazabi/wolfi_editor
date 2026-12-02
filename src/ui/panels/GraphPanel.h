#pragma once

#include "render/graph/GraphInteraction.h"
#include "render/graph/GraphModel.h"
#include "render/graph/GraphRenderer.h"
#include "ui/Panel.h"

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

 protected:
  virtual void BuildGraphModel(render::graph::GraphModel& model) = 0;
  [[nodiscard]] virtual std::string GetExternalSelectionId() const;
  virtual void OnGraphSelectionChanged(const std::string& nodeId);
  [[nodiscard]] virtual const char* GetEmptyGraphMessage() const;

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

  render::graph::GraphModel _graphModel;
  render::graph::GraphInteraction _interaction;
  render::graph::GraphRenderer _renderer;
  std::string _selectedNodeId;
  std::string _hoveredNodeId;
  render::graph::GraphPoint _lastLocalPoint{-1.0f, -1.0f};
  render::graph::GraphPoint _lastPanPoint{-1.0f, -1.0f};
  bool _graphDirty = true;
  bool _panning = false;
};

}  // namespace wolfi::ui
