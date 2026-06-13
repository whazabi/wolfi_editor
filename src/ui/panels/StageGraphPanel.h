#pragma once

#include "ui/panels/GraphPanel.h"

#include <pxr/usd/sdf/path.h>
#include <pxr/usd/usd/prim.h>

namespace wolfi::ui {

class StageGraphPanel : public GraphPanel {
 public:
  StageGraphPanel();

  [[nodiscard]] PanelType GetPanelType() const override { return PanelType::StageGraph; }

 protected:
  void BuildGraphModel(render::graph::GraphModel& model) override;
  [[nodiscard]] std::string GetExternalSelectionId() const override;
  void OnGraphSelectionChanged(const std::string& nodeId) override;
  [[nodiscard]] const char* GetEmptyGraphMessage() const override;

 private:
  void _AppendPrim(render::graph::GraphModel& model, const pxr::UsdPrim& prim);
};

}  // namespace wolfi::ui
