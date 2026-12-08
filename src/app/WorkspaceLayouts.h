#pragma once

#include "ui/ViewLayout.h"

namespace wolfi::app {

// Layout presets for workspaces. Each workspace starts from one of these; all work on the same scene.

// Scene composition: viewport with properties on the right, playback along the bottom.
[[nodiscard]] ui::LayoutDesc MakeSceneLayout();

}  // namespace wolfi::app
