#include "ui/panels/StageGraphPanel.h"

#include "render/graph/GraphLayout.h"
#include "scene/StageSelection.h"

#include <pxr/base/gf/vec2f.h>
#include <pxr/base/gf/vec3f.h>
#include <pxr/usd/usd/prim.h>
#include <pxr/usd/usd/stage.h>
#include <pxr/usd/usdUI/nodeGraphNodeAPI.h>

#include <algorithm>
#include <string>

namespace wolfi::ui {
namespace {

constexpr float kDefaultNodeWidth = 180.0f;
constexpr float kDefaultNodeHeight = 72.0f;
constexpr render::Color kDefaultNodeColor{0.20f, 0.25f, 0.34f, 1.0f};

render::Color ToColor(const pxr::GfVec3f& color)
{
  return render::Color{
      std::clamp(color[0], 0.0f, 1.0f),
      std::clamp(color[1], 0.0f, 1.0f),
      std::clamp(color[2], 0.0f, 1.0f),
      1.0f,
  };
}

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

  if (prim.HasAPI<pxr::UsdUINodeGraphNodeAPI>()) {
    const pxr::UsdUINodeGraphNodeAPI nodeApi(prim);
    pxr::GfVec2f authoredPosition;
    if (nodeApi.GetPosAttr().Get(&authoredPosition)) {
      node.position = render::graph::GraphPoint{
          authoredPosition[0] * kDefaultNodeWidth,
          authoredPosition[1] * kDefaultNodeHeight,
      };
      node.hasAuthoredPosition = true;
    }

    pxr::GfVec2f authoredSize;
    if (nodeApi.GetSizeAttr().Get(&authoredSize)) {
      node.size = render::graph::GraphSize{
          std::max(48.0f, authoredSize[0] * kDefaultNodeWidth),
          std::max(32.0f, authoredSize[1] * kDefaultNodeHeight),
      };
    }

    pxr::GfVec3f authoredColor;
    if (nodeApi.GetDisplayColorAttr().Get(&authoredColor)) {
      node.color = ToColor(authoredColor);
    }

    int authoredStackingOrder = 0;
    if (nodeApi.GetStackingOrderAttr().Get(&authoredStackingOrder)) {
      node.stackingOrder = authoredStackingOrder;
    }
  }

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
