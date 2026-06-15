#include "scene/StageLoader.h"

#include <pxr/usd/usdGeom/metrics.h>
#include <pxr/usd/usdGeom/tokens.h>
#include <pxr/usd/usdGeom/xform.h>
#include <pxr/usd/usdGeom/xformOp.h>

#include <filesystem>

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

void ReferencePrimAtPath(const pxr::UsdStageRefPtr& targetStage,
                         const pxr::SdfPath& targetPath,
                         const std::string& identifier,
                         const pxr::SdfPath& sourcePath)
{
  pxr::UsdPrim targetPrim = targetStage->OverridePrim(targetPath);
  targetPrim.GetReferences().AddReference(identifier, sourcePath);
}

}  // namespace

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

  pxr::UsdGeomSetStageUpAxis(editorStage, pxr::UsdGeomTokens->y);

  const pxr::SdfPath worldPath("/World");
  pxr::UsdGeomXform world = pxr::UsdGeomXform::Define(editorStage, worldPath);
  editorStage->SetDefaultPrim(world.GetPrim());

  if (pxr::UsdGeomGetStageUpAxis(sourceStage) == pxr::UsdGeomTokens->z) {
    world.AddRotateXOp(pxr::UsdGeomXformOp::PrecisionDouble).Set(-90.0);
  }

  const std::string identifier = MakeReferenceIdentifier(path);
  const pxr::UsdPrim defaultPrim = sourceStage->GetDefaultPrim();
  if (defaultPrim.IsValid()) {
    ReferencePrimAtPath(editorStage, worldPath.AppendChild(pxr::TfToken("Content")), identifier, defaultPrim.GetPath());
    return editorStage;
  }

  for (const pxr::UsdPrim& prim : sourceStage->GetPseudoRoot().GetChildren()) {
    if (!prim.IsValid()) {
      continue;
    }
    ReferencePrimAtPath(editorStage, worldPath.AppendChild(prim.GetName()), identifier, prim.GetPath());
  }

  return editorStage;
}

}  // namespace wolfi::scene
