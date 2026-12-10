#include "scene/StageLightTracker.h"

#include <pxr/usd/usd/prim.h>
#include <pxr/usd/usd/primRange.h>
#include <pxr/usd/usdLux/lightAPI.h>

namespace wolfi::scene {

StageLightTracker::~StageLightTracker()
{
  pxr::TfNotice::Revoke(_noticeKey);
}

void StageLightTracker::SetStage(const pxr::UsdStageRefPtr& stage)
{
  pxr::TfNotice::Revoke(_noticeKey);
  _stage = stage;
  _hasLights.reset();
  if (stage != nullptr) {
    _noticeKey = pxr::TfNotice::Register(
        pxr::TfCreateWeakPtr(this), &StageLightTracker::_OnObjectsChanged, pxr::UsdStageWeakPtr(stage));
  }
}

bool StageLightTracker::HasLights()
{
  if (!_hasLights.has_value()) {
    bool found = false;
    if (_stage) {
      for (const pxr::UsdPrim& prim : _stage->Traverse(pxr::UsdTraverseInstanceProxies())) {
        if (prim.HasAPI<pxr::UsdLuxLightAPI>()) {
          found = true;
          break;
        }
      }
    }
    _hasLights = found;
  }
  return *_hasLights;
}

void StageLightTracker::_OnObjectsChanged(const pxr::UsdNotice::ObjectsChanged& notice,
                                          const pxr::UsdStageWeakPtr& /*sender*/)
{
  for (const pxr::SdfPath& path : notice.GetResyncedPaths()) {
    // New properties resync too, but cannot turn a prim into a light.
    if (path.IsAbsoluteRootOrPrimPath()) {
      _hasLights.reset();
      return;
    }
  }
}

}  // namespace wolfi::scene
