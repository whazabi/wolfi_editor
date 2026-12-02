#pragma once

#include "ui/Panel.h"
#include "ui/button/Button.h"
#include "ui/button/Checkbox.h"
#include "ui/button/DropdownButton.h"

#include <pxr/base/gf/matrix4d.h>
#include <pxr/base/gf/range3d.h>
#include <pxr/base/gf/vec3d.h>
#include <pxr/base/tf/token.h>
#include <pxr/usd/sdf/path.h>

#include <GLFW/glfw3.h>

#include <array>
#include <chrono>
#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace wolfi::hydra {
class WolfiHydraEngine;
}  // namespace wolfi::hydra

namespace wolfi::ui {

enum class ViewportNavigationMode { Editor, Ego };
enum class ViewportTool { Select, Move, Rotate, Scale };
enum class TransformAxis { None, Free, X, Y, Z };

class Viewport : public Panel {
 public:
  Viewport();
  ~Viewport() override;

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
  bool OnMouseButton(int button, int action, int mods) override;
  void OnScroll(double yoffset) override;
  void OnKey(int key, int action, int mods) override;
  void OnTick(double deltaSeconds) override;

 protected:
  // The viewport keeps its own right-click behavior and offers no search.
  [[nodiscard]] bool SupportsSearch() const override
  {
    return false;
  }

 private:
  enum class DragMode { None, Orbit, Pan };

  struct TransformDragEntry {
    pxr::SdfPath path;
    pxr::GfMatrix4d parentToWorld{1.0};
    pxr::GfMatrix4d localToWorld{1.0};
  };

  [[nodiscard]] bool _StageHasSceneLights() const;
  [[nodiscard]] pxr::GfRange3d _ComputeStageRange() const;
  [[nodiscard]] pxr::GfRange3d _ComputePrimRange(const pxr::SdfPath& path) const;
  [[nodiscard]] pxr::GfVec3d _Forward() const;
  [[nodiscard]] pxr::GfVec3d _Right() const;
  [[nodiscard]] bool _PointerInContent(float localX, float localY) const;
  [[nodiscard]] bool _PointerOverControls(float localX, float localY) const;
  [[nodiscard]] pxr::GfMatrix4d _ComputeProjectionMatrix(uint32_t width, uint32_t height) const;
  [[nodiscard]] pxr::GfMatrix4d _ComputePickProjectionMatrix() const;
  [[nodiscard]] pxr::GfMatrix4d _ComputeBoxPickProjectionMatrix(double x0, double y0, double x1, double y1) const;
  [[nodiscard]] pxr::GfVec3d _ComputePickRay(double x, double y) const;
  [[nodiscard]] pxr::GfVec3d _ComputePickEye(double x, double y) const;
  [[nodiscard]] bool _ProjectWorldToScreen(const pxr::GfVec3d& point, pxr::GfVec3d* screen) const;
  [[nodiscard]] bool _IntersectPlane(
      double x, double y, const pxr::GfVec3d& planePoint, const pxr::GfVec3d& planeNormal, pxr::GfVec3d* hit) const;
  [[nodiscard]] TransformAxis _PickTransformAxis(double x, double y) const;
  [[nodiscard]] pxr::GfRange3d _ComputeSelectionRange(const pxr::SdfPathVector& paths) const;
  void _ClearHydraOutput(render::VulkanDevice* device = nullptr);
  void _EnsureEngine();
  bool _ActivateRenderer(const pxr::TfToken& id);
  void _RefreshRendererButtonLabel();
  void _PopulateRendererButton();
  void _LayoutControls();
  void _SelectTool(ViewportTool tool);
  void _ResetCameraToStage();
  void _UpdateViewportGuide();
  void _UpdateTransformGizmo();
  void _UpdateCameraLight();
  void _DrawTransformGizmoOverlay();
  void _DrawGizmoScreenSegment(const pxr::GfVec3d& screenA,
                               const pxr::GfVec3d& screenB,
                               const render::Color& color,
                               float thicknessPixels);
  void _DrawGizmoScreenPoint(const pxr::GfVec3d& screenPoint, const render::Color& color, float sizePixels);
  void _DrawSelectionBox();
  void _FrameRange(const pxr::GfRange3d& range);
  void _SetOrbitView(const pxr::GfVec3d& directionFromPivot, const pxr::GfVec3d& up);
  void _Zoom(double steps);
  void _Pan(double dx, double dy);
  void _Orbit(double dx, double dy);
  void _SyncAnglesFromCamera();
  void _ApplyEgoMouseLook(double dx, double dy);
  void _SetCursorCaptured(bool captured);
  void _UpdateHydraSelection();
  bool _PickSelectedPrim(double x, double y, bool toggle);
  void _BoxSelectPrims(double x0, double y0, double x1, double y1, bool additive);
  void _BeginSelectionDrag(double x, double y, bool additive);
  void _FinishSelectionDrag(double x, double y);
  void _BeginTransformDrag(TransformAxis axis, double x, double y);
  void _UpdateTransformDrag(double x, double y);
  void _EndTransformDrag();
  void _ApplyPendingTransformDrag();
  void _ApplyTransformDrag(const pxr::GfMatrix4d& delta);
  void _AuthorLocalTransform(const pxr::SdfPath& path, const pxr::GfMatrix4d& localTransform);
  void _SelectNavigationMode(ViewportNavigationMode mode);
  void _ResetFrameStats();
  void _ApplyAntiAliasingSetting();
  void _ApplyShadowSetting();
  void _RecordFrameTime();
  void _DrawFrameStats();

