#pragma once

#include <pxr/usd/sdf/path.h>
#include <pxr/usd/usd/stage.h>

#include <vector>

namespace wolfi::scene {

void SetStageSelectedPrimPath(pxr::UsdStageRefPtr stage, const pxr::SdfPath& path);
void SetStageSelectedPrimPaths(pxr::UsdStageRefPtr stage, const pxr::SdfPathVector& paths);
[[nodiscard]] pxr::SdfPath GetStageSelectedPrimPath(pxr::UsdStageRefPtr stage);
[[nodiscard]] pxr::SdfPathVector GetStageSelectedPrimPaths(pxr::UsdStageRefPtr stage);
void AddStageSelectedPrimPath(pxr::UsdStageRefPtr stage, const pxr::SdfPath& path);
void ToggleStageSelectedPrimPath(pxr::UsdStageRefPtr stage, const pxr::SdfPath& path);
void ClearStageSelectedPrimPath(pxr::UsdStageRefPtr stage);
// Drops selected paths whose prim no longer exists or is inactive (e.g. after undo or delete).
void PruneStageSelection(pxr::UsdStageRefPtr stage);

}  // namespace wolfi::scene
