#include "scene/PlaybackState.h"

#include <pxr/usd/sdf/layer.h>
#include <pxr/usd/usd/attribute.h>
#include <pxr/usd/usd/prim.h>
#include <pxr/usd/usd/primRange.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>
#include <vector>

namespace wolfi::scene {
namespace {

constexpr double kDefaultFramesPerSecond = 30.0;

bool IsValidFps(double value)
{
  return std::isfinite(value) && value > 0.0;
}

bool LayerHasFramesPerSecond(const pxr::SdfLayerHandle& layer)
{
  return layer && layer->HasFramesPerSecond();
}

double StageFramesPerSecondOrDefault(const pxr::UsdStageRefPtr& stage)
{
  if (!stage) {
    return kDefaultFramesPerSecond;
  }

  if (LayerHasFramesPerSecond(stage->GetSessionLayer()) || LayerHasFramesPerSecond(stage->GetRootLayer())) {
    const double fps = stage->GetFramesPerSecond();
    return IsValidFps(fps) ? fps : kDefaultFramesPerSecond;
  }

  return kDefaultFramesPerSecond;
}

bool FindSampleRange(const pxr::UsdStageRefPtr& stage, double& minTime, double& maxTime)
{
  bool found = false;
  minTime = std::numeric_limits<double>::max();
  maxTime = std::numeric_limits<double>::lowest();

  if (!stage) {
    return false;
  }

  for (const pxr::UsdPrim& prim : pxr::UsdPrimRange(stage->GetPseudoRoot())) {
    if (!prim.IsValid()) {
      continue;
    }

    for (const pxr::UsdAttribute& attr : prim.GetAttributes()) {
      std::vector<double> samples;
      if (!attr.GetTimeSamples(&samples)) {
        continue;
      }

      for (double sample : samples) {
        if (!std::isfinite(sample)) {
          continue;
        }
        minTime = std::min(minTime, sample);
        maxTime = std::max(maxTime, sample);
        found = true;
      }
    }
  }

  return found;
}

}  // namespace

void PlaybackState::SetStage(pxr::UsdStageRefPtr stage)
{
  if (_stage == stage) {
    return;
  }

  _stage = std::move(stage);
  _playing = false;
  _playbackAccumulator = 0.0;
  _RecomputeTimeline();
}

void PlaybackState::Tick(double deltaSeconds)
{
  if (!_playing || !HasRange() || !std::isfinite(deltaSeconds) || deltaSeconds <= 0.0) {
    return;
  }

  const double secondsPerFrame = 1.0 / std::max(_framesPerSecond, 0.001);
  _playbackAccumulator += deltaSeconds;

  while (_playbackAccumulator >= secondsPerFrame && _playing) {
    _playbackAccumulator -= secondsPerFrame;
    if (_currentFrame >= _endFrame) {
      _currentFrame = _endFrame;
      _playing = false;
      _playbackAccumulator = 0.0;
      break;
    }

    _currentFrame = std::min(_currentFrame + 1.0, _endFrame);
    if (_currentFrame >= _endFrame) {
      _playing = false;
      _playbackAccumulator = 0.0;
    }
  }
}

void PlaybackState::SetCurrentFrame(double frame)
{
  _currentFrame = _ClampFrame(frame);
  _playbackAccumulator = 0.0;
}

void PlaybackState::StepFrames(int count)
{
  if (!HasRange() || count == 0) {
    return;
  }
  SetCurrentFrame(_currentFrame + static_cast<double>(count));
}

void PlaybackState::GoToStart()
{
  SetCurrentFrame(_startFrame);
}

void PlaybackState::GoToEnd()
{
  SetCurrentFrame(_endFrame);
}

void PlaybackState::TogglePlaying()
{
  if (!HasRange()) {
    _playing = false;
    return;
  }
  if (!_playing && _currentFrame >= _endFrame) {
    _playing = false;
    return;
  }

  _playing = !_playing;
  _playbackAccumulator = 0.0;
}

void PlaybackState::SetPlaying(bool playing)
{
  _playing = playing && HasRange();
  _playbackAccumulator = 0.0;
}

void PlaybackState::_RecomputeTimeline()
{
  _framesPerSecond = StageFramesPerSecondOrDefault(_stage);
  _startFrame = 0.0;
  _endFrame = 0.0;

  if (!_stage) {
    _currentFrame = 0.0;
    return;
  }

  if (_stage->HasAuthoredTimeCodeRange()) {
    _startFrame = _stage->GetStartTimeCode();
    _endFrame = _stage->GetEndTimeCode();
  }
  else {
    double minSample = 0.0;
    double maxSample = 0.0;
    if (FindSampleRange(_stage, minSample, maxSample)) {
      _startFrame = minSample;
      _endFrame = maxSample;
    }
  }

  if (!std::isfinite(_startFrame) || !std::isfinite(_endFrame) || _endFrame < _startFrame) {
    _startFrame = 0.0;
    _endFrame = _startFrame;
  }

  _currentFrame = _ClampFrame(_startFrame);
}

double PlaybackState::_ClampFrame(double frame) const
{
  if (!std::isfinite(frame)) {
    return _startFrame;
  }
  return std::clamp(frame, _startFrame, _endFrame);
}

}  // namespace wolfi::scene
