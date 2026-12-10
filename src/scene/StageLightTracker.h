#pragma once

#include <pxr/base/tf/notice.h>
#include <pxr/base/tf/weakBase.h>
#include <pxr/usd/usd/notice.h>
#include <pxr/usd/usd/stage.h>

#include <optional>

namespace wolfi::scene {

// Answers whether a stage contains lights without searching it every time: the result is kept until prims
// are added, removed or recomposed (which includes applying a light API schema).
class StageLightTracker : public pxr::TfWeakBase {
 public:
  StageLightTracker() = default;
  ~StageLightTracker();
  StageLightTracker(const StageLightTracker&) = delete;
  StageLightTracker& operator=(const StageLightTracker&) = delete;

  void SetStage(const pxr::UsdStageRefPtr& stage);
  [[nodiscard]] bool HasLights();

 private:
  void _OnObjectsChanged(const pxr::UsdNotice::ObjectsChanged& notice, const pxr::UsdStageWeakPtr& sender);

  pxr::UsdStageWeakPtr _stage;
  pxr::TfNotice::Key _noticeKey;
  std::optional<bool> _hasLights;
};

}  // namespace wolfi::scene
