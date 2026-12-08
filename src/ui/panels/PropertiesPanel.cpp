#include "ui/panels/PropertiesPanel.h"

#include "logging/Logger.h"
#include "scene/StageSelection.h"
#include "ui/elements/button/Checkbox.h"

#include <pxr/usd/sdf/layer.h>
#include <pxr/usd/usd/prim.h>
#include <pxr/usd/usd/primRange.h>
#include <pxr/usd/usd/stage.h>

#include <GLFW/glfw3.h>

#include <algorithm>

namespace wolfi::ui {

namespace {

constexpr float kRowHeight = 22.0f;
constexpr float kIndent = 14.0f;
constexpr float kLeftPad = 12.0f;
constexpr float kToggleW = 14.0f;
constexpr float kToggleGap = 4.0f;
constexpr float kScrollSpeed = 20.0f;
constexpr float kTextSize = 13.0f;
constexpr float kTypeSize = 12.0f;
constexpr float kEnableColumnWidth = 64.0f;
constexpr float kColumnGap = 6.0f;

constexpr render::Color kTextColor{0.88f, 0.90f, 0.93f, 1.0f};
constexpr render::Color kTypeColor{0.50f, 0.58f, 0.70f, 1.0f};
constexpr render::Color kToggleColor{0.65f, 0.72f, 0.85f, 1.0f};
constexpr render::Color kHoverColor{0.18f, 0.22f, 0.30f, 1.0f};
constexpr render::Color kSelectedColor{0.26f, 0.34f, 0.48f, 1.0f};
constexpr render::Color kDimText{0.45f, 0.50f, 0.58f, 1.0f};
constexpr render::Color kSearchMatchColor{0.22f, 0.32f, 0.22f, 1.0f};
constexpr render::Color kSearchActiveColor{0.30f, 0.46f, 0.28f, 1.0f};
constexpr render::Color kColumnHeaderColor{0.15f, 0.18f, 0.23f, 1.0f};
constexpr render::Color kColumnDividerColor{0.28f, 0.33f, 0.42f, 1.0f};

float EnableColumnStart(float width)
{
  return std::max(0.0f, width - kEnableColumnWidth);
}

float PrimToggleX(int depth, float labelRight)
{
  const float maxToggleX = std::max(kLeftPad, labelRight - kToggleW - kToggleGap - 3.0f * kTextSize);
  return std::min(kLeftPad + static_cast<float>(depth) * kIndent, maxToggleX);
}

Checkbox MakeEnableCheckbox(float panelWidth, float rowY, bool active)
{
  Checkbox checkbox;
  const Bounds box = checkbox.GetBoxBounds();
  checkbox.SetBounds({
      (EnableColumnStart(panelWidth) + panelWidth - box.width) * 0.5f,
      rowY + (kRowHeight - box.height) * 0.5f,
      box.width,
      box.height,
  });
  checkbox.checked = active;
  return checkbox;
}

std::string FitLabel(const std::string& text, float width, float pixelSize)
{
  // Allow up to one em per character so wide glyphs stay clear of the column.
  if (width <= 0.0f) {
    return {};
  }
  const size_t maxChars = static_cast<size_t>(width / pixelSize);
  if (text.size() <= maxChars || maxChars <= 3) {
    return text.substr(0, maxChars);
  }
  return text.substr(0, maxChars - 3) + "...";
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
  _visibleRows.clear();
  _lastSelectedPath = pxr::SdfPath();
  _scrollY = 0.0f;
  _dirty = true;
}

// ---------------------------------------------------------------------------
// Tree building
// ---------------------------------------------------------------------------

void PropertiesPanel::_AppendPrimRows(const pxr::UsdPrim& prim, int depth)
{
  const auto children = prim.GetAllChildren();
  const bool hasChildren = children.begin() != children.end();

  _visibleRows.push_back({
      prim.GetPath(),
      prim.GetName().GetString(),
      prim.GetTypeName().GetString(),
      depth,
      hasChildren,
      prim.IsActive(),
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
    for (const pxr::UsdPrim& child : _stage->GetPseudoRoot().GetAllChildren()) {
      _AppendPrimRows(child, 0);
    }
  }
  _dirty = false;
}

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

float PropertiesPanel::_RowTop(int index) const
{
  return _ContentStart() + static_cast<float>(index) * kRowHeight - _scrollY;
}

int PropertiesPanel::_RowAt(float localY) const
{
  const float contentStart = _ContentStart();
  if (localY < contentStart || localY >= GetContentHeight())
    return -1;
  const float relY = localY - contentStart + _scrollY;
  const int idx = static_cast<int>(relY / kRowHeight);
  if (idx >= static_cast<int>(_visibleRows.size()))
    return -1;
  return idx;
}

float PropertiesPanel::_MaxScroll() const
{
  const float totalHeight = static_cast<float>(_visibleRows.size()) * kRowHeight;
  const float visibleHeight = std::max(0.0f, GetContentHeight() - _ContentStart());
  return std::max(0.0f, totalHeight - visibleHeight);
}

void PropertiesPanel::_SyncSelectedPrimFromStage()
{
  _selectedPaths = scene::GetStageSelectedPrimPaths(_stage);
  const pxr::SdfPath selectedPath = _selectedPaths.empty() ? pxr::SdfPath() : _selectedPaths.front();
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
  return GetContentTop() + kRowHeight;
}

// ---------------------------------------------------------------------------
// Search
// ---------------------------------------------------------------------------

void PropertiesPanel::CollectSearchCandidates(std::vector<functions::SearchCandidate>& out)
{
  if (!_stage) {
    return;
  }

  for (const pxr::UsdPrim& prim : _stage->TraverseAll()) {
    out.push_back(functions::SearchCandidate{prim.GetPath().GetString(), prim.GetName().GetString()});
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

  if (_dirty) {
    _RebuildVisibleRows();
  }
  _scrollY = std::min(_scrollY, _MaxScroll());

  const float contentWidth = GetContentWidth();
  const float contentHeight = GetContentHeight();
  const float contentStart = _ContentStart();
  const float columnX = EnableColumnStart(contentWidth);
  const float labelRight = columnX - kColumnGap;

  if (!_stage || _visibleRows.empty()) {
    const char* msg = !_stage ? "No stage loaded" : "Empty stage";
    DrawText(msg, kLeftPad, contentStart + 8.0f, kTextSize, kDimText);
  }
  else {
    const int hoveredRow = _RowAt(GetCursorLocalY());
    const int rowCount = static_cast<int>(_visibleRows.size());

    // Start at the first row that reaches into the content area, so large trees skip the rows above it.
    const int firstRow = std::min(static_cast<int>(std::max(0.0f, _scrollY) / kRowHeight), rowCount);
    for (int i = firstRow; i < rowCount; ++i) {
      const PrimRow& row = _visibleRows[static_cast<size_t>(i)];
      const float rowY = _RowTop(i);

      // Guards against rounding at the first row.
      if (rowY + kRowHeight <= contentStart)
        continue;
      // Stop once we're below the panel.
      if (rowY >= contentHeight)
        break;

      const float toggleX = PrimToggleX(row.depth, labelRight);
      const float nameX = toggleX + kToggleW + kToggleGap;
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

      Checkbox checkbox = MakeEnableCheckbox(contentWidth, rowY, row.active);
      if (checkbox.GetBounds().x >= 0.0f) {
        if (i == hoveredRow) {
          checkbox.OnCursorPos(GetCursorLocalX(), GetCursorLocalY());
        }
        checkbox.Draw(*this);
      }

      // Text renders above all rectangles, so skip labels clipped by the fixed header.
      if (textY < contentStart) {
        continue;
      }

      if (row.hasChildren && toggleX + kTextSize <= labelRight) {
        const auto it = _expandedPaths.find(pathString);
        const bool expanded = (it != _expandedPaths.end()) ? it->second : (row.depth == 0);
        DrawText(expanded ? "v" : ">", toggleX, textY, kTextSize, kToggleColor);
      }

      const std::string name = FitLabel(row.displayName, labelRight - nameX, kTextSize);
      if (!name.empty()) {
        DrawText(name, nameX, textY, kTextSize, kTextColor);
      }
      if (!row.typeName.empty() && name == row.displayName) {
        constexpr float kCharWidth = 7.0f;
        const float typeX = nameX + static_cast<float>(name.size()) * kCharWidth + 8.0f;
        const std::string type = FitLabel(row.typeName, labelRight - typeX, kTypeSize);
        if (!type.empty()) {
          DrawText(type, typeX, rowY + (kRowHeight - kTypeSize) * 0.5f, kTypeSize, kTypeColor);
        }
      }
    }
  }

  const float columnHeaderY = GetContentTop();
  Draw(0.0f, columnHeaderY, contentWidth, kRowHeight, kColumnHeaderColor);
  Draw(0.0f, contentStart - 1.0f, contentWidth, 1.0f, kColumnDividerColor);
  if (columnX > 0.0f && contentHeight > columnHeaderY) {
    Draw(columnX, columnHeaderY, 1.0f, contentHeight - columnHeaderY, kColumnDividerColor);
  }
  constexpr float kEnableLabelWidth = 36.0f;
  if (contentWidth >= kEnableLabelWidth) {
    const float labelX = (columnX + contentWidth - kEnableLabelWidth) * 0.5f;
    DrawText("Enable", labelX, columnHeaderY + (kRowHeight - kTextSize) * 0.5f, kTextSize, kTextColor);
  }

  // The panel dropdown can extend over the column header and rows.
  DrawHeaderDropdown();
}

// ---------------------------------------------------------------------------
// Input
// ---------------------------------------------------------------------------

void PropertiesPanel::_TogglePrimActive(const pxr::SdfPath& path)
{
  const pxr::UsdPrim prim = _stage ? _stage->GetPrimAtPath(path) : pxr::UsdPrim();
  if (!prim) {
    return;
  }

  const bool active = !prim.IsActive();
  const std::string action = active ? "Enable Prim" : "Disable Prim";
  const pxr::SdfLayerHandle layer = _stage->GetEditTarget().GetLayer();
  if (!layer || !layer->PermissionToEdit()) {
    logging::Logger::Warning(action + ": edit layer is read-only for " + path.GetString());
    return;
  }

  // Capture selection while descendants of an active prim still resolve on the stage.
  pxr::SdfPathVector selection;
  if (!active) {
    selection = scene::GetStageSelectedPrimPaths(_stage);
  }
  const auto change = [&] { return prim.SetActive(active); };
  const bool authored = _clipboard ? _clipboard->Record(action, change) : change();
  if (!authored) {
    logging::Logger::Warning(action + ": failed to edit " + path.GetString());
    return;
  }

  if (prim.IsActive() != active) {
    logging::Logger::Warning(action + ": composed active state did not change for " + path.GetString());
  }
  else if (!active &&
           std::erase_if(selection, [&](const pxr::SdfPath& selected) { return selected.HasPrefix(path); }) > 0)
  {
    scene::SetStageSelectedPrimPaths(_stage, selection);
    _lastSelectedPath = selection.empty() ? pxr::SdfPath() : selection.front();
  }

  OnStageContentsChanged();
  NotifyStageEdited();
}

bool PropertiesPanel::OnMouseButton(int button, int action, int mods)
{
  if (HandleHeaderMouseButton(button, action, mods)) {
    return true;
  }

  if (button != GLFW_MOUSE_BUTTON_LEFT || action != GLFW_PRESS)
    return false;

  const float width = GetContentWidth();
  const int idx = _RowAt(GetCursorLocalY());
  if (idx < 0 || GetCursorLocalX() < 0.0f || GetCursorLocalX() >= width)
    return false;

  const PrimRow& row = _visibleRows[static_cast<size_t>(idx)];
  const float columnX = EnableColumnStart(width);
  if (GetCursorLocalX() >= columnX) {
    const Checkbox checkbox = MakeEnableCheckbox(width, _RowTop(idx), row.active);
    if (checkbox.GetBounds().x >= 0.0f && checkbox.Contains(GetCursorLocalX(), GetCursorLocalY())) {
      _TogglePrimActive(row.path);
    }
    return true;
  }

  const float labelRight = columnX - kColumnGap;
  const float toggleX = PrimToggleX(row.depth, labelRight);
  const float textY = _RowTop(idx) + (kRowHeight - kTextSize) * 0.5f;
  const bool onToggle = row.hasChildren && textY >= _ContentStart() && toggleX + kTextSize <= labelRight &&
                        GetCursorLocalX() >= toggleX && GetCursorLocalX() <= toggleX + kToggleW + kToggleGap;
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
