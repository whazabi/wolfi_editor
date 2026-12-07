#include "ui/panels/MaterialGraphPanel.h"

#include "logging/Logger.h"
#include "render/graph/GraphLayout.h"
#include "scene/StageEditing.h"
#include "scene/StageSelection.h"
#include "ui/FileDialog.h"

#include <GLFW/glfw3.h>

#include <pxr/base/gf/vec2f.h>
#include <pxr/base/gf/vec3f.h>
#include <pxr/base/gf/vec4f.h>
#include <pxr/base/tf/token.h>
#include <pxr/base/vt/value.h>
#include <pxr/usd/sdf/assetPath.h>
#include <pxr/usd/sdr/registry.h>
#include <pxr/usd/sdr/shaderNode.h>
#include <pxr/usd/sdr/shaderProperty.h>
#include <pxr/usd/usd/attribute.h>
#include <pxr/usd/usd/primRange.h>
#include <pxr/usd/usd/stage.h>
#include <pxr/usd/usdGeom/mesh.h>
#include <pxr/usd/usdShade/materialBindingAPI.h>
#include <pxr/usd/usdShade/nodeGraph.h>
#include <pxr/usd/usdShade/shader.h>
#include <pxr/usd/usdShade/tokens.h>
#include <pxr/usd/usdUI/nodeGraphNodeAPI.h>
#include <pxr/usd/usdUI/tokens.h>

