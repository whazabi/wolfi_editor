#include "ui/PanelFactory.h"

#include "ui/panels/LogPanel.h"
#include "ui/panels/MaterialGraphPanel.h"
#include "ui/panels/PlaybackPanel.h"
#include "ui/panels/PropertiesPanel.h"
#include "ui/panels/ScriptingPanel.h"
#include "ui/panels/StageGraphPanel.h"
#include "ui/panels/Viewport.h"

namespace wolfi::ui {

const std::vector<PanelTypeOption>& GetAvailablePanelTypes()
{
  static const std::vector<PanelTypeOption> kTypes = {
      {PanelType::Base, "Panel"},
      {PanelType::Viewport, "Viewport"},
      {PanelType::Log, "Log"},
      {PanelType::Properties, "Properties"},
      {PanelType::StageGraph, "Stage Graph"},
      {PanelType::MaterialGraph, "Material Graph"},
      {PanelType::Playback, "Playback"},
      {PanelType::Scripting, "Scripting"},
  };
  return kTypes;
}

std::unique_ptr<Panel> CreatePanel(PanelType type)
{
  switch (type) {
    case PanelType::Base:
      return std::make_unique<Panel>();
    case PanelType::Viewport:
      return std::make_unique<Viewport>();
    case PanelType::Log:
      return std::make_unique<LogPanel>();
    case PanelType::Properties:
      return std::make_unique<PropertiesPanel>();
    case PanelType::StageGraph:
      return std::make_unique<StageGraphPanel>();
    case PanelType::MaterialGraph:
      return std::make_unique<MaterialGraphPanel>();
    case PanelType::Playback:
      return std::make_unique<PlaybackPanel>();
    case PanelType::Scripting:
      return std::make_unique<ScriptingPanel>();
  }

  return nullptr;
}

}  // namespace wolfi::ui
