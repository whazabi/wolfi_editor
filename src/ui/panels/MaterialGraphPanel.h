#pragma once

#include "render/graph/GraphModel.h"
#include "ui/panels/GraphPanel.h"

#include <pxr/usd/sdf/path.h>
#include <pxr/usd/usd/prim.h>
#include <pxr/usd/usdShade/connectableAPI.h>
#include <pxr/usd/usdShade/input.h>
#include <pxr/usd/usdShade/material.h>
#include <pxr/usd/usdShade/output.h>

#include <string>
#include <unordered_set>

namespace wolfi::ui {

class MaterialGraphPanel : public GraphPanel {
 public:
  MaterialGraphPanel();

  [[nodiscard]] PanelType GetPanelType() const override { return PanelType::MaterialGraph; }
  void SetStage(pxr::UsdStageRefPtr stage) override;
  void OnTick(double deltaSeconds) override;

 protected:
  void BuildGraphModel(render::graph::GraphModel& model) override;
  [[nodiscard]] const char* GetEmptyGraphMessage() const override;

 private:
  void _AddConnectable(render::graph::GraphModel& model,
                       const pxr::UsdShadeConnectableAPI& connectable,
                       std::unordered_set<std::string>& visited);
  void _AddPorts(render::graph::GraphNode& node, const pxr::UsdShadeConnectableAPI& connectable);
  void _AddConnections(render::graph::GraphModel& model,
                       const pxr::UsdShadeConnectableAPI& connectable,
                       std::unordered_set<std::string>& visited);
  void _ApplyUsdUiHints(render::graph::GraphNode& node, const pxr::UsdPrim& prim) const;
  [[nodiscard]] pxr::SdfPath _CurrentSelectedPath() const;
  [[nodiscard]] static std::string _InputPortId(const pxr::TfToken& baseName);
  [[nodiscard]] static std::string _OutputPortId(const pxr::TfToken& baseName);

  pxr::SdfPath _lastSelectedPath;
  std::string _emptyMessage = "No selected object";
};

}  // namespace wolfi::ui