  struct FrameSample {
    std::chrono::steady_clock::time_point time;
    double seconds = 0.0;
  };

  std::array<Button, 4> _toolButtons;
  DropdownButton _navigationButton;
  DropdownButton _rendererButton;
  Checkbox _fpsCheckbox;
  // Toggles the renderer's temporal anti-aliasing; only shown when the active renderer exposes it.
  Checkbox _antiAliasingCheckbox;
  bool _rendererSupportsAntiAliasing = false;
  // Selects the renderer's shadow technique (off / PCF / PCSS); only shown when the active renderer exposes it.
  DropdownButton _shadowButton;
  int _shadowModeIndex = 1;
  bool _rendererSupportsShadowModes = false;
  // Frame intervals of the last few seconds, used for the FPS overlay.
  std::deque<FrameSample> _frameSamples;
  std::chrono::steady_clock::time_point _lastFrameTime{};
  std::chrono::steady_clock::time_point _lastStatsRefresh{};
  bool _hasLastFrameTime = false;
  double _displayedCurrentFps = 0.0;
  double _displayedAverageFps = 0.0;
  double _displayedP95Fps = 0.0;
  pxr::TfTokenVector _rendererPluginIds;
  pxr::TfToken _rendererPluginId;
  std::unique_ptr<hydra::WolfiHydraEngine> _hydraEngine;
  ViewportTool _activeTool = ViewportTool::Select;
  ViewportNavigationMode _navigationMode = ViewportNavigationMode::Editor;
  DragMode _dragMode = DragMode::None;
  TransformAxis _hoveredTransformAxis = TransformAxis::None;
  TransformAxis _activeTransformAxis = TransformAxis::None;
  pxr::GfVec3d _cameraEye{0.0, 0.0, 0.0};
  pxr::GfVec3d _cameraTarget{0.0, 0.0, -1.0};
  pxr::GfVec3d _cameraUp{0.0, 1.0, 0.0};
  pxr::GfVec3d _orbitPivot{0.0, 0.0, 0.0};
  pxr::GfMatrix4d _viewMatrix{1.0};
  pxr::GfMatrix4d _projectionMatrix{1.0};
  pxr::GfMatrix4d _pendingTransformDelta{1.0};
  pxr::SdfPathVector _lastHydraSelectedPaths;
  pxr::GfVec3d _transformPivot{0.0, 0.0, 0.0};
  pxr::GfVec3d _transformStartPivot{0.0, 0.0, 0.0};
  pxr::GfVec3d _transformDragPlaneNormal{0.0, 0.0, 1.0};
  pxr::GfVec3d _transformStartPlaneHit{0.0, 0.0, 0.0};
  pxr::GfVec3d _transformStartPivotScreen{0.0, 0.0, 0.0};
  pxr::GfVec3d _transformStartCursorScreen{0.0, 0.0, 0.0};
  pxr::GfVec3d _transformStartRight{1.0, 0.0, 0.0};
  pxr::GfVec3d _transformStartUp{0.0, 1.0, 0.0};
  pxr::GfVec3d _transformStartForward{0.0, 0.0, -1.0};
  std::vector<TransformDragEntry> _transformDragEntries;
  std::array<bool, GLFW_KEY_LAST + 1> _keyDown{};
  VkDescriptorSet _hydraDescriptorSet = VK_NULL_HANDLE;
  // Color + depth set for the grid composite; only valid for the current frame when _gridCompositeReady.
  VkDescriptorSet _viewportDescriptorSet = VK_NULL_HANDLE;
  bool _gridCompositeReady = false;
  bool _loggedMissingDepthAov = false;
  // Camera matrices of the frame the Hydra output was rendered with, for the ground grid shader.
  pxr::GfMatrix4d _gridViewMatrix{1.0};
  pxr::GfMatrix4d _gridProjectionMatrix{1.0};
  double _yaw = 0.0;
  double _pitch = 0.0;
  double _orbitDistance = 10.0;
  double _sceneSize = 10.0;
  double _orthoHeight = 10.0;
  double _lastCursorX = 0.0;
  double _lastCursorY = 0.0;
  double _selectionStartX = 0.0;
  double _selectionStartY = 0.0;
  double _selectionCurrentX = 0.0;
  double _selectionCurrentY = 0.0;
  double _transformStartX = 0.0;
  double _transformStartY = 0.0;
  double _transformGizmoSize = 1.0;
  bool _orthographic = false;
  bool _cameraInitialized = false;
  bool _cursorCaptured = false;
  bool _hasLastCursor = false;
  bool _selectionDragActive = false;
  bool _selectionDragMoved = false;
  bool _selectionDragAdditive = false;
  bool _transformDragActive = false;
  bool _transformGizmoVisible = false;
  bool _hasPendingTransformDelta = false;
};

}  // namespace wolfi::ui
