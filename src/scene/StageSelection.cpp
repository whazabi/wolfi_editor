#include "scene/StageSelection.h"

#include <pxr/base/vt/dictionary.h>
#include <pxr/base/vt/array.h>
#include <pxr/usd/sdf/layer.h>
#include <pxr/usd/usd/prim.h>

#include <algorithm>
#include <string>

namespace wolfi::scene {
namespace {

constexpr const char* kSelectedPrimPathKey = "wolfi:selectedPrimPath";
constexpr const char* kSelectedPrimPathsKey = "wolfi:selectedPrimPaths";

pxr::SdfLayerHandle GetSelectionLayer(const pxr::UsdStageRefPtr& stage)
{
  return stage != nullptr ? stage->GetSessionLayer() : pxr::SdfLayerHandle();
}

}  // namespace

void SetStageSelectedPrimPath(pxr::UsdStageRefPtr stage, const pxr::SdfPath& path)
{
  SetStageSelectedPrimPaths(std::move(stage), path.IsEmpty() ? pxr::SdfPathVector() : pxr::SdfPathVector{path});
}

void SetStageSelectedPrimPaths(pxr::UsdStageRefPtr stage, const pxr::SdfPathVector& paths)
{
  pxr::SdfLayerHandle layer = GetSelectionLayer(stage);
  if (layer == nullptr || paths.empty()) {
    ClearStageSelectedPrimPath(std::move(stage));
    return;
  }

  pxr::SdfPathVector validPaths;
  validPaths.reserve(paths.size());
  for (const pxr::SdfPath& path : paths) {
    if (path.IsEmpty() || std::find(validPaths.begin(), validPaths.end(), path) != validPaths.end()) {
      continue;
    }
    if (stage != nullptr && stage->GetPrimAtPath(path).IsValid()) {
      validPaths.push_back(path);
    }
  }

  if (validPaths.empty()) {
    ClearStageSelectedPrimPath(std::move(stage));
    return;
  }

  pxr::VtArray<std::string> pathStrings;
  pathStrings.reserve(validPaths.size());
  for (const pxr::SdfPath& path : validPaths) {
    pathStrings.push_back(path.GetString());
  }

  pxr::VtDictionary customData = layer->GetCustomLayerData();
  customData[kSelectedPrimPathKey] = validPaths.front().GetString();
  customData[kSelectedPrimPathsKey] = pathStrings;
  layer->SetCustomLayerData(customData);
}

pxr::SdfPath GetStageSelectedPrimPath(pxr::UsdStageRefPtr stage)
{
  pxr::SdfPathVector paths = GetStageSelectedPrimPaths(std::move(stage));
  return paths.empty() ? pxr::SdfPath() : paths.front();
}

pxr::SdfPathVector GetStageSelectedPrimPaths(pxr::UsdStageRefPtr stage)
{
  pxr::SdfLayerHandle layer = GetSelectionLayer(stage);
  if (layer == nullptr) {
    return {};
  }

  const pxr::VtDictionary customData = layer->GetCustomLayerData();
  pxr::SdfPathVector paths;

  const auto pathsIt = customData.find(kSelectedPrimPathsKey);
  if (pathsIt != customData.end() && pathsIt->second.IsHolding<pxr::VtArray<std::string>>()) {
    const pxr::VtArray<std::string>& pathStrings = pathsIt->second.UncheckedGet<pxr::VtArray<std::string>>();
    paths.reserve(pathStrings.size());
    for (const std::string& pathString : pathStrings) {
      const pxr::SdfPath path(pathString);
      if (!path.IsEmpty() && stage != nullptr && stage->GetPrimAtPath(path).IsValid() &&
          std::find(paths.begin(), paths.end(), path) == paths.end())
      {
        paths.push_back(path);
      }
    }
    return paths;
  }

  const auto it = customData.find(kSelectedPrimPathKey);
  if (it == customData.end()) {
    return {};
  }
  if (!it->second.IsHolding<std::string>()) {
    return {};
  }

  const std::string& pathString = it->second.UncheckedGet<std::string>();
  if (pathString.empty()) {
    return {};
  }

  const pxr::SdfPath path(pathString);
  if (path.IsEmpty() || stage == nullptr || !stage->GetPrimAtPath(path).IsValid()) {
    return {};
  }
  return {path};
}

void AddStageSelectedPrimPath(pxr::UsdStageRefPtr stage, const pxr::SdfPath& path)
{
  pxr::SdfPathVector paths = GetStageSelectedPrimPaths(stage);
  if (!path.IsEmpty() && std::find(paths.begin(), paths.end(), path) == paths.end()) {
    paths.push_back(path);
  }
  SetStageSelectedPrimPaths(std::move(stage), paths);
}

void ToggleStageSelectedPrimPath(pxr::UsdStageRefPtr stage, const pxr::SdfPath& path)
{
  pxr::SdfPathVector paths = GetStageSelectedPrimPaths(stage);
  const auto it = std::find(paths.begin(), paths.end(), path);
  if (it == paths.end()) {
    if (!path.IsEmpty()) {
      paths.push_back(path);
    }
  }
  else {
    paths.erase(it);
  }
  SetStageSelectedPrimPaths(std::move(stage), paths);
}

void ClearStageSelectedPrimPath(pxr::UsdStageRefPtr stage)
{
  pxr::SdfLayerHandle layer = GetSelectionLayer(stage);
  if (layer == nullptr) {
    return;
  }

  pxr::VtDictionary customData = layer->GetCustomLayerData();
  const size_t erased = customData.erase(kSelectedPrimPathKey) + customData.erase(kSelectedPrimPathsKey);
  if (erased > 0) {
    layer->SetCustomLayerData(customData);
  }
}

void PruneStageSelection(pxr::UsdStageRefPtr stage)
{
  if (stage == nullptr) {
    return;
  }

  const pxr::SdfPathVector selected = GetStageSelectedPrimPaths(stage);
  pxr::SdfPathVector stillValid;
  for (const pxr::SdfPath& path : selected) {
    if (const pxr::UsdPrim prim = stage->GetPrimAtPath(path); prim.IsValid() && prim.IsActive()) {
      stillValid.push_back(path);
    }
  }
  if (stillValid.size() != selected.size()) {
    SetStageSelectedPrimPaths(std::move(stage), stillValid);
  }
}

}  // namespace wolfi::scene
