#pragma once

#include "ui/Panel.h"
#include "ui/button/Button.h"
#include "ui/button/DropdownButton.h"

#include <pxr/base/gf/matrix4d.h>
#include <pxr/base/gf/range3d.h>
#include <pxr/base/gf/vec3d.h>
#include <pxr/usd/sdf/path.h>

#include <GLFW/glfw3.h>

#include <array>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace wolfi::hydra {
class WolfiHydraEngine;
}  // namespace wolfi::hydra

namespace wolfi::ui {

enum class ViewportNavigationMode { Editor, Ego };

class Viewport : public Panel {
 public:
  Viewport();
  ~Viewport() override;

  std::function<void(pxr::UsdStageRefPtr)> onStageLoaded;
  std::function<void(bool)> onCursorCaptureChanged;

  [[nodiscard]] PanelType GetPanelType() const override
  {
    return PanelType::Viewport;
  }
  void SetStage(pxr::UsdStageRefPtr stage) override;
  void ReleaseRenderResources(render::VulkanDevice& device) override;
  void OnRenderResourcesReady(render::VulkanDevice& device) override;
  void RenderContent(render::VulkanDevice& device) override;
  void RecordRenderCommands(render::VulkanDevice& device) override;
  void Draw() override;
  void OnCursorPos(double x, double y) override;
  void OnMouseButton(int button, int action, int mods) override;
  void OnScroll(double yoffset) override;
  void OnKey(int key, int action, int mods) override;
  void OnTick(double deltaSeconds) override;

 private:
  enum class DragMode { None, Orbit, Pan };

  [[nodiscard]] bool _StageHasSceneLights() const;
  [[nodiscard]] pxr::GfRange3d _ComputeStageRange() const;
  [[nodiscard]] pxr::GfRange3d _ComputePrimRange(const pxr::SdfPath& path) const;
  [[nodiscard]] pxr::GfVec3d _Forward() const;
  [[nodiscard]] pxr::GfVec3d _Right() const;
  [[nodiscard]] pxr::GfVec3d _Up() const;
  [[nodiscard]] bool _PointerInContent(float localX, float localY) const;
  [[nodiscard]] bool _PointerOverControls(float localX, float localY) const;
  [[nodiscard]] pxr::GfMatrix4d _ComputeProjectionMatrix(uint32_t width, uint32_t height) const;
  [[nodiscard]] pxr::GfMatrix4d _ComputePickProjectionMatrix() const;
  [[nodiscard]] pxr::GfVec3d _ComputePickRay(double x, double y) const;
  [[nodiscard]] pxr::GfVec3d _ComputePickEye(double x, double y) const;
  void _ApplyFallbackLighting();
  void _ClearFallbackLighting();
  void _ClearHydraOutput(render::VulkanDevice* device = nullptr);
  void _EnsureEngine(render::VulkanDevice* device = nullptr);
  void _RefreshRendererButtonLabel();
  void _PopulateRendererButton();
  void _LayoutControls();
  void _ResetCameraToStage();
  void _FrameRange(const pxr::GfRange3d& range);
  void _SetOrbitView(const pxr::GfVec3d& directionFromPivot, const pxr::GfVec3d& up);
  void _Zoom(double steps);
  void _Pan(double dx, double dy);
  void _Orbit(double dx, double dy);
  void _SyncAnglesFromCamera();
  void _ApplyEgoMouseLook(double dx, double dy);
  void _SetCursorCaptured(bool captured);
  void _UpdateHydraSelection();
  void _PickSelectedPrim(double x, double y);
  void _SelectNavigationMode(ViewportNavigationMode mode);

  Button _openButton;
  DropdownButton _navigationButton;
  DropdownButton _rendererButton;
  std::vector<std::string> _rendererPluginIds;
  std::unique_ptr<hydra::WolfiHydraEngine> _hydraEngine;
  ViewportNavigationMode _navigationMode = ViewportNavigationMode::Editor;
  DragMode _dragMode = DragMode::None;
  pxr::GfVec3d _cameraEye{0.0, 0.0, 0.0};
  pxr::GfVec3d _cameraTarget{0.0, 0.0, -1.0};
  pxr::GfVec3d _cameraUp{0.0, 1.0, 0.0};
  pxr::GfVec3d _orbitPivot{0.0, 0.0, 0.0};
  pxr::GfMatrix4d _viewMatrix{1.0};
  pxr::GfMatrix4d _projectionMatrix{1.0};
  pxr::SdfPath _lastHydraSelectedPath;
  std::array<bool, GLFW_KEY_LAST + 1> _keyDown{};
  VkDescriptorSet _hydraDescriptorSet = VK_NULL_HANDLE;
  VkImage _hydraImage = VK_NULL_HANDLE;
  VkImageLayout _hydraImageLayout = VK_IMAGE_LAYOUT_UNDEFINED;
  VkImageView _hydraImageView = VK_NULL_HANDLE;
  double _yaw = 0.0;
  double _pitch = 0.0;
  double _orbitDistance = 10.0;
  double _sceneSize = 10.0;
  double _orthoHeight = 10.0;
  double _lastCursorX = 0.0;
  double _lastCursorY = 0.0;
  bool _orthographic = false;
  bool _cameraInitialized = false;
  bool _cursorCaptured = false;
  bool _hasLastCursor = false;
  bool _aovInitialized = false;
  bool _fallbackLightingActive = false;
};

}  // namespace wolfi::ui
