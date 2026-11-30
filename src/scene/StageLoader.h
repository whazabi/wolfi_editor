#pragma once

#include <pxr/usd/sdf/path.h>
#include <pxr/usd/usd/stage.h>

#include <string>

namespace wolfi::scene {

[[nodiscard]] pxr::UsdStageRefPtr OpenStageForYUpViewport(const std::string& path);

// References the USD file at `path` into `stage` under a new Xform /World/<FileName>
// (made unique with a numeric suffix). /World is created if it does not exist. The new prim
// carries a correction transform so the content is Y-up regardless of /World's own transform.
// Returns the path of the created prim, or an empty path on failure.
[[nodiscard]] pxr::SdfPath ImportIntoStage(const pxr::UsdStageRefPtr& stage, const std::string& path);

}  // namespace wolfi::scene
