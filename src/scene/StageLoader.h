#pragma once

#include <pxr/usd/usd/stage.h>

#include <string>

namespace wolfi::scene {

// Creates the editor's start-up stage: a Y-up in-memory stage with /World and a unit sphere.
[[nodiscard]] pxr::UsdStageRefPtr CreateDefaultStage();

// Creates a new in-memory editor stage that references the USD file at `path` under /World/Content.
// /World is rotated so Z-up content shows up Y-up in the viewport. Returns null on failure.
[[nodiscard]] pxr::UsdStageRefPtr OpenStageForYUpViewport(const std::string& path);

}  // namespace wolfi::scene
