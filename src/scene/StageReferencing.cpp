#include "scene/StageReferencing.h"

#include <pxr/base/gf/rotation.h>
#include <pxr/usd/usd/prim.h>
#include <pxr/usd/usd/references.h>
#include <pxr/usd/usdGeom/metrics.h>
#include <pxr/usd/usdGeom/tokens.h>

#include <filesystem>
#include <system_error>

namespace wolfi::scene {
namespace {

void ReferencePrimAtPath(const pxr::UsdStageRefPtr& targetStage,
                         const pxr::SdfPath& targetPath,
                         const std::string& identifier,
                         const pxr::SdfPath& sourcePath)
{
  pxr::UsdPrim targetPrim = targetStage->OverridePrim(targetPath);
  targetPrim.GetReferences().AddReference(identifier, sourcePath);
}

}  // namespace

bool IsZUpStage(const pxr::UsdStageRefPtr& stage)
{
  return stage && pxr::UsdGeomGetStageUpAxis(stage) == pxr::UsdGeomTokens->z;
}

pxr::GfMatrix4d GetUpAxisCorrection(const pxr::UsdStageRefPtr& sourceStage)
{
  pxr::GfMatrix4d correction(1.0);
  if (IsZUpStage(sourceStage)) {
    correction.SetRotate(pxr::GfRotation(pxr::GfVec3d::XAxis(), kZUpToYUpRotateXDegrees));
  }
  return correction;
}

std::string MakeReferenceIdentifier(const std::string& path)
{
  std::error_code error;
  const std::filesystem::path absolutePath = std::filesystem::absolute(path, error);
  if (error) {
    return std::filesystem::path(path).generic_string();
  }
  return absolutePath.generic_string();
}

void ReferenceStageContent(const pxr::UsdStageRefPtr& sourceStage,
                           const pxr::UsdStageRefPtr& targetStage,
                           const pxr::SdfPath& parentPath,
                           const pxr::TfToken& defaultPrimChildName,
                           const std::string& identifier)
{
  const pxr::UsdPrim defaultPrim = sourceStage->GetDefaultPrim();
  if (defaultPrim.IsValid()) {
    const pxr::TfToken childName = defaultPrimChildName.IsEmpty() ? defaultPrim.GetName() : defaultPrimChildName;
    ReferencePrimAtPath(targetStage, parentPath.AppendChild(childName), identifier, defaultPrim.GetPath());
    return;
  }

  for (const pxr::UsdPrim& prim : sourceStage->GetPseudoRoot().GetAllChildren()) {
    // Inactive roots are also reported as unloaded and can be re-enabled in the editor.
    if (!prim.IsDefined() || prim.IsAbstract() || (prim.IsActive() && !prim.IsLoaded())) {
      continue;
    }
    ReferencePrimAtPath(targetStage, parentPath.AppendChild(prim.GetName()), identifier, prim.GetPath());
  }
}

}  // namespace wolfi::scene