#include <algorithm>
#include <array>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace wolfi::ui {
namespace {

constexpr float kDefaultNodeWidth = 240.0f;
constexpr float kDefaultNodeHeight = 92.0f;
constexpr render::Color kMaterialColor{0.25f, 0.22f, 0.34f, 1.0f};
constexpr render::Color kShaderColor{0.20f, 0.29f, 0.33f, 1.0f};
constexpr render::Color kNodeGraphColor{0.24f, 0.26f, 0.34f, 1.0f};
// Import button in the header, right-aligned. It is hidden while the panel is too narrow to show it beside
// the panel-type dropdown (x = 8, at most 160 wide).
constexpr float kImportButtonWidth = 72.0f;
constexpr float kHeaderMargin = 8.0f;
constexpr float kHeaderDropdownMaxRight = 8.0f + 160.0f;
constexpr render::Color kConnectionColor{0.62f, 0.70f, 0.86f, 1.0f};
// Link colors, assigned per source port in graph order, readable on the dark canvas and distinct from
// their neighbours.
constexpr std::array<render::Color, 12> kLinkPalette{{
    {0.40f, 0.70f, 1.00f, 1.0f},  // blue
    {1.00f, 0.62f, 0.30f, 1.0f},  // orange
    {0.45f, 0.85f, 0.50f, 1.0f},  // green
    {0.95f, 0.45f, 0.62f, 1.0f},  // pink
    {0.95f, 0.85f, 0.35f, 1.0f},  // yellow
    {0.74f, 0.60f, 1.00f, 1.0f},  // violet
    {0.35f, 0.85f, 0.85f, 1.0f},  // cyan
    {0.98f, 0.40f, 0.35f, 1.0f},  // red
    {0.70f, 0.90f, 0.30f, 1.0f},  // lime
    {0.92f, 0.56f, 0.92f, 1.0f},  // magenta
    {0.80f, 0.68f, 0.50f, 1.0f},  // tan
    {0.55f, 0.62f, 0.98f, 1.0f},  // periwinkle
}};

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

std::string ValueToString(const pxr::VtValue& value)
{
  if (value.IsEmpty()) {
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

  return std::string();
}

std::string ValueToString(const pxr::UsdAttribute& attr)
{
  pxr::VtValue value;
  if (!attr || !attr.Get(&value) || value.IsEmpty()) {
    return std::string();
  }
  std::string text = ValueToString(value);
  return text.empty() ? attr.GetTypeName().GetAsToken().GetString() : text;
}

// The Sdr definition of a shader prim (from info:id, or from its source asset/code), or null.
pxr::SdrShaderNodeConstPtr FindShaderNode(const pxr::UsdPrim& prim)
{
  if (!prim.IsA<pxr::UsdShadeShader>()) {
    return nullptr;
  }

  const pxr::UsdShadeShader shader(prim);
  if (shader.GetImplementationSource() == pxr::UsdShadeTokens->id) {
    pxr::TfToken shaderId;
    if (!shader.GetShaderId(&shaderId) || shaderId.IsEmpty()) {
      return nullptr;
    }
    return pxr::SdrRegistry::GetInstance().GetShaderNodeByIdentifier(shaderId);
  }

  for (const std::string& sourceType : shader.GetSourceTypes()) {
    if (const pxr::SdrShaderNodeConstPtr node = shader.GetShaderNodeForSourceType(pxr::TfToken(sourceType))) {
      return node;
    }
  }
  return nullptr;
}

// USD's placement rule for a connection (UsdShadeConnectableAPI::CanConnect), for ports whose attributes
// do not exist yet: an input reads from an output of a sibling or from an input of its parent container
// (a material's input, unlike a node graph's, may also read from an output of a direct child); a container
// output reads from an output of a direct child or from one of the container's own inputs.
bool IsConnectionPlacementValid(const pxr::UsdPrim& receiverPrim,
                                bool receiverIsInput,
                                const pxr::UsdPrim& sourcePrim,
                                bool sourceIsInput)
{
  const pxr::SdfPath receiverPath = receiverPrim.GetPath();
  const pxr::SdfPath sourcePath = sourcePrim.GetPath();
  if (receiverIsInput) {
    if (sourceIsInput) {
      return sourcePath == receiverPath.GetParentPath() && pxr::UsdShadeConnectableAPI(sourcePrim).IsContainer();
    }
    return sourcePath.GetParentPath() == receiverPath.GetParentPath() ||
           (sourcePath.GetParentPath() == receiverPath && receiverPrim.IsA<pxr::UsdShadeMaterial>());
  }

  if (!pxr::UsdShadeConnectableAPI(receiverPrim).IsContainer()) {
    return false;
  }
  return sourceIsInput ? sourcePath == receiverPath : sourcePath.GetParentPath() == receiverPath;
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

// True if `candidate` feeds `start` through connections between non-container nodes, i.e. connecting
// start's output into candidate would create a cycle.
bool IsUpstreamOf(const pxr::UsdPrim& candidate, const pxr::UsdShadeConnectableAPI& start)
{
  std::vector<pxr::UsdShadeConnectableAPI> pending{start};
  std::unordered_set<pxr::SdfPath, pxr::SdfPath::Hash> visited{start.GetPath()};
  while (!pending.empty()) {
    const pxr::UsdShadeConnectableAPI current = pending.back();
    pending.pop_back();
    for (const pxr::UsdShadeInput& input : current.GetInputs(true)) {
      for (const pxr::UsdShadeConnectionSourceInfo& sourceInfo : input.GetConnectedSources()) {
        const pxr::UsdPrim sourcePrim = sourceInfo.source.GetPrim();
        if (sourcePrim == candidate) {
          return true;
        }
        if (!sourceInfo.source.IsContainer() && visited.insert(sourcePrim.GetPath()).second) {
          pending.push_back(sourceInfo.source);
        }
      }
    }
  }
  return false;
}

const pxr::TfToken& ExpansionToken(render::graph::GraphNodeExpansion expansion)
{
  switch (expansion) {
    case render::graph::GraphNodeExpansion::Minimized:
      return pxr::UsdUITokens->minimized;
    case render::graph::GraphNodeExpansion::Closed:
      return pxr::UsdUITokens->closed;
    case render::graph::GraphNodeExpansion::Open:
      break;
  }
  return pxr::UsdUITokens->open;
}

constexpr std::string_view kInputsBoundarySuffix = "#inputs";
constexpr std::string_view kOutputsBoundarySuffix = "#outputs";

// Prim of a graph node: boundary node ids are the container's path plus a suffix ('#' never occurs in a
// path), e.g. "/Looks/Mat#outputs" -> /Looks/Mat.
pxr::SdfPath PrimPathFromNodeId(const std::string& nodeId)
{
  const std::string_view path = std::string_view(nodeId).substr(0, nodeId.find('#'));
  return path.empty() ? pxr::SdfPath() : pxr::SdfPath(std::string(path));
}

bool IsInputsBoundary(const std::string& nodeId)
{
  return nodeId.ends_with(kInputsBoundarySuffix);
}

// Graph node that holds the given input (or output) of `owner`: the matching boundary node of a container.
std::string NodeIdForPort(const pxr::UsdShadeConnectableAPI& owner, bool isInput)
{
  std::string id = owner.GetPath().GetString();
  if (owner.IsContainer()) {
    id += isInput ? kInputsBoundarySuffix : kOutputsBoundarySuffix;
  }
  return id;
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
  _importButton.label.text = "Load";
  _importButton.onClick = [this] { _ImportMaterialX(); };
}

void MaterialGraphPanel::Draw()
{
  GraphPanel::Draw();
  if (_LayoutImportButton()) {
    _importButton.Draw(*this);
  }
}

void MaterialGraphPanel::OnCursorPos(double x, double y)
{
  GraphPanel::OnCursorPos(x, y);
  _lastHeaderX = ToLocalX(x);
  _lastHeaderY = ToLocalY(y);
  _LayoutImportButton();
  _importButton.OnCursorPos(_lastHeaderX, _lastHeaderY);
}

bool MaterialGraphPanel::OnMouseButton(int button, int action, int mods)
{
  if (button == GLFW_MOUSE_BUTTON_LEFT && _LayoutImportButton() && _ImportButtonHasPointer()) {
    _importButton.OnCursorPos(_lastHeaderX, _lastHeaderY);
    _importButton.OnMouseButton(button, action);
    return true;
  }
  return GraphPanel::OnMouseButton(button, action, mods);
}

bool MaterialGraphPanel::_LayoutImportButton()
{
  const float width = GetContentWidth();
  _importButton.width = kImportButtonWidth;
  _importButton.height = std::max(20.0f, _header.size - 6.0f);
  _importButton.x = width - kImportButtonWidth - kHeaderMargin;
  _importButton.y = 3.0f;
  _importButtonVisible = _importButton.x >= kHeaderDropdownMaxRight + kHeaderMargin;
  return _importButtonVisible;
}

bool MaterialGraphPanel::_ImportButtonHasPointer() const
{
  return _importButtonVisible && _lastHeaderX >= _importButton.x &&
         _lastHeaderX <= _importButton.x + _importButton.width && _lastHeaderY >= _importButton.y &&
         _lastHeaderY <= _importButton.y + _importButton.height;
}

void MaterialGraphPanel::_ImportMaterialX()
{
  constexpr std::string_view kAction = "Import MaterialX: ";
  const pxr::SdfPath meshPath = _CurrentSelectedPath();
  const pxr::UsdPrim meshPrim = (_stage && !meshPath.IsEmpty()) ? _stage->GetPrimAtPath(meshPath) : pxr::UsdPrim();
  if (!meshPrim.IsValid()) {
    logging::Logger::Warning(std::string(kAction) + "select a mesh to apply the material to");
    return;
  }
  if (!meshPrim.IsA<pxr::UsdGeomMesh>()) {
    logging::Logger::Warning(std::string(kAction) + meshPath.GetString() +
                             " is not a mesh (only meshes are supported)");
    return;
  }

  const std::string path = OpenMaterialXFileDialog();
  if (path.empty()) {
    return;
  }
  if (!IsMaterialXFile(path)) {
    logging::Logger::Warning(std::string(kAction) + "unsupported file type (only .mtlx is supported): " + path);
    return;
  }

  scene::MaterialXImportResult result;
  const bool imported = _RecordEdit("Import MaterialX",
                                    [&] { return scene::ImportMaterialXAndBind(_stage, path, meshPath, result); });
  if (!imported) {
    logging::Logger::Error(std::string(kAction) + result.error);
    return;
  }

  std::string message = std::string(kAction) + "bound " + result.material.GetString() + " to " + meshPath.GetString();
  if (result.reboundSubsets > 0) {
    message += " and " + std::to_string(result.reboundSubsets) + " of its subsets";
  }
  logging::Logger::Log(message);
  if (!result.removedImport.IsEmpty()) {
    logging::Logger::Log(std::string(kAction) + "removed the replaced material " + result.removedImport.GetString());
  }
  if (result.materialCount > 1) {
    logging::Logger::Log(std::string(kAction) + path + " holds " + std::to_string(result.materialCount) +
                         " materials; the first was bound, the others are available under " +
                         result.material.GetParentPath().GetString());
  }
  MarkGraphDirty();
  NotifyStageEdited();
}

void MaterialGraphPanel::SetStage(pxr::UsdStageRefPtr stage)
{
  if (_stage == stage) {
    return;
  }

  _sessionPositions.clear();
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

  // Shading nodes inside the material that nothing reads from yet (e.g. just disconnected) stay visible,
  // so they can be connected again.
  for (const pxr::UsdPrim& prim :
       pxr::UsdPrimRange(material.GetPrim(), pxr::UsdTraverseInstanceProxies(pxr::UsdPrimDefaultPredicate)))
  {
    if (prim != material.GetPrim() && (prim.IsA<pxr::UsdShadeShader>() || prim.IsA<pxr::UsdShadeNodeGraph>())) {
      _AddConnectable(model, pxr::UsdShadeConnectableAPI(prim), visited);
    }
  }

  // Every link from the same source port shares a color; different sources get different colors, so a
  // link can be followed by color across the graph.
  std::unordered_map<std::string, size_t> colorBySource;
  for (render::graph::GraphEdge& edge : model.edges) {
    const auto [it, inserted] = colorBySource.try_emplace(edge.sourceNodeId + '\n' + edge.sourcePortId,
                                                          colorBySource.size());
    edge.color = kLinkPalette[it->second % kLinkPalette.size()];
  }

  render::graph::ApplyNodeExpansion(model);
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

  if (connectable.IsContainer()) {
    _AddBoundaryNodes(model, connectable);
    _AddConnections(model, connectable, visited);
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

void MaterialGraphPanel::_AddBoundaryNodes(render::graph::GraphModel& model,
                                           const pxr::UsdShadeConnectableAPI& container)
{
  const pxr::UsdPrim prim = container.GetPrim();
  const std::string path = prim.GetPath().GetString();
  // The material is the outermost container. A node graph inside it is also wired from outside, so its
  // boundary ports get sockets on both sides.
  const bool nested = !prim.IsA<pxr::UsdShadeMaterial>();

  auto makeNode = [&](std::string_view suffix, const char* what) {
    render::graph::GraphNode node;
    node.id = path + std::string(suffix);
    node.label = prim.GetName().GetString() + " (" + what + ")";
    node.subtitle = NodeKind(prim) + " " + what;
    node.size = render::graph::GraphSize{kDefaultNodeWidth, kDefaultNodeHeight};
    node.color = NodeColor(prim);
    return node;
  };

  // Inputs boundary: the container's inputs provide values to its contents, so their sockets face right.
  const std::vector<pxr::UsdShadeInput> inputs = container.GetInputs(true);
  if (!inputs.empty()) {
    render::graph::GraphNode node = makeNode(kInputsBoundarySuffix, "inputs");
    for (const pxr::UsdShadeInput& input : inputs) {
      render::graph::GraphPort port{
          _InputPortId(input.GetBaseName()),
          input.GetBaseName().GetString(),
          std::string(),
          input.GetTypeName().GetAsToken().GetString(),
          ValueToString(input.GetAttr()),
          nested ? render::graph::GraphPortDirection::Input : render::graph::GraphPortDirection::Output,
      };
      port.passThrough = nested;
      node.ports.push_back(std::move(port));
    }
    _ApplyUsdUiHints(node, prim);
    // The prim's stored position belongs to the outputs boundary; this one is auto-placed unless it was
    // moved during this session.
    const auto session = _sessionPositions.find(node.id);
    node.hasAuthoredPosition = session != _sessionPositions.end();
    node.position = node.hasAuthoredPosition ? session->second : render::graph::GraphPoint{};
    model.nodes.push_back(std::move(node));
  }

  // Outputs boundary: the container's outputs receive results from its contents, so their sockets face left.
  render::graph::GraphNode node = makeNode(kOutputsBoundarySuffix, "outputs");
  for (const pxr::UsdShadeOutput& output : container.GetOutputs(true)) {
    render::graph::GraphPort port{
        _OutputPortId(output.GetBaseName()),
        output.GetBaseName().GetString(),
        std::string(),
        output.GetTypeName().GetAsToken().GetString(),
        ValueToString(output.GetAttr()),
        nested ? render::graph::GraphPortDirection::Output : render::graph::GraphPortDirection::Input,
    };
    port.passThrough = nested;
    node.ports.push_back(std::move(port));
  }
  _ApplyUsdUiHints(node, prim);
  model.nodes.push_back(std::move(node));
}

void MaterialGraphPanel::_AddPorts(render::graph::GraphNode& node, const pxr::UsdShadeConnectableAPI& connectable)
{
  // Authored ports first, then the ones the shader definition declares but the scene does not author
  // yet. Declared inputs are only listed if they can take a connection.
  const pxr::SdrShaderNodeConstPtr shaderNode = FindShaderNode(connectable.GetPrim());

  std::unordered_set<pxr::TfToken, pxr::TfToken::HashFunctor> authoredInputs;
  for (const pxr::UsdShadeInput& input : connectable.GetInputs(true)) {
    authoredInputs.insert(input.GetBaseName());
    node.ports.push_back(render::graph::GraphPort{
        _InputPortId(input.GetBaseName()),
        input.GetBaseName().GetString(),
        "in",
        input.GetTypeName().GetAsToken().GetString(),
        ValueToString(input.GetAttr()),
        render::graph::GraphPortDirection::Input,
    });
  }
  if (shaderNode != nullptr) {
    for (const pxr::TfToken& name : shaderNode->GetShaderInputNames()) {
      const pxr::SdrShaderPropertyConstPtr property = shaderNode->GetShaderInput(name);
      if (property == nullptr || !property->IsConnectable() || authoredInputs.contains(name)) {
        continue;
      }
      node.ports.push_back(render::graph::GraphPort{
          _InputPortId(name),
          name.GetString(),
          "in",
          property->GetTypeAsSdfType().GetSdfType().GetAsToken().GetString(),
          ValueToString(property->GetDefaultValueAsSdfType()),
          render::graph::GraphPortDirection::Input,
          false,
      });
    }
  }

  std::unordered_set<pxr::TfToken, pxr::TfToken::HashFunctor> authoredOutputs;
  for (const pxr::UsdShadeOutput& output : connectable.GetOutputs(true)) {
    authoredOutputs.insert(output.GetBaseName());
    node.ports.push_back(render::graph::GraphPort{
        _OutputPortId(output.GetBaseName()),
        output.GetBaseName().GetString(),
        "out",
        output.GetTypeName().GetAsToken().GetString(),
        ValueToString(output.GetAttr()),
        render::graph::GraphPortDirection::Output,
    });
  }
  if (shaderNode != nullptr) {
    for (const pxr::TfToken& name : shaderNode->GetShaderOutputNames()) {
      const pxr::SdrShaderPropertyConstPtr property = shaderNode->GetShaderOutput(name);
      if (property == nullptr || authoredOutputs.contains(name)) {
        continue;
      }
      node.ports.push_back(render::graph::GraphPort{
          _OutputPortId(name),
          name.GetString(),
          "out",
          property->GetTypeAsSdfType().GetSdfType().GetAsToken().GetString(),
          std::string(),
          render::graph::GraphPortDirection::Output,
          false,
      });
    }
  }
}

void MaterialGraphPanel::_AddConnections(render::graph::GraphModel& model,
                                         const pxr::UsdShadeConnectableAPI& connectable,
                                         std::unordered_set<std::string>& visited)
{
  auto addSourceEdge = [&](const pxr::UsdShadeConnectionSourceInfo& sourceInfo,
                           const std::string& targetNodeId,
                           const std::string& targetPortId) {
    const pxr::UsdPrim sourcePrim = sourceInfo.source.GetPrim();
    if (!sourcePrim.IsValid()) {
      return;
    }

    _AddConnectable(model, sourceInfo.source, visited);

    // A container's attribute lives on its inputs or outputs boundary node.
    const std::string sourceNodeId = NodeIdForPort(sourceInfo.source,
                                                   sourceInfo.sourceType == pxr::UsdShadeAttributeType::Input);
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
      addSourceEdge(sourceInfo, NodeIdForPort(connectable, true), _InputPortId(input.GetBaseName()));
    }
  }

  for (const pxr::UsdShadeOutput& output : connectable.GetOutputs(true)) {
    for (const pxr::UsdShadeConnectionSourceInfo& sourceInfo : output.GetConnectedSources()) {
      addSourceEdge(sourceInfo, NodeIdForPort(connectable, false), _OutputPortId(output.GetBaseName()));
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

  pxr::TfToken expansionState;
  if (nodeApi.GetExpansionStateAttr().Get(&expansionState)) {
    if (expansionState == pxr::UsdUITokens->minimized) {
      node.expansion = render::graph::GraphNodeExpansion::Minimized;
    }
    else if (expansionState == pxr::UsdUITokens->closed) {
      node.expansion = render::graph::GraphNodeExpansion::Closed;
    }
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

// ---------------------------------------------------------------------------
// Editing
// ---------------------------------------------------------------------------

bool MaterialGraphPanel::CommitNodeMove(const render::graph::GraphModel& model, const std::string& movedNodeId)
{
  if (!_stage) {
    return false;
  }

  return _RecordEdit("Move Node", [&] {
    bool changed = false;
    for (const render::graph::GraphNode& node : model.nodes) {
      if (node.id != movedNodeId && node.hasAuthoredPosition) {
        continue;
      }
      if (IsInputsBoundary(node.id)) {
        _sessionPositions[node.id] = node.position;
        continue;
      }

      const pxr::UsdPrim prim = _stage->GetPrimAtPath(PrimPathFromNodeId(node.id));
      if (!prim.IsValid() || prim.IsInstanceProxy()) {
        if (node.id == movedNodeId) {
          logging::Logger::Warning("Move Node: " + node.id + " is part of an instance and cannot be edited");
        }
        continue;
      }

      // Inverse of _ApplyUsdUiHints(): positions are stored in default-node-size units.
      const pxr::GfVec2f pos(node.position.x / kDefaultNodeWidth, node.position.y / kDefaultNodeHeight);
      const pxr::UsdUINodeGraphNodeAPI nodeApi = pxr::UsdUINodeGraphNodeAPI::Apply(prim);
      if (nodeApi && nodeApi.CreatePosAttr().Set(pos)) {
        changed = true;
      }
    }
    return changed;
  });
}

bool MaterialGraphPanel::SetNodeExpansion(const std::string& nodeId, render::graph::GraphNodeExpansion expansion)
{
  if (!_stage) {
    return false;
  }

  const pxr::UsdPrim prim = _stage->GetPrimAtPath(PrimPathFromNodeId(nodeId));
  if (!prim.IsValid()) {
    return false;
  }
  if (prim.IsInstanceProxy()) {
    logging::Logger::Warning("Expand Node: " + nodeId + " is part of an instance and cannot be edited");
    return false;
  }

  const char* label = expansion == render::graph::GraphNodeExpansion::Open      ? "Expand Node" :
                      expansion == render::graph::GraphNodeExpansion::Minimized ? "Minimize Node" :
                                                                                  "Collapse Node";
  return _RecordEdit(label, [&] {
    // "open" is written explicitly rather than cleared, so it also overrides a weaker layer's state.
    const pxr::UsdUINodeGraphNodeAPI nodeApi = pxr::UsdUINodeGraphNodeAPI::Apply(prim);
    return nodeApi && nodeApi.CreateExpansionStateAttr().Set(ExpansionToken(expansion));
  });
}

bool MaterialGraphPanel::CanConnectPorts(const render::graph::GraphPortRef& from,
                                         const render::graph::GraphPortRef& to) const
{
  std::string reason;
  return _ResolveConnection(from, to, reason).has_value();
}

bool MaterialGraphPanel::ConnectPorts(const render::graph::GraphPortRef& from, const render::graph::GraphPortRef& to)
{
  std::string reason;
  const std::optional<ShadingConnection> connection = _ResolveConnection(from, to, reason);
  if (!connection.has_value()) {
    logging::Logger::Warning("Connect: " + reason);
    return false;
  }

  const std::string label = "Connect " + connection->source.GetDisplayName() + " -> " +
                            connection->receiver.GetDisplayName();
  ShadingPort receiver = connection->receiver;
  ShadingPort source = connection->source;
  return _RecordEdit(label, [&] {
    // Ports that are only declared by the shader definition are authored first.
    const bool created = !receiver.IsAuthored() || !source.IsAuthored();
    if (!receiver.Create() || !source.Create()) {
      logging::Logger::Warning("Connect: could not create " + receiver.GetDisplayName() + " or " +
                               source.GetDisplayName());
      return created;
    }

    // Replaces whatever the receiver was connected to before.
    bool connected = false;
    if (receiver.IsInput()) {
      connected = source.IsInput() ? receiver.input.ConnectToSource(source.input) :
                                     receiver.input.ConnectToSource(source.output);
    }
    else {
      connected = source.IsInput() ? receiver.output.ConnectToSource(source.input) :
                                     receiver.output.ConnectToSource(source.output);
    }
    // A created port is a change too, so it stays undoable even if the connection failed.
    return connected || created;
  });
}

bool MaterialGraphPanel::DisconnectPort(const render::graph::GraphPortRef& port)
{
  const std::optional<ShadingPort> resolved = _ResolvePort(port);
  if (!resolved.has_value()) {
    return false;
  }

  // Only the receiving end of a link owns the connection; dragging off a source port does nothing.
  if (!resolved->HasConnectedSource()) {
    return false;
  }
  if (resolved->GetPrim().IsInstanceProxy()) {
    logging::Logger::Warning("Disconnect: " + resolved->GetDisplayName() +
                             " is part of an instance and cannot be edited");
    return false;
  }

  return _RecordEdit("Disconnect " + resolved->GetDisplayName(), [&] {
    // DisconnectSource() without a source authors an empty connection list, which also overrides
    // connections authored in weaker layers (e.g. the referenced asset). ClearSources() would not.
    return resolved->IsInput() ? resolved->input.DisconnectSource() : resolved->output.DisconnectSource();
  });
}

bool MaterialGraphPanel::ShadingPort::HasConnectedSource() const
{
  if (!IsAuthored()) {
    return false;
  }
  return isInput ? input.HasConnectedSource() : output.HasConnectedSource();
}

std::string MaterialGraphPanel::ShadingPort::GetDisplayName() const
{
  const pxr::TfToken& prefix = isInput ? pxr::UsdShadeTokens->inputs : pxr::UsdShadeTokens->outputs;
  return GetPrim().GetName().GetString() + "." + prefix.GetString() + baseName.GetString();
}

bool MaterialGraphPanel::ShadingPort::Create()
{
  if (IsAuthored()) {
    return true;
  }
  if (!typeName) {
    return false;
  }
  if (isInput) {
    input = connectable.CreateInput(baseName, typeName);
  }
  else {
    output = connectable.CreateOutput(baseName, typeName);
  }
  return IsAuthored();
}

std::optional<MaterialGraphPanel::ShadingPort> MaterialGraphPanel::_ResolvePort(
    const render::graph::GraphPortRef& port) const
{
  if (!_stage || port.nodeId.empty()) {
    return std::nullopt;
  }

  const pxr::UsdPrim prim = _stage->GetPrimAtPath(PrimPathFromNodeId(port.nodeId));
  if (!prim.IsValid()) {
    return std::nullopt;
  }

  ShadingPort resolved;
  resolved.connectable = pxr::UsdShadeConnectableAPI(prim);
  const std::string inputPrefix = _InputPortId(pxr::TfToken());
  const std::string outputPrefix = _OutputPortId(pxr::TfToken());
  if (port.portId.starts_with(inputPrefix)) {
    resolved.isInput = true;
    resolved.baseName = pxr::TfToken(port.portId.substr(inputPrefix.size()));
    resolved.input = resolved.connectable.GetInput(resolved.baseName);
  }
  else if (port.portId.starts_with(outputPrefix)) {
    resolved.isInput = false;
    resolved.baseName = pxr::TfToken(port.portId.substr(outputPrefix.size()));
    resolved.output = resolved.connectable.GetOutput(resolved.baseName);
  }
  else {
    return std::nullopt;
  }

  if (resolved.IsAuthored()) {
    resolved.typeName = resolved.GetAttr().GetTypeName();
  }

  if (const pxr::SdrShaderNodeConstPtr shaderNode = FindShaderNode(prim); shaderNode != nullptr) {
    const pxr::SdrShaderPropertyConstPtr property = resolved.isInput ? shaderNode->GetShaderInput(resolved.baseName) :
                                                                       shaderNode->GetShaderOutput(resolved.baseName);
    if (property != nullptr) {
      resolved.sdrConnectable = !resolved.isInput || property->IsConnectable();
      if (!resolved.typeName) {
        resolved.typeName = property->GetTypeAsSdfType().GetSdfType();
      }
    }
  }

  if (!resolved.IsAuthored() && !resolved.typeName) {
    return std::nullopt;  // neither in the scene nor declared by the shader definition
  }
  return resolved;
}

std::optional<MaterialGraphPanel::ShadingConnection> MaterialGraphPanel::_ResolveConnection(
    const render::graph::GraphPortRef& from, const render::graph::GraphPortRef& to, std::string& reason) const
{
  const std::optional<ShadingPort> first = _ResolvePort(from);
  const std::optional<ShadingPort> second = _ResolvePort(to);
  if (!first.has_value() || !second.has_value()) {
    reason = "port no longer exists";
    return std::nullopt;
  }

  const pxr::UsdPrim firstPrim = first->GetPrim();
  const pxr::UsdPrim secondPrim = second->GetPrim();
  if (firstPrim == secondPrim) {
    reason = "a node cannot connect to itself";
    return std::nullopt;
  }

  const bool firstEnclosesSecond = secondPrim.GetPath().HasPrefix(firstPrim.GetPath());
  const bool secondEnclosesFirst = firstPrim.GetPath().HasPrefix(secondPrim.GetPath());

  // Output -> input is the usual link. Input -> input passes a material or node graph's interface input
  // down to a node inside it; output -> output passes a node's result up to the enclosing output.
  ShadingConnection connection;
  if (first->IsInput() != second->IsInput()) {
    connection = first->IsInput() ? ShadingConnection{*first, *second} : ShadingConnection{*second, *first};
  }
  else if (first->IsInput()) {
    if (!firstEnclosesSecond && !secondEnclosesFirst) {
      reason = "an input can only read from the input of the material or node graph that contains it";
      return std::nullopt;
    }
    connection = firstEnclosesSecond ? ShadingConnection{*second, *first} : ShadingConnection{*first, *second};
  }
  else {
    if (!firstEnclosesSecond && !secondEnclosesFirst) {
      reason = "two outputs can only be linked when one belongs to the material or node graph containing the other";
      return std::nullopt;
    }
    connection = firstEnclosesSecond ? ShadingConnection{*first, *second} : ShadingConnection{*second, *first};
  }

  const ShadingPort& receiver = connection.receiver;
  const ShadingPort& source = connection.source;
  if (!receiver.sdrConnectable) {
    reason = receiver.GetDisplayName() + " does not accept connections (shader definition)";
    return std::nullopt;
  }

  // CanConnect needs both attributes to exist; for declared-only ports apply the same placement rule.
  bool allowed = false;
  if (receiver.IsAuthored() && source.IsAuthored()) {
    const pxr::UsdAttribute sourceAttr = source.GetAttr();
    allowed = receiver.IsInput() ? pxr::UsdShadeConnectableAPI::CanConnect(receiver.input, sourceAttr) :
                                   pxr::UsdShadeConnectableAPI::CanConnect(receiver.output, sourceAttr);
  }
  else {
    allowed = IsConnectionPlacementValid(receiver.GetPrim(), receiver.IsInput(), source.GetPrim(), source.IsInput());
  }
  if (!allowed) {
    reason = "USD does not allow connecting " + receiver.GetDisplayName() + " to " + source.GetDisplayName();
    return std::nullopt;
  }

  // Compare value types, not type names: color3f, float3, normal3f... all hold a GfVec3f.
  const pxr::SdfValueTypeName& receiverType = receiver.typeName;
  const pxr::SdfValueTypeName& sourceType = source.typeName;
  if (receiverType && sourceType && receiverType.GetType() != sourceType.GetType()) {
    reason = "type mismatch: " + receiver.GetDisplayName() + " is " + receiverType.GetAsToken().GetString() + ", " +
             source.GetDisplayName() + " is " + sourceType.GetAsToken().GetString();
    return std::nullopt;
  }

  const pxr::UsdShadeConnectableAPI sourceConnectable(source.GetPrim());
  const pxr::UsdShadeConnectableAPI receiverConnectable(receiver.GetPrim());
  if (!sourceConnectable.IsContainer() && !receiverConnectable.IsContainer() &&
      IsUpstreamOf(receiver.GetPrim(), sourceConnectable))
  {
    reason = "connecting " + source.GetDisplayName() + " to " + receiver.GetDisplayName() + " would create a cycle";
    return std::nullopt;
  }

  if (receiver.GetPrim().IsInstanceProxy()) {
    reason = receiver.GetDisplayName() + " is part of an instance and cannot be edited";
    return std::nullopt;
  }

  return connection;
}

bool MaterialGraphPanel::_RecordEdit(std::string label, const std::function<bool()>& change)
{
  if (_clipboard == nullptr) {
    return change();
  }
  return _clipboard->Record(std::move(label), change);
}

}  // namespace wolfi::ui
