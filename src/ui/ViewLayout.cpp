#include "ui/ViewLayout.h"

#include "ui/PanelFactory.h"

#include <array>
#include <utility>

namespace wolfi::ui {
namespace {

void BuildInto(View& view, const LayoutDesc& layout)
{
  if (layout.IsLeaf()) {
    view.SetPanel(CreatePanel(layout.panel));
    return;
  }

  const std::array<View*, 2> children = view.Split(layout.split, layout.ratio);
  if (children[0] == nullptr || children[1] == nullptr) {
    return;
  }
  BuildInto(*children[0], layout.children[0]);
  BuildInto(*children[1], layout.children[1]);
}

}  // namespace

LayoutDesc LayoutDesc::Leaf(PanelType panel)
{
  LayoutDesc layout;
  layout.panel = panel;
  return layout;
}

LayoutDesc LayoutDesc::Split(SplitDirection direction, float ratio, LayoutDesc first, LayoutDesc second)
{
  LayoutDesc layout;
  layout.split = direction;
  layout.ratio = ratio;
  layout.children.push_back(std::move(first));
  layout.children.push_back(std::move(second));
  return layout;
}

bool LayoutDesc::IsLeaf() const
{
  return split == SplitDirection::None || children.size() != 2;
}

View BuildViewTree(const LayoutDesc& layout)
{
  View root;
  BuildInto(root, layout);
  return root;
}

}  // namespace wolfi::ui
