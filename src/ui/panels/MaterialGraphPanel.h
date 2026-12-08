#pragma once

#include "render/graph/GraphModel.h"
#include "ui/FileDialog.h"
#include "ui/elements/button/Button.h"
#include "ui/panels/GraphPanel.h"

#include <pxr/usd/sdf/path.h>
#include <pxr/usd/usd/prim.h>
#include <pxr/usd/usdShade/connectableAPI.h>
#include <pxr/usd/usdShade/input.h>
#include <pxr/usd/usdShade/material.h>
#include <pxr/usd/usdShade/output.h>

#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace wolfi::ui {

class MaterialGraphPanel : public GraphPanel {
 public:
  MaterialGraphPanel();

  [[nodiscard]] PanelType GetPanelType() const override { return PanelType::MaterialGraph; }
  void SetStage(pxr::UsdStageRefPtr stage) override;
  void OnTick(double deltaSeconds) override;
  void Draw() override;
  void OnCursorPos(double x, double y) override;
  bool OnMouseButton(int button, int action, int mods) override;

 protected:
  void BuildGraphModel(render::graph::GraphModel& model) override;
  [[nodiscard]] const char* GetEmptyGraphMessage() const override;

  // Edits are authored in the stage's edit target and recorded in the undo history.
  [[nodiscard]] bool CanMoveNodes() const override { return true; }
  // Stores the moved node's position, and pins every node that still used the automatic layout so the
  // layout stays stable, as UsdUINodeGraphNodeAPI ui:nodegraph:node:pos.
  bool CommitNodeMove(const render::graph::GraphModel& model, const std::string& movedNodeId) override;
  [[nodiscard]] bool CanEditConnections() const override { return true; }
  [[nodiscard]] bool CanConnectPorts(const render::graph::GraphPortRef& from,
                                     const render::graph::GraphPortRef& to) const override;
  bool ConnectPorts(const render::graph::GraphPortRef& from, const render::graph::GraphPortRef& to) override;
  bool DisconnectPort(const render::graph::GraphPortRef& port) override;
  // Stored as UsdUINodeGraphNodeAPI ui:nodegraph:node:expansionState (open / minimized / closed).
  [[nodiscard]] bool CanChangeNodeExpansion() const override { return true; }
  bool SetNodeExpansion(const std::string& nodeId, render::graph::GraphNodeExpansion expansion) override;

 private:
  // A port resolved to its USD input or output. The attribute may not exist yet when the port is only
  // declared by the shader's Sdr definition; then `input`/`output` are invalid until Create().
  struct ShadingPort {
    pxr::UsdShadeConnectableAPI connectable;
    pxr::TfToken baseName;
    bool isInput = true;
    pxr::SdfValueTypeName typeName;
    // False for shader inputs whose Sdr definition marks them as not connectable.
    bool sdrConnectable = true;
    pxr::UsdShadeInput input;
    pxr::UsdShadeOutput output;

    [[nodiscard]] bool IsInput() const { return isInput; }
    [[nodiscard]] bool IsAuthored() const { return isInput ? static_cast<bool>(input) : static_cast<bool>(output); }
    [[nodiscard]] bool HasConnectedSource() const;
    [[nodiscard]] pxr::UsdAttribute GetAttr() const { return isInput ? input.GetAttr() : output.GetAttr(); }
    [[nodiscard]] pxr::UsdPrim GetPrim() const { return connectable.GetPrim(); }
    [[nodiscard]] std::string GetDisplayName() const;
    // Authors the attribute if it is only declared. Returns false if it could not be created.
    bool Create();
  };
  // The end of a link that receives the connection and the end it reads from.
  struct ShadingConnection {
    ShadingPort receiver;
    ShadingPort source;
  };

  [[nodiscard]] std::optional<ShadingPort> _ResolvePort(const render::graph::GraphPortRef& port) const;
  // Works out which port receives the connection from the port kinds (not the drag direction) and checks
  // that USD allows it. On failure returns nullopt and sets `reason`.
  [[nodiscard]] std::optional<ShadingConnection> _ResolveConnection(const render::graph::GraphPortRef& from,
                                                                    const render::graph::GraphPortRef& to,
                                                                    std::string& reason) const;
  // Runs `change` as one undoable step. Returns true if it modified the stage.
  bool _RecordEdit(std::string label, const std::function<bool()>& change);
  // Header "Import" button: asks for a MaterialX file, references it into the stage and binds its material
  // to the selected mesh.
  void _ImportMaterialX();
  // Imports the MaterialX file at `path` and binds it to the mesh at `meshPath`.
  void _ImportMaterialXFile(const pxr::SdfPath& meshPath, const std::string& path);
  // Places the import button at the right end of the header. Returns false when the panel is too narrow
  // to show it next to the panel-type dropdown.
  bool _LayoutImportButton();

  void _AddConnectable(render::graph::GraphModel& model,
                       const pxr::UsdShadeConnectableAPI& connectable,
                       std::unordered_set<std::string>& visited);
  void _AddPorts(render::graph::GraphNode& node, const pxr::UsdShadeConnectableAPI& connectable);
  // A material or node graph is shown as its boundary: an inputs node whose sockets feed its contents and
  // an outputs node whose sockets receive from them, so every link reads output -> input.
  void _AddBoundaryNodes(render::graph::GraphModel& model, const pxr::UsdShadeConnectableAPI& container);
  void _AddConnections(render::graph::GraphModel& model,
                       const pxr::UsdShadeConnectableAPI& connectable,
                       std::unordered_set<std::string>& visited);
  void _ApplyUsdUiHints(render::graph::GraphNode& node, const pxr::UsdPrim& prim) const;
  [[nodiscard]] pxr::SdfPath _CurrentSelectedPath() const;
  [[nodiscard]] static std::string _InputPortId(const pxr::TfToken& baseName);
  [[nodiscard]] static std::string _OutputPortId(const pxr::TfToken& baseName);

  pxr::SdfPath _lastSelectedPath;
  // Positions of moved inputs-boundary nodes. usdUI has one position per prim, which the outputs boundary
  // uses, so these are kept for the session only.
  std::unordered_map<std::string, render::graph::GraphPoint> _sessionPositions;
  std::string _emptyMessage = "No selected object";
  Button _importButton;
  // Drops the callbacks of a file dialog still open when this object is destroyed.
  FileDialogOwner _fileDialogs;
};

}  // namespace wolfi::ui
