#pragma once

#include <pxr/usd/sdf/layer.h>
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

struct MaterialXImportResult {
  // The bound material, under /World/Looks/<FileName>.
  pxr::SdfPath material;
  // Number of materials in the file; the first one is bound.
  size_t materialCount = 0;
  // Material-bind GeomSubsets of the mesh that were rebound to the new material.
  size_t reboundSubsets = 0;
  // The previous MaterialX import that was replaced and removed (empty if none).
  pxr::SdfPath removedImport;
  std::string error;
};

// References the MaterialX document at `mtlxPath` (read through the usdMtlx file format) into `stage`
// under a new prim /World/Looks/<FileName> (made unique) and binds its first material to the mesh at
// `meshPath`, replacing its current material: the mesh and its material-bind GeomSubsets are bound to the
// new material, and a previous MaterialX import that is no longer bound anywhere is removed. Only
// UsdGeomMesh prims are supported. Returns false with `result.error` set on failure; the stage is then
// left unchanged.
bool ImportMaterialXAndBind(const pxr::UsdStageRefPtr& stage,
                            const std::string& mtlxPath,
                            const pxr::SdfPath& meshPath,
                            MaterialXImportResult& result);

// Removes the given prims from the stage. Prim specs authored in the current edit
// target are deleted; prims that still exist afterwards (because they are defined in
// weaker layers, references or payloads) are deactivated instead. Paths nested below
// another path in the list are skipped. Returns the number of prims removed.
size_t DeleteStagePrims(const pxr::UsdStageRefPtr& stage, const pxr::SdfPathVector& paths);

// Prims copied with CopyStagePrims: a standalone layer holding the flattened prims at their original paths.
struct CopiedPrims {
  pxr::SdfLayerRefPtr layer;
  // Paths of the copied prims in `layer` (nested selections are skipped).
  pxr::SdfPathVector paths;

  [[nodiscard]] bool IsEmpty() const
  {
    return layer == nullptr || paths.empty();
  }
};

// Copies the given prims with their subtrees, fully composed (content from references included), into a
// new layer that does not depend on the stage anymore. Paths nested below another path in the list are
// skipped. Returns an empty result if nothing could be copied.
[[nodiscard]] CopiedPrims CopyStagePrims(const pxr::UsdStageRefPtr& stage, const pxr::SdfPathVector& paths);

// Pastes the copied prims into the stage's edit target, each next to its original (same parent, so the
// same place in the scene) under a unique name, or under /World if that parent no longer exists.
// Returns the paths of the new prims.
pxr::SdfPathVector PasteStagePrims(const pxr::UsdStageRefPtr& stage, const CopiedPrims& copied);

}  // namespace wolfi::scene
