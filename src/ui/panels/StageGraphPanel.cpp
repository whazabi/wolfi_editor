#include "ui/panels/StageGraphPanel.h"

#include "render/graph/GraphLayout.h"
#include "scene/StageSelection.h"
#include "ui/panels/UsdNodeGraphLayout.h"

#include <pxr/usd/usd/prim.h>
#include <pxr/usd/usd/stage.h>

#include <algorithm>
#include <string>

namespace wolfi::ui {
namespace {

constexpr float kDefaultNodeWidth = 180.0f;
constexpr float kDefaultNodeHeight = 72.0f;
constexpr render::Color kDefaultNodeColor{0.20f, 0.25f, 0.34f, 1.0f};
constexpr UsdNodeGraphSizes kNodeSizes{{kDefaultNodeWidth, kDefaultNodeHeight}, {48.0f, 32.0f}};

}  // namespace

StageGraphPanel::StageGraphPanel()
{
  _header.label = "Stage Graph";
}

void StageGraphPanel::BuildGraphModel(render::graph::GraphModel& model)
{
  if (!_stage) {
    return;
  }

  for (const pxr::UsdPrim& child : _stage->GetPseudoRoot().GetChildren()) {
    _AppendPrim(model, child);
  }

  render::graph::GraphLayout::ApplyTreeLayout(model);
}

std::string StageGraphPanel::GetExternalSelectionId() const
{
  const pxr::SdfPath selectedPath = scene::GetStageSelectedPrimPath(_stage);
  return selectedPath.IsEmpty() ? std::string() : selectedPath.GetString();
}

void StageGraphPanel::OnGraphSelectionChanged(const std::string& nodeId)
{
  if (!_stage || nodeId.empty()) {
    scene::ClearStageSelectedPrimPath(_stage);
    return;
  }

  const pxr::SdfPath path(nodeId);
  if (path.IsEmpty() || !_stage->GetPrimAtPath(path).IsValid()) {
    scene::ClearStageSelectedPrimPath(_stage);
    return;
  }

  scene::SetStageSelectedPrimPath(_stage, path);
}

const char* StageGraphPanel::GetEmptyGraphMessage() const
{
  return _stage ? "Empty stage" : "No stage loaded";
}

void StageGraphPanel::_AppendPrim(render::graph::GraphModel& model, const pxr::UsdPrim& prim)
{
  if (!prim.IsValid() || !prim.IsActive() || !prim.IsLoaded()) {
    return;
  }

  render::graph::GraphNode node;
  node.id = prim.GetPath().GetString();
  node.label = prim.GetName().GetString();
  node.subtitle = prim.GetTypeName().GetString();
  node.size = render::graph::GraphSize{kDefaultNodeWidth, kDefaultNodeHeight};
  node.color = kDefaultNodeColor;

  ApplyUsdNodeGraphLayout(node, prim, kNodeSizes);

  model.nodes.push_back(std::move(node));

  const pxr::SdfPath parentPath = prim.GetPath().GetParentPath();
  if (!parentPath.IsEmpty() && parentPath != pxr::SdfPath::AbsoluteRootPath()) {
    model.edges.push_back(render::graph::GraphEdge{
        prim.GetPath().GetString() + ":parent",
        parentPath.GetString(),
        std::string(),
        prim.GetPath().GetString(),
        std::string(),
    });
  }

  for (const pxr::UsdPrim& child : prim.GetChildren()) {
    _AppendPrim(model, child);
  }
}

}  // namespace wolfi::ui
