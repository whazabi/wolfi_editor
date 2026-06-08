#include "ui/panels/PropertiesPanel.h"

#include <pxr/usd/usd/prim.h>
#include <pxr/usd/usd/stage.h>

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
constexpr render::Color kHeaderBg{0.15f, 0.18f, 0.23f, 1.0f};
constexpr render::Color kHeaderText{0.95f, 0.97f, 0.98f, 1.0f};
constexpr render::Color kBorderColor{0.28f, 0.33f, 0.42f, 1.0f};
constexpr render::Color kDimText{0.45f, 0.50f, 0.58f, 1.0f};

}  // namespace

// ---------------------------------------------------------------------------
// Stage change
// ---------------------------------------------------------------------------

void PropertiesPanel::SetStage(pxr::UsdStageRefPtr stage)
{
  Panel::SetStage(stage);
  _expandedPaths.clear();
  _scrollY = 0.0f;
  _dirty = true;
}

// ---------------------------------------------------------------------------
// Tree building
// ---------------------------------------------------------------------------

void PropertiesPanel::_AppendPrimRows(const pxr::UsdPrim& prim, int depth)
{
  const auto children = prim.GetChildren();
  const bool hasChildren = (children.begin() != children.end());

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
  const float contentStart = _header.size + 4.0f;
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
  const float contentStart = _header.size + 4.0f;
  const float totalHeight = static_cast<float>(_visibleRows.size()) * kRowHeight;
  const float visibleHeight = GetContentHeight() - contentStart;
  return std::max(0.0f, totalHeight - visibleHeight);
}

// ---------------------------------------------------------------------------
// Draw
// ---------------------------------------------------------------------------

void PropertiesPanel::Draw()
{
  Panel::Draw();

  if (_dirty)
    _RebuildVisibleRows();

  const float contentWidth = GetContentWidth();
  const float contentHeight = GetContentHeight();
  const float contentStart = _header.size + 4.0f;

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

      // Row hover highlight.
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
  const float border = 2.0f;
  Draw(0.0f, 0.0f, contentWidth, _header.size, kHeaderBg);
  DrawText(_header.label, 12.0f, 6.0f, 18.0f, kHeaderText);
  Draw(0.0f, 0.0f, contentWidth, border, kBorderColor);
  Draw(0.0f, 0.0f, border, _header.size, kBorderColor);
}

// ---------------------------------------------------------------------------
// Input
// ---------------------------------------------------------------------------

void PropertiesPanel::OnCursorPos(double x, double y)
{
  const float scale = std::max(GetContentScale(), 1.0f);
  _hoverX = (static_cast<float>(x) - static_cast<float>(_bounds.offset.x)) / scale;
  _hoverY = (static_cast<float>(y) - static_cast<float>(_bounds.offset.y)) / scale;
}

void PropertiesPanel::OnMouseButton(int button, int action)
{
  if (button != GLFW_MOUSE_BUTTON_LEFT || action != GLFW_PRESS)
    return;

  const int idx = _RowAt(_hoverY);
  if (idx < 0 || idx >= static_cast<int>(_visibleRows.size()))
    return;

  const PrimRow& row = _visibleRows[static_cast<size_t>(idx)];
  if (!row.hasChildren)
    return;

  // Only toggle when the click lands on the toggle column.
  const float toggleX = kLeftPad + static_cast<float>(row.depth) * kIndent;
  if (_hoverX < toggleX || _hoverX > toggleX + kToggleW + 4.0f)
    return;

  const std::string& pathStr = row.path.GetString();
  const auto it = _expandedPaths.find(pathStr);
  const bool currentlyExpanded = (it != _expandedPaths.end()) ? it->second : (row.depth == 0);
  _expandedPaths[pathStr] = !currentlyExpanded;
  _dirty = true;
}

void PropertiesPanel::OnScroll(double yoffset)
{
  _scrollY -= static_cast<float>(yoffset) * kScrollSpeed;
  _scrollY = std::max(0.0f, std::min(_scrollY, _MaxScroll()));
}

}  // namespace wolfi::ui
