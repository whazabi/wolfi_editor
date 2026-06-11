#pragma once

#include <pxr/usd/sdf/path.h>
#include <pxr/usd/usd/stage.h>

namespace wolfi::scene {

void SetStageSelectedPrimPath(pxr::UsdStageRefPtr stage, const pxr::SdfPath& path);
[[nodiscard]] pxr::SdfPath GetStageSelectedPrimPath(pxr::UsdStageRefPtr stage);
void ClearStageSelectedPrimPath(pxr::UsdStageRefPtr stage);

}  // namespace wolfi::scene
