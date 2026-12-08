#include "app/WorkspaceLayouts.h"

namespace wolfi::app {

ui::LayoutDesc MakeSceneLayout()
{
  using ui::LayoutDesc;
  using ui::PanelType;
  using ui::SplitDirection;

  return LayoutDesc::Split(SplitDirection::Horizontal,
                           0.8f,
                           LayoutDesc::Split(SplitDirection::Vertical,
                                             0.7f,
                                             LayoutDesc::Leaf(PanelType::Viewport),
                                             LayoutDesc::Leaf(PanelType::Properties)),
                           LayoutDesc::Leaf(PanelType::Playback));
}

}  // namespace wolfi::app
