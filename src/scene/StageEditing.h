#pragma once

#include <pxr/usd/sdf/path.h>
#include <pxr/usd/usd/stage.h>

#include <string>

namespace wolfi::scene {

// Returns `parentPath`/<baseName> (made a valid identifier; "Imported" if empty), with a numeric
// suffix appended if a prim already exists at that path.
[[nodiscard]] pxr::SdfPath MakeUniqueChildPath(const pxr::UsdStageRefPtr& stage,
                                               const pxr::SdfPath& parentPath,
                                               const std::string& baseName);

// References the USD file at `path` into `stage` under a new Xform /World/<FileName>
// (made unique with a numeric suffix). /World is created if it does not exist. The new prim
// carries a correction transform so the content is Y-up regardless of /World's own transform.
// Returns the path of the created prim, or an empty path on failure.
[[nodiscard]] pxr::SdfPath ImportIntoStage(const pxr::UsdStageRefPtr& stage, const std::string& path);

// Removes the given prims from the stage. Prim specs authored in the current edit
// target are deleted; prims that still exist afterwards (because they are defined in
// weaker layers, references or payloads) are deactivated instead. Paths nested below
// another path in the list are skipped. Returns the number of prims removed.
size_t DeleteStagePrims(const pxr::UsdStageRefPtr& stage, const pxr::SdfPathVector& paths);

}  // namespace wolfi::scene
