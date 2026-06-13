#include "ui/panels/MaterialGraphPanel.h"

#include "render/graph/GraphLayout.h"
#include "scene/StageSelection.h"

#include <pxr/base/gf/vec2f.h>
#include <pxr/base/gf/vec3f.h>
#include <pxr/base/gf/vec4f.h>
#include <pxr/base/tf/token.h>
#include <pxr/base/vt/value.h>
#include <pxr/usd/sdf/assetPath.h>
#include <pxr/usd/usd/attribute.h>
#include <pxr/usd/usd/stage.h>
#include <pxr/usd/usdShade/materialBindingAPI.h>
#include <pxr/usd/usdShade/nodeGraph.h>
#include <pxr/usd/usdShade/shader.h>
#include <pxr/usd/usdShade/tokens.h>
#include <pxr/usd/usdUI/nodeGraphNodeAPI.h>

#include <algorithm>
#include <sstream>
#include <string>
#include <utility>

namespace wolfi::ui {
namespace {

constexpr float kDefaultNodeWidth = 240.0f;
constexpr float kDefaultNodeHeight = 92.0f;
constexpr render::Color kMaterialColor{0.25f, 0.22f, 0.34f, 1.0f};
constexpr render::Color kShaderColor{0.20f, 0.29f, 0.33f, 1.0f};
constexpr render::Color kNodeGraphColor{0.24f, 0.26f, 0.34f, 1.0f};
constexpr render::Color kConnectionColor{0.62f, 0.70f, 0.86f, 1.0f};

render::Color ToColor(const pxr::GfVec3f& color)
{
  return render::Color{
      std::clamp(color[0], 0.0f, 1.0f),
      std::clamp(color[1], 0.0f, 1.0f),
      std::clamp(color[2], 0.0f, 1.0f),
      1.0f,
  };
}

std::string VecToString(const pxr::GfVec2f& value)
{
  std::ostringstream out;
  out << value[0] << ", " << value[1];
  return out.str();
}

std::string VecToString(const pxr::GfVec3f& value)
{
  std::ostringstream out;
  out << value[0] << ", " << value[1] << ", " << value[2];
  return out.str();
}

std::string VecToString(const pxr::GfVec4f& value)
{
  std::ostringstream out;
  out << value[0] << ", " << value[1] << ", " << value[2] << ", " << value[3];
  return out.str();
}

std::string ValueToString(const pxr::UsdAttribute& attr)
{
  pxr::VtValue value;
  if (!attr || !attr.Get(&value) || value.IsEmpty()) {
    return std::string();
  }

  if (value.IsHolding<bool>()) {
    return value.UncheckedGet<bool>() ? "true" : "false";
  }
  if (value.IsHolding<int>()) {
    return std::to_string(value.UncheckedGet<int>());
  }
  if (value.IsHolding<float>()) {
    std::ostringstream out;
    out << value.UncheckedGet<float>();
    return out.str();
  }
  if (value.IsHolding<double>()) {
    std::ostringstream out;
    out << value.UncheckedGet<double>();
    return out.str();
  }
  if (value.IsHolding<std::string>()) {
    return value.UncheckedGet<std::string>();
  }
  if (value.IsHolding<pxr::TfToken>()) {
    return value.UncheckedGet<pxr::TfToken>().GetString();
  }
  if (value.IsHolding<pxr::GfVec2f>()) {
    return VecToString(value.UncheckedGet<pxr::GfVec2f>());
  }
  if (value.IsHolding<pxr::GfVec3f>()) {
    return VecToString(value.UncheckedGet<pxr::GfVec3f>());
  }
  if (value.IsHolding<pxr::GfVec4f>()) {
    return VecToString(value.UncheckedGet<pxr::GfVec4f>());
  }
  if (value.IsHolding<pxr::SdfAssetPath>()) {
    return value.UncheckedGet<pxr::SdfAssetPath>().GetAssetPath();
  }

  return attr.GetTypeName().GetAsToken().GetString();
}

std::string SourcePortId(const pxr::UsdShadeConnectionSourceInfo& sourceInfo)
{
  if (sourceInfo.sourceType == pxr::UsdShadeAttributeType::Input) {
    return "in:" + sourceInfo.sourceName.GetString();
  }
  if (sourceInfo.sourceType == pxr::UsdShadeAttributeType::Output) {
    return "out:" + sourceInfo.sourceName.GetString();
  }
  return std::string();
}

std::string NodeKind(const pxr::UsdPrim& prim)
{
  if (prim.IsA<pxr::UsdShadeMaterial>()) {
    return "Material";
  }
  if (prim.IsA<pxr::UsdShadeNodeGraph>()) {
    return "NodeGraph";
  }
  if (prim.IsA<pxr::UsdShadeShader>()) {
    pxr::TfToken shaderId;
    const pxr::UsdShadeShader shader(prim);
    if (shader.GetIdAttr().Get(&shaderId) && !shaderId.IsEmpty()) {
      return "Shader " + shaderId.GetString();
    }
    return "Shader";
  }
  return "Connectable";
}

render::Color NodeColor(const pxr::UsdPrim& prim)
{
  if (prim.IsA<pxr::UsdShadeMaterial>()) {
    return kMaterialColor;
  }
  if (prim.IsA<pxr::UsdShadeShader>()) {
    return kShaderColor;
  }
  return kNodeGraphColor;
}

}  // namespace

MaterialGraphPanel::MaterialGraphPanel()
{
  _header.label = "Material Graph";
}

void MaterialGraphPanel::SetStage(pxr::UsdStageRefPtr stage)
{
  if (_stage == stage) {
    return;
  }

  GraphPanel::SetStage(std::move(stage));
  _lastSelectedPath = pxr::SdfPath();
  _emptyMessage = "No selected object";
}

void MaterialGraphPanel::OnTick(double)
{
  const pxr::SdfPath selectedPath = _CurrentSelectedPath();
  if (selectedPath != _lastSelectedPath) {
    _lastSelectedPath = selectedPath;
    MarkGraphDirty();
  }
}

void MaterialGraphPanel::BuildGraphModel(render::graph::GraphModel& model)
{
  const pxr::SdfPath selectedPath = _CurrentSelectedPath();
  if (!_stage || selectedPath.IsEmpty()) {
    _emptyMessage = "No selected object";
    return;
  }

  const pxr::UsdPrim selectedPrim = _stage->GetPrimAtPath(selectedPath);
  if (!selectedPrim.IsValid()) {
    _emptyMessage = "No selected object";
    return;
  }

  pxr::UsdRelationship bindingRel;
  const pxr::UsdShadeMaterial material =
      pxr::UsdShadeMaterialBindingAPI(selectedPrim).ComputeBoundMaterial(pxr::UsdShadeTokens->allPurpose, &bindingRel);
  if (!material) {
    _emptyMessage = "No material bound";
    return;
  }

  std::unordered_set<std::string> visited;
  _AddConnectable(model, pxr::UsdShadeConnectableAPI(material.GetPrim()), visited);
  render::graph::GraphLayout::ApplyLayeredLayout(model);
}

const char* MaterialGraphPanel::GetEmptyGraphMessage() const
{
  return _emptyMessage.c_str();
}

void MaterialGraphPanel::_AddConnectable(render::graph::GraphModel& model,
                                         const pxr::UsdShadeConnectableAPI& connectable,
                                         std::unordered_set<std::string>& visited)
{
  const pxr::UsdPrim prim = connectable.GetPrim();
  if (!prim.IsValid()) {
    return;
  }

  const std::string nodeId = prim.GetPath().GetString();
  if (!visited.insert(nodeId).second) {
    return;
  }

  render::graph::GraphNode node;
  node.id = nodeId;
  node.label = prim.GetName().GetString();
  node.subtitle = NodeKind(prim);
  node.size = render::graph::GraphSize{kDefaultNodeWidth, kDefaultNodeHeight};
  node.color = NodeColor(prim);
  _AddPorts(node, connectable);
  _ApplyUsdUiHints(node, prim);
  model.nodes.push_back(std::move(node));

  _AddConnections(model, connectable, visited);
}

void MaterialGraphPanel::_AddPorts(render::graph::GraphNode& node, const pxr::UsdShadeConnectableAPI& connectable)
{
  for (const pxr::UsdShadeInput& input : connectable.GetInputs(true)) {
    node.ports.push_back(render::graph::GraphPort{
        _InputPortId(input.GetBaseName()),
        input.GetBaseName().GetString(),
        "in",
        input.GetTypeName().GetAsToken().GetString(),
        ValueToString(input.GetAttr()),
        render::graph::GraphPortDirection::Input,
    });
  }

  for (const pxr::UsdShadeOutput& output : connectable.GetOutputs(true)) {
    node.ports.push_back(render::graph::GraphPort{
        _OutputPortId(output.GetBaseName()),
        output.GetBaseName().GetString(),
        "out",
        output.GetTypeName().GetAsToken().GetString(),
        ValueToString(output.GetAttr()),
        render::graph::GraphPortDirection::Output,
    });
  }
}

void MaterialGraphPanel::_AddConnections(render::graph::GraphModel& model,
                                         const pxr::UsdShadeConnectableAPI& connectable,
                                         std::unordered_set<std::string>& visited)
{
  const pxr::UsdPrim targetPrim = connectable.GetPrim();
  const std::string targetNodeId = targetPrim.GetPath().GetString();

  auto addSourceEdge = [&](const pxr::UsdShadeConnectionSourceInfo& sourceInfo, const std::string& targetPortId) {
    const pxr::UsdPrim sourcePrim = sourceInfo.source.GetPrim();
    if (!sourcePrim.IsValid()) {
      return;
    }

    _AddConnectable(model, sourceInfo.source, visited);

    const std::string sourceNodeId = sourcePrim.GetPath().GetString();
    const std::string sourcePortId = SourcePortId(sourceInfo);
    if (sourceNodeId.empty() || sourcePortId.empty()) {
      return;
    }

    model.edges.push_back(render::graph::GraphEdge{
        sourceNodeId + ":" + sourcePortId + "->" + targetNodeId + ":" + targetPortId,
        sourceNodeId,
        sourcePortId,
        targetNodeId,
        targetPortId,
        kConnectionColor,
    });
  };

  for (const pxr::UsdShadeInput& input : connectable.GetInputs(true)) {
    for (const pxr::UsdShadeConnectionSourceInfo& sourceInfo : input.GetConnectedSources()) {
      addSourceEdge(sourceInfo, _InputPortId(input.GetBaseName()));
    }
  }

  for (const pxr::UsdShadeOutput& output : connectable.GetOutputs(true)) {
    for (const pxr::UsdShadeConnectionSourceInfo& sourceInfo : output.GetConnectedSources()) {
      addSourceEdge(sourceInfo, _OutputPortId(output.GetBaseName()));
    }
  }
}

void MaterialGraphPanel::_ApplyUsdUiHints(render::graph::GraphNode& node, const pxr::UsdPrim& prim) const
{
  if (!prim.HasAPI<pxr::UsdUINodeGraphNodeAPI>()) {
    return;
  }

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
        std::max(64.0f, authoredSize[0] * kDefaultNodeWidth),
        std::max(48.0f, authoredSize[1] * kDefaultNodeHeight),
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

pxr::SdfPath MaterialGraphPanel::_CurrentSelectedPath() const
{
  return scene::GetStageSelectedPrimPath(_stage);
}

std::string MaterialGraphPanel::_InputPortId(const pxr::TfToken& baseName)
{
  return "in:" + baseName.GetString();
}

std::string MaterialGraphPanel::_OutputPortId(const pxr::TfToken& baseName)
{
  return "out:" + baseName.GetString();
}

}  // namespace wolfi::ui
