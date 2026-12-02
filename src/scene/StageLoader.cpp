#include "scene/StageLoader.h"

#include "scene/StageReferencing.h"

#include <pxr/usd/sdf/layer.h>
#include <pxr/usd/usdGeom/metrics.h>
#include <pxr/usd/usdGeom/sphere.h>
#include <pxr/usd/usdGeom/tokens.h>
#include <pxr/usd/usdGeom/xform.h>
#include <pxr/usd/usdGeom/xformOp.h>

#include <string>

namespace wolfi::scene {
namespace {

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

}  // namespace

pxr::UsdStageRefPtr CreateDefaultStage()
{
  pxr::UsdStageRefPtr stage = pxr::UsdStage::CreateInMemory();
  pxr::UsdGeomSetStageUpAxis(stage, pxr::UsdGeomTokens->y);
  pxr::UsdGeomXform::Define(stage, kWorldPath);
  pxr::UsdGeomSphere sphere = pxr::UsdGeomSphere::Define(stage, kWorldPath.AppendChild(pxr::TfToken("Sphere")));
  sphere.GetRadiusAttr().Set(1.0);
  return stage;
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

  pxr::UsdGeomXform world = pxr::UsdGeomXform::Define(editorStage, kWorldPath);
  editorStage->SetDefaultPrim(world.GetPrim());

  // Same correction as GetUpAxisCorrection, authored as a rotateX op so it stays readable/editable.
  if (IsZUpStage(sourceStage)) {
    world.AddRotateXOp(pxr::UsdGeomXformOp::PrecisionDouble).Set(kZUpToYUpRotateXDegrees);
  }

  ReferenceStageContent(sourceStage, editorStage, kWorldPath, pxr::TfToken("Content"), MakeReferenceIdentifier(path));
  return editorStage;
}

}  // namespace wolfi::scene
