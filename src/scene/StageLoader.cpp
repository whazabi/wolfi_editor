#include "scene/StageLoader.h"

#include <pxr/usd/usdGeom/metrics.h>
#include <pxr/usd/usdGeom/tokens.h>
#include <pxr/usd/usdGeom/xform.h>
#include <pxr/usd/usdGeom/xformOp.h>
#include <pxr/usd/sdf/layer.h>
#include <pxr/base/gf/matrix4d.h>
#include <pxr/base/gf/rotation.h>
#include <pxr/base/tf/stringUtils.h>
#include <pxr/usd/usdGeom/xformable.h>

#include <filesystem>
#include <string>

namespace wolfi::scene {
namespace {

std::string MakeReferenceIdentifier(const std::string& path)
{
  std::error_code error;
  const std::filesystem::path absolutePath = std::filesystem::absolute(path, error);
  if (error) {
    return std::filesystem::path(path).generic_string();
  }
  return absolutePath.generic_string();
}

// Adds references to the content of `sourceStage` below `parentPath`: the default prim if there is one,
// otherwise every root prim. The default prim is placed at `defaultPrimChildName`, or under its own name
// when that token is empty.
void ReferenceStageContent(const pxr::UsdStageRefPtr& sourceStage,
                           const pxr::UsdStageRefPtr& targetStage,
                           const pxr::SdfPath& parentPath,
                           const pxr::TfToken& defaultPrimChildName,
                           const std::string& identifier);

void ReferencePrimAtPath(const pxr::UsdStageRefPtr& targetStage,
                         const pxr::SdfPath& targetPath,
                         const std::string& identifier,
                         const pxr::SdfPath& sourcePath)
{
  pxr::UsdPrim targetPrim = targetStage->OverridePrim(targetPath);
  targetPrim.GetReferences().AddReference(identifier, sourcePath);
}

bool HasFramesPerSecondOpinion(const pxr::UsdStageRefPtr& stage)
{
  return stage && ((stage->GetSessionLayer() && stage->GetSessionLayer()->HasFramesPerSecond()) ||
                   (stage->GetRootLayer() && stage->GetRootLayer()->HasFramesPerSecond()));
}

bool HasTimeCodesPerSecondOpinion(const pxr::UsdStageRefPtr& stage)
{
  return stage && ((stage->GetSessionLayer() && stage->GetSessionLayer()->HasTimeCodesPerSecond()) ||
                   (stage->GetRootLayer() && stage->GetRootLayer()->HasTimeCodesPerSecond()));
}

void CopyTimelineMetadata(const pxr::UsdStageRefPtr& sourceStage, const pxr::UsdStageRefPtr& targetStage)
{
  if (!sourceStage || !targetStage) {
    return;
  }

  if (sourceStage->HasAuthoredTimeCodeRange()) {
    targetStage->SetStartTimeCode(sourceStage->GetStartTimeCode());
    targetStage->SetEndTimeCode(sourceStage->GetEndTimeCode());
  }

  if (HasFramesPerSecondOpinion(sourceStage)) {
    targetStage->SetFramesPerSecond(sourceStage->GetFramesPerSecond());
  }
  else {
    targetStage->SetFramesPerSecond(30.0);
  }

  if (HasTimeCodesPerSecondOpinion(sourceStage)) {
    targetStage->SetTimeCodesPerSecond(sourceStage->GetTimeCodesPerSecond());
  }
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

  for (const pxr::UsdPrim& prim : sourceStage->GetPseudoRoot().GetChildren()) {
    if (!prim.IsValid()) {
      continue;
    }
    ReferencePrimAtPath(targetStage, parentPath.AppendChild(prim.GetName()), identifier, prim.GetPath());
  }
}

pxr::SdfPath MakeUniqueChildPath(const pxr::UsdStageRefPtr& stage, const pxr::SdfPath& parentPath, const std::string& baseName)
{
  std::string name = pxr::TfMakeValidIdentifier(baseName.empty() ? std::string("Imported") : baseName);
  pxr::SdfPath candidate = parentPath.AppendChild(pxr::TfToken(name));
  for (int suffix = 1; stage->GetPrimAtPath(candidate).IsValid(); ++suffix) {
    candidate = parentPath.AppendChild(pxr::TfToken(name + "_" + std::to_string(suffix)));
  }
  return candidate;
}

}  // namespace

pxr::SdfPath ImportIntoStage(const pxr::UsdStageRefPtr& stage, const std::string& path)
{
  if (!stage) {
    return {};
  }

  pxr::UsdStageRefPtr sourceStage = pxr::UsdStage::Open(path);
  if (!sourceStage) {
    return {};
  }

  const pxr::SdfPath worldPath("/World");
  pxr::UsdPrim worldPrim = stage->GetPrimAtPath(worldPath);
  if (!worldPrim.IsValid()) {
    worldPrim = pxr::UsdGeomXform::Define(stage, worldPath).GetPrim();
    if (!stage->GetDefaultPrim().IsValid()) {
      stage->SetDefaultPrim(worldPrim);
    }
  }

  const std::string fileStem = std::filesystem::path(path).stem().string();
  const pxr::SdfPath importPath = MakeUniqueChildPath(stage, worldPath, fileStem);
  pxr::UsdGeomXform importXform = pxr::UsdGeomXform::Define(stage, importPath);
  if (!importXform) {
    return {};
  }

  // Bring the source content into the editor's Y-up space. /World may already carry a rotation
  // (OpenStageForYUpViewport rotates it for Z-up scenes), so compensate for it:
  // importLocal * worldLocal == upAxisCorrection  =>  importLocal = upAxisCorrection * worldLocal^-1
  pxr::GfMatrix4d upAxisCorrection(1.0);
  if (pxr::UsdGeomGetStageUpAxis(sourceStage) == pxr::UsdGeomTokens->z) {
    upAxisCorrection.SetRotate(pxr::GfRotation(pxr::GfVec3d::XAxis(), -90.0));
  }
  pxr::GfMatrix4d worldLocal(1.0);
  if (const pxr::UsdGeomXformable worldXformable(worldPrim); worldXformable) {
    bool resetsXformStack = false;
    worldXformable.GetLocalTransformation(&worldLocal, &resetsXformStack, pxr::UsdTimeCode::Default());
  }
  const pxr::GfMatrix4d importLocal = upAxisCorrection * worldLocal.GetInverse();
  if (!pxr::GfIsClose(importLocal, pxr::GfMatrix4d(1.0), 1e-9)) {
    importXform.MakeMatrixXform().Set(importLocal);
  }

  ReferenceStageContent(sourceStage, stage, importPath, pxr::TfToken(), MakeReferenceIdentifier(path));
  return importPath;
}

pxr::UsdStageRefPtr OpenStageForYUpViewport(const std::string& path)
{
  pxr::UsdStageRefPtr sourceStage = pxr::UsdStage::Open(path);
  if (!sourceStage) {
    return nullptr;
  }

  pxr::UsdStageRefPtr editorStage = pxr::UsdStage::CreateInMemory();
  if (!editorStage) {
    return nullptr;
  }

  CopyTimelineMetadata(sourceStage, editorStage);
  pxr::UsdGeomSetStageUpAxis(editorStage, pxr::UsdGeomTokens->y);

  const pxr::SdfPath worldPath("/World");
  pxr::UsdGeomXform world = pxr::UsdGeomXform::Define(editorStage, worldPath);
  editorStage->SetDefaultPrim(world.GetPrim());

  if (pxr::UsdGeomGetStageUpAxis(sourceStage) == pxr::UsdGeomTokens->z) {
    world.AddRotateXOp(pxr::UsdGeomXformOp::PrecisionDouble).Set(-90.0);
  }

  ReferenceStageContent(sourceStage, editorStage, worldPath, pxr::TfToken("Content"), MakeReferenceIdentifier(path));
  return editorStage;
}

}  // namespace wolfi::scene
