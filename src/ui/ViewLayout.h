#pragma once

#include "ui/Panel.h"
#include "ui/View.h"

#include <vector>

namespace wolfi::ui {

// Describes a view tree independently of window size: either a leaf that shows one panel type, or a split
// into two child layouts. Workspaces use it to define their initial layout (and later to save and restore it).
struct LayoutDesc {
  // A leaf showing a panel of the given type.
  [[nodiscard]] static LayoutDesc Leaf(PanelType panel);
  // Horizontal puts first above second, Vertical puts first left of second. ratio is first's share (0..1).
  [[nodiscard]] static LayoutDesc Split(SplitDirection direction, float ratio, LayoutDesc first, LayoutDesc second);

  [[nodiscard]] bool IsLeaf() const;

  SplitDirection split = SplitDirection::None;
  float ratio = 0.5f;
  PanelType panel = PanelType::Base;  // Only used by leaves.
  std::vector<LayoutDesc> children;   // Exactly two for a split, empty for a leaf.
};

// Builds a fresh view tree with newly created panels. Call View::UpdateLayout() afterwards to give it bounds.
// A split without exactly two children is built as a leaf showing its panel type.
[[nodiscard]] View BuildViewTree(const LayoutDesc& layout);

}  // namespace wolfi::ui
