#include "scene/StageEditing.h"

#include "logging/Logger.h"
#include "scene/StageReferencing.h"

#include <pxr/base/gf/matrix4d.h>
#include <pxr/base/tf/stringUtils.h>
#include <pxr/usd/usd/prim.h>
#include <pxr/usd/usdGeom/xform.h>
#include <pxr/usd/usdGeom/xformable.h>

#include <algorithm>
#include <filesystem>
#include <string>

namespace wolfi::scene {

pxr::SdfPath MakeUniqueChildPath(const pxr::UsdStageRefPtr& stage, const pxr::SdfPath& parentPath, const std::string& baseName)
{
  std::string name = pxr::TfMakeValidIdentifier(baseName.empty() ? std::string("Imported") : baseName);
  pxr::SdfPath candidate = parentPath.AppendChild(pxr::TfToken(name));
  for (int suffix = 1; stage->GetPrimAtPath(candidate).IsValid(); ++suffix) {
    candidate = parentPath.AppendChild(pxr::TfToken(name + "_" + std::to_string(suffix)));
  }
  return candidate;
}

pxr::SdfPath ImportIntoStage(const pxr::UsdStageRefPtr& stage, const std::string& path)
{
  if (!stage) {
    return {};
  }

  pxr::UsdStageRefPtr sourceStage = pxr::UsdStage::Open(path);
  if (!sourceStage) {
    return {};
  }

  pxr::UsdPrim worldPrim = stage->GetPrimAtPath(kWorldPath);
  if (!worldPrim.IsValid()) {
    worldPrim = pxr::UsdGeomXform::Define(stage, kWorldPath).GetPrim();
    if (!stage->GetDefaultPrim().IsValid()) {
      stage->SetDefaultPrim(worldPrim);
    }
  }

  const std::string fileStem = std::filesystem::path(path).stem().string();
  const pxr::SdfPath importPath = MakeUniqueChildPath(stage, kWorldPath, fileStem);
  pxr::UsdGeomXform importXform = pxr::UsdGeomXform::Define(stage, importPath);
  if (!importXform) {
    return {};
  }

  // Bring the source content into the editor's Y-up space. /World may already carry a rotation
  // (OpenStageForYUpViewport rotates it for Z-up scenes), so compensate for it:
  // importLocal * worldLocal == upAxisCorrection  =>  importLocal = upAxisCorrection * worldLocal^-1
  pxr::GfMatrix4d worldLocal(1.0);
  if (const pxr::UsdGeomXformable worldXformable(worldPrim); worldXformable) {
    bool resetsXformStack = false;
    worldXformable.GetLocalTransformation(&worldLocal, &resetsXformStack, pxr::UsdTimeCode::Default());
  }
  const pxr::GfMatrix4d importLocal = GetUpAxisCorrection(sourceStage) * worldLocal.GetInverse();
  if (!pxr::GfIsClose(importLocal, pxr::GfMatrix4d(1.0), 1e-9)) {
    importXform.MakeMatrixXform().Set(importLocal);
  }

  ReferenceStageContent(sourceStage, stage, importPath, pxr::TfToken(), MakeReferenceIdentifier(path));
  return importPath;
}

size_t DeleteStagePrims(const pxr::UsdStageRefPtr& stage, const pxr::SdfPathVector& paths)
{
  if (stage == nullptr) {
    return 0;
  }

  // Drop invalid paths and anything already covered by a selected ancestor.
  pxr::SdfPathVector roots;
  for (const pxr::SdfPath& path : paths) {
    if (path.IsEmpty() || !path.IsPrimPath() || path == pxr::SdfPath::AbsoluteRootPath()) {
      continue;
    }
    const bool coveredByAncestor = std::any_of(paths.begin(), paths.end(), [&](const pxr::SdfPath& other) {
      return other != path && !other.IsEmpty() && path.HasPrefix(other);
    });
    if (!coveredByAncestor && std::find(roots.begin(), roots.end(), path) == roots.end()) {
      roots.push_back(path);
    }
  }

  size_t removed = 0;
  for (const pxr::SdfPath& path : roots) {
    if (!stage->GetPrimAtPath(path).IsValid()) {
      continue;
    }

    stage->RemovePrim(path);

    // Opinions from other layers/references keep the prim alive; deactivate it instead.
    if (pxr::UsdPrim remaining = stage->GetPrimAtPath(path); remaining.IsValid() && remaining.IsActive()) {
      remaining.SetActive(false);
    }

    wolfi::logging::Logger::Log("Delete: removed " + path.GetString());
    ++removed;
  }
  return removed;
}

}  // namespace wolfi::scene
