#include "ui/panels/PropertiesPanel.h"

#include "scene/StageSelection.h"

#include <pxr/usd/usd/prim.h>
#include <pxr/usd/usd/primRange.h>
#include <pxr/usd/usd/stage.h>
#include <pxr/usd/usdGeom/scope.h>
#include <pxr/usd/usdShade/material.h>

#include <GLFW/glfw3.h>

#include <algorithm>

namespace wolfi::ui {

namespace {

constexpr float kRowHeight = 22.0f;
constexpr float kIndent = 14.0f;
constexpr float kLeftPad = 12.0f;
constexpr float kToggleW = 14.0f;
constexpr float kScrollSpeed = 20.0f;
constexpr float kTextSize = 13.0f;
constexpr float kTypeSize = 12.0f;

constexpr render::Color kTextColor{0.88f, 0.90f, 0.93f, 1.0f};
constexpr render::Color kTypeColor{0.50f, 0.58f, 0.70f, 1.0f};
constexpr render::Color kToggleColor{0.65f, 0.72f, 0.85f, 1.0f};
constexpr render::Color kHoverColor{0.18f, 0.22f, 0.30f, 1.0f};
constexpr render::Color kSelectedColor{0.26f, 0.34f, 0.48f, 1.0f};
constexpr render::Color kDimText{0.45f, 0.50f, 0.58f, 1.0f};
constexpr render::Color kSearchMatchColor{0.22f, 0.32f, 0.22f, 1.0f};
constexpr render::Color kSearchActiveColor{0.30f, 0.46f, 0.28f, 1.0f};

// Material data is inspected exclusively in the MaterialGraphPanel, so the
// properties tree hides Material prims (with their shader subtrees) as well as
// Scopes whose entire contents are hidden material data (e.g. "/Looks").
bool IsHiddenMaterialPrim(const pxr::UsdPrim& prim)
{
  if (prim.IsA<pxr::UsdShadeMaterial>()) {
    return true;
  }
  if (!prim.IsA<pxr::UsdGeomScope>()) {
    return false;
  }

  bool hasChildren = false;
  for (const pxr::UsdPrim& child : prim.GetChildren()) {
    hasChildren = true;
    if (!IsHiddenMaterialPrim(child)) {
      return false;
    }
  }
  // Empty scopes stay visible; only scopes that contain nothing but materials are hidden.
  return hasChildren;
}

}  // namespace

// ---------------------------------------------------------------------------
// Stage change
// ---------------------------------------------------------------------------

void PropertiesPanel::OnStageContentsChanged()
{
  _dirty = true;
  InvalidateSearchResults();
}

void PropertiesPanel::SetStage(pxr::UsdStageRefPtr stage)
{
  if (_stage == stage) {
    return;
  }

  Panel::SetStage(stage);
  _expandedPaths.clear();
  _lastSelectedPath = pxr::SdfPath();
  _scrollY = 0.0f;
  _dirty = true;
}

// ---------------------------------------------------------------------------
// Tree building
// ---------------------------------------------------------------------------

void PropertiesPanel::_AppendPrimRows(const pxr::UsdPrim& prim, int depth)
{
  std::vector<pxr::UsdPrim> children;
  for (const pxr::UsdPrim& child : prim.GetChildren()) {
    if (!IsHiddenMaterialPrim(child)) {
      children.push_back(child);
    }
  }
  const bool hasChildren = !children.empty();

  _visibleRows.push_back({
      prim.GetPath(),
      prim.GetName().GetString(),
      prim.GetTypeName().GetString(),
      depth,
      hasChildren,
  });

  if (hasChildren) {
    const std::string pathStr = prim.GetPath().GetString();
    const auto it = _expandedPaths.find(pathStr);
    // Default: top-level prims start expanded, deeper levels start collapsed.
    const bool expanded = (it != _expandedPaths.end()) ? it->second : (depth == 0);
    if (expanded) {
      for (const pxr::UsdPrim& child : children) {
        _AppendPrimRows(child, depth + 1);
      }
    }
  }
}

void PropertiesPanel::_RebuildVisibleRows()
{
  _visibleRows.clear();
  if (_stage) {
    for (const pxr::UsdPrim& child : _stage->GetPseudoRoot().GetChildren()) {
      if (IsHiddenMaterialPrim(child)) {
        continue;
      }
      _AppendPrimRows(child, 0);
    }
  }
  _dirty = false;
}

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

int PropertiesPanel::_RowAt(float localY) const
{
  const float contentStart = _ContentStart();
  const float relY = localY - contentStart + _scrollY;
  if (relY < 0.0f)
    return -1;
  const int idx = static_cast<int>(relY / kRowHeight);
  if (idx >= static_cast<int>(_visibleRows.size()))
    return -1;
  return idx;
}

float PropertiesPanel::_MaxScroll() const
{
  const float contentStart = _ContentStart();
  const float totalHeight = static_cast<float>(_visibleRows.size()) * kRowHeight;
  const float visibleHeight = GetContentHeight() - contentStart;
  return std::max(0.0f, totalHeight - visibleHeight);
}

void PropertiesPanel::_SyncSelectedPrimFromStage()
{
  _selectedPaths = scene::GetStageSelectedPrimPaths(_stage);
  const pxr::SdfPath selectedPath = scene::GetStageSelectedPrimPath(_stage);
  if (selectedPath == _lastSelectedPath) {
    return;
  }

  _lastSelectedPath = selectedPath;
  if (!_lastSelectedPath.IsEmpty()) {
    _ExpandAncestors(_lastSelectedPath);
    _RebuildVisibleRows();
    _ScrollToPath(_lastSelectedPath);
  }
}

void PropertiesPanel::_ExpandAncestors(const pxr::SdfPath& path)
{
  for (pxr::SdfPath parent = path.GetParentPath(); !parent.IsEmpty() && parent != pxr::SdfPath::AbsoluteRootPath();
       parent = parent.GetParentPath()) {
    _expandedPaths[parent.GetString()] = true;
  }
  _dirty = true;
}

void PropertiesPanel::_ScrollToPath(const pxr::SdfPath& path)
{
  for (size_t index = 0; index < _visibleRows.size(); ++index) {
    if (_visibleRows[index].path != path) {
      continue;
    }

    const float contentStart = _ContentStart();
    const float rowTop = static_cast<float>(index) * kRowHeight;
    const float rowBottom = rowTop + kRowHeight;
    const float visibleTop = _scrollY;
    const float visibleBottom = _scrollY + GetContentHeight() - contentStart;
    if (rowTop < visibleTop) {
      _scrollY = rowTop;
    }
    else if (rowBottom > visibleBottom) {
      _scrollY = rowBottom - (GetContentHeight() - contentStart);
    }
    _scrollY = std::max(0.0f, std::min(_scrollY, _MaxScroll()));
    return;
  }
}

float PropertiesPanel::_ContentStart() const
{
  return GetContentTop() + 4.0f;
}

// ---------------------------------------------------------------------------
// Search
// ---------------------------------------------------------------------------

void PropertiesPanel::CollectSearchCandidates(std::vector<functions::SearchCandidate>& out)
{
  if (!_stage) {
    return;
  }

  // Search every prim, not only the visible rows, so collapsed prims can be found too.
  // Material subtrees are skipped since they are never shown in this panel.
  pxr::UsdPrimRange range = _stage->Traverse();
  for (auto it = range.begin(); it != range.end(); ++it) {
    if (IsHiddenMaterialPrim(*it)) {
      it.PruneChildren();
      continue;
    }
    out.push_back(functions::SearchCandidate{it->GetPath().GetString(), it->GetName().GetString()});
  }
}

void PropertiesPanel::RevealSearchMatch(const std::string& id)
{
  const pxr::SdfPath path(id);
  if (path.IsEmpty()) {
    return;
  }

  _ExpandAncestors(path);
  _RebuildVisibleRows();
  _ScrollToPath(path);
}

// ---------------------------------------------------------------------------
// Draw
// ---------------------------------------------------------------------------

void PropertiesPanel::Draw()
{
  Panel::Draw();
  _SyncSelectedPrimFromStage();

  if (_dirty)
    _RebuildVisibleRows();

  const float contentWidth = GetContentWidth();
  const float contentHeight = GetContentHeight();
  const float contentStart = _ContentStart();

  if (!_stage || _visibleRows.empty()) {
    const char* msg = !_stage ? "No stage loaded" : "Empty stage";
    DrawText(msg, kLeftPad, contentStart + 8.0f, kTextSize, kDimText);
  }
  else {
    const int hoveredRow = _RowAt(_hoverY);
    const int rowCount = static_cast<int>(_visibleRows.size());

    for (int i = 0; i < rowCount; ++i) {
      const PrimRow& row = _visibleRows[static_cast<size_t>(i)];
      const float rowY = contentStart + static_cast<float>(i) * kRowHeight - _scrollY;

      // Skip rows that are entirely above the content area.
      if (rowY + kRowHeight <= contentStart)
        continue;
      // Stop once we're below the panel.
      if (rowY >= contentHeight)
        break;

      const float toggleX = kLeftPad + static_cast<float>(row.depth) * kIndent;
      const float nameX = toggleX + kToggleW + 4.0f;
      const float textY = rowY + (kRowHeight - kTextSize) * 0.5f;

      // Row highlights: search matches, selection, hover.
      const std::string& pathString = row.path.GetString();
      if (IsActiveSearchMatch(pathString)) {
        Draw(0.0f, rowY, contentWidth, kRowHeight, kSearchActiveColor);
      }
      else if (IsSearchMatch(pathString)) {
        Draw(0.0f, rowY, contentWidth, kRowHeight, kSearchMatchColor);
      }
      if (std::find(_selectedPaths.begin(), _selectedPaths.end(), row.path) != _selectedPaths.end()) {
        Draw(0.0f, rowY, contentWidth, kRowHeight, kSelectedColor);
      }
      if (i == hoveredRow) {
        Draw(0.0f, rowY, contentWidth, kRowHeight, kHoverColor);
      }

      // Expand / collapse toggle.
      if (row.hasChildren) {
        const auto it = _expandedPaths.find(row.path.GetString());
        const bool expanded = (it != _expandedPaths.end()) ? it->second : (row.depth == 0);
        DrawText(expanded ? "v" : ">", toggleX, textY, kTextSize, kToggleColor);
      }

      // Prim display name.
      DrawText(row.displayName, nameX, textY, kTextSize, kTextColor);

      // Type name — positioned after the display name using a character-width estimate.
      if (!row.typeName.empty()) {
        constexpr float kCharWidth = 7.0f;
        const float typeX = nameX + static_cast<float>(row.displayName.size()) * kCharWidth + 8.0f;
        if (typeX + 20.0f < contentWidth) {
          DrawText(row.typeName, typeX, rowY + (kRowHeight - kTypeSize) * 0.5f, kTypeSize, kTypeColor);
        }
      }
    }
  }

  // Re-draw the header on top so scrolled content cannot appear over it.
  DrawHeader();
}

// ---------------------------------------------------------------------------
// Input
// ---------------------------------------------------------------------------

void PropertiesPanel::OnCursorPos(double x, double y)
{
  Panel::OnCursorPos(x, y);

  const float scale = std::max(GetContentScale(), 1.0f);
  _hoverX = (static_cast<float>(x) - static_cast<float>(_bounds.offset.x)) / scale;
  _hoverY = (static_cast<float>(y) - static_cast<float>(_bounds.offset.y)) / scale;
}

bool PropertiesPanel::OnMouseButton(int button, int action, int mods)
{
  if (HandleHeaderMouseButton(button, action, mods)) {
    return true;
  }

  if (button != GLFW_MOUSE_BUTTON_LEFT || action != GLFW_PRESS)
    return false;

  const int idx = _RowAt(_hoverY);
  if (idx < 0 || idx >= static_cast<int>(_visibleRows.size()))
    return false;

  const PrimRow& row = _visibleRows[static_cast<size_t>(idx)];

  // Clicks on the toggle column expand / collapse; clicks anywhere else on the row select the prim.
  const float toggleX = kLeftPad + static_cast<float>(row.depth) * kIndent;
  const bool onToggle = row.hasChildren && _hoverX >= toggleX && _hoverX <= toggleX + kToggleW + 4.0f;
  if (onToggle) {
    const std::string& pathStr = row.path.GetString();
    const auto it = _expandedPaths.find(pathStr);
    const bool currentlyExpanded = (it != _expandedPaths.end()) ? it->second : (row.depth == 0);
    _expandedPaths[pathStr] = !currentlyExpanded;
    _dirty = true;
    return true;
  }

  if ((mods & GLFW_MOD_CONTROL) != 0) {
    scene::ToggleStageSelectedPrimPath(_stage, row.path);
  }
  else {
    scene::SetStageSelectedPrimPath(_stage, row.path);
  }
  return true;
}

void PropertiesPanel::OnScroll(double yoffset)
{
  _scrollY -= static_cast<float>(yoffset) * kScrollSpeed;
  _scrollY = std::max(0.0f, std::min(_scrollY, _MaxScroll()));
}

}  // namespace wolfi::ui
