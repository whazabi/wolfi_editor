#pragma once

#include <pxr/usd/usd/stage.h>

namespace wolfi::scene {

class PlaybackState {
 public:
  void SetStage(pxr::UsdStageRefPtr stage);
  void Tick(double deltaSeconds);

  void SetCurrentFrame(double frame);
  void StepFrames(int count);
  void GoToStart();
  void GoToEnd();
  void TogglePlaying();
  void SetPlaying(bool playing);

  [[nodiscard]] double GetStartFrame() const { return _startFrame; }
  [[nodiscard]] double GetEndFrame() const { return _endFrame; }
  [[nodiscard]] double GetCurrentFrame() const { return _currentFrame; }
  [[nodiscard]] double GetFramesPerSecond() const { return _framesPerSecond; }
  [[nodiscard]] bool IsPlaying() const { return _playing; }
  [[nodiscard]] bool HasRange() const { return _endFrame > _startFrame; }

 private:
  void _RecomputeTimeline();
  [[nodiscard]] double _ClampFrame(double frame) const;

  pxr::UsdStageRefPtr _stage;
  double _startFrame = 0.0;
  double _endFrame = 0.0;
  double _currentFrame = 0.0;
  double _framesPerSecond = 30.0;
  double _playbackAccumulator = 0.0;
  bool _playing = false;
};

}  // namespace wolfi::scene
