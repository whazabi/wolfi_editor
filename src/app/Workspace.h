#pragma once

namespace wolfi::app {
class Workspace {
 public:
  Workspace() = default;
  ~Workspace() = default;

  void Init(int width = 0, int height = 0);
  void Update();
  void Shutdown();
};
}  // namespace wolfi::app
