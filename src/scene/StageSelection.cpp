#include "scene/StageSelection.h"

#include <pxr/base/vt/dictionary.h>
#include <pxr/usd/sdf/layer.h>
#include <pxr/usd/usd/prim.h>

#include <string>

namespace wolfi::scene {
namespace {

constexpr const char* kSelectedPrimPathKey = "wolfi:selectedPrimPath";

pxr::SdfLayerHandle GetSelectionLayer(const pxr::UsdStageRefPtr& stage)
{
  return stage != nullptr ? stage->GetSessionLayer() : pxr::SdfLayerHandle();
}

}  // namespace

void SetStageSelectedPrimPath(pxr::UsdStageRefPtr stage, const pxr::SdfPath& path)
{
  pxr::SdfLayerHandle layer = GetSelectionLayer(stage);
  if (layer == nullptr || path.IsEmpty()) {
    ClearStageSelectedPrimPath(std::move(stage));
    return;
  }

  pxr::VtDictionary customData = layer->GetCustomLayerData();
  customData[kSelectedPrimPathKey] = path.GetString();
  layer->SetCustomLayerData(customData);
}

pxr::SdfPath GetStageSelectedPrimPath(pxr::UsdStageRefPtr stage)
{
  pxr::SdfLayerHandle layer = GetSelectionLayer(stage);
  if (layer == nullptr) {
    return pxr::SdfPath();
  }

  const pxr::VtDictionary customData = layer->GetCustomLayerData();
  const auto it = customData.find(kSelectedPrimPathKey);
  if (it == customData.end()) {
    return pxr::SdfPath();
  }

  if (!it->second.IsHolding<std::string>()) {
    return pxr::SdfPath();
  }

  const std::string& pathString = it->second.UncheckedGet<std::string>();
  if (pathString.empty()) {
    return pxr::SdfPath();
  }

  const pxr::SdfPath path(pathString);
  if (path.IsEmpty() || stage == nullptr || !stage->GetPrimAtPath(path).IsValid()) {
    return pxr::SdfPath();
  }
  return path;
}

void ClearStageSelectedPrimPath(pxr::UsdStageRefPtr stage)
{
  pxr::SdfLayerHandle layer = GetSelectionLayer(stage);
  if (layer == nullptr) {
    return;
  }

  pxr::VtDictionary customData = layer->GetCustomLayerData();
  if (customData.erase(kSelectedPrimPathKey) > 0) {
    layer->SetCustomLayerData(customData);
  }
}

}  // namespace wolfi::scene
