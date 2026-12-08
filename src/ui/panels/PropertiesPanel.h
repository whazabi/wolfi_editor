#pragma once

#include "ui/Panel.h"

#include <pxr/usd/sdf/path.h>

#include <string>
#include <unordered_map>
#include <vector>

namespace wolfi::ui {

class PropertiesPanel : public Panel {
 public:
  PropertiesPanel()
  {
    _header.label = "Properties";
  }

  using Panel::Draw;  // bring base rect/command overloads into scope

  [[nodiscard]] PanelType GetPanelType() const override { return PanelType::Properties; }
  void SetStage(pxr::UsdStageRefPtr stage) override;
  void OnStageContentsChanged() override;
  void Draw() override;
  void OnCursorPos(double x, double y) override;
  bool OnMouseButton(int button, int action, int mods) override;
  void OnScroll(double yoffset) override;

 protected:
  void CollectSearchCandidates(std::vector<functions::SearchCandidate>& out) override;
  void RevealSearchMatch(const std::string& id) override;

 private:
  struct PrimRow {
    pxr::SdfPath path;
    std::string displayName;
    std::string typeName;
    int depth = 0;
    bool hasChildren = false;
    bool active = false;
  };

  void _AppendPrimRows(const pxr::UsdPrim& prim, int depth);
  void _RebuildVisibleRows();
  void _TogglePrimActive(const pxr::SdfPath& path);
  [[nodiscard]] float _RowTop(int index) const;
  [[nodiscard]] int _RowAt(float localY) const;
  [[nodiscard]] float _MaxScroll() const;
  void _SyncSelectedPrimFromStage();
  void _ExpandAncestors(const pxr::SdfPath& path);
  void _ScrollToPath(const pxr::SdfPath& path);
  [[nodiscard]] float _ContentStart() const;

  std::unordered_map<std::string, bool> _expandedPaths;
  std::vector<PrimRow> _visibleRows;
  pxr::SdfPath _lastSelectedPath;
  pxr::SdfPathVector _selectedPaths;
  float _scrollY = 0.0f;
  float _hoverX = -1.0f;
  float _hoverY = -1.0f;
  bool _dirty = true;
};

}  // namespace wolfi::ui
