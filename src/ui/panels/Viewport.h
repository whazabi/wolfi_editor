#pragma once

#include "render/hydra/cameraLight.h"
#include "scene/StageLightTracker.h"
#include "ui/Panel.h"
#include "ui/elements/button/Button.h"
#include "ui/elements/button/Checkbox.h"
#include "ui/elements/button/DropdownButton.h"

#include <pxr/base/gf/matrix4d.h>
#include <pxr/base/gf/range3d.h>
#include <pxr/base/gf/vec3d.h>
#include <pxr/base/tf/token.h>
#include <pxr/usd/sdf/path.h>

#include <GLFW/glfw3.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace wolfi::render {
class ViewportBackend;
}  // namespace wolfi::render

namespace wolfi::ui {

enum class ViewportNavigationMode { Editor, Ego };
enum class ViewportTool { Select, Move, Rotate, Scale };
enum class TransformAxis { None, Free, X, Y, Z };

class Viewport : public Panel {
 public:
  Viewport();
  ~Viewport() override;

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

  // The camera of the image on screen, which a backend may have rendered for an earlier camera position.
  struct DisplayedCamera {
    pxr::GfVec3d eye;
    pxr::GfVec3d right;
    pxr::GfVec3d up;
    pxr::GfVec3d forward;
    // Half the image plane's size: at distance 1 (perspective) or in world units (orthographic).
    double halfWidth = 1.0;
    double halfHeight = 1.0;
    bool orthographic = false;
  };

  [[nodiscard]] DisplayedCamera _DisplayedCamera() const;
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
  void _ClearOutput(render::VulkanDevice* device = nullptr);
  void _EnsureBackend();
  bool _ActivateRenderer(const pxr::TfToken& id);
  void _RefreshRendererButtonLabel();
  void _PopulateRendererButton();
  void _LayoutControls();
  void _SelectTool(ViewportTool tool);
  void _ResetCameraToStage();
  void _UpdateTransformGizmo();
  // Gizmo axis length / ring radius for a selection: fitted to its bounds, but at least
  // kGizmoMinimumScreenSize on screen at the current camera.
  [[nodiscard]] double _ComputeTransformGizmoSize(const pxr::GfRange3d& range) const;
  // The light attached to the camera, or nothing while the stage has lights of its own.
  [[nodiscard]] std::optional<hydra::WolfiHydraCameraLight> _BuildCameraLight();
  void _DrawSelectionBox();
  void _FrameRange(const pxr::GfRange3d& range);
  void _SetOrbitView(const pxr::GfVec3d& directionFromPivot, const pxr::GfVec3d& up);
  void _Zoom(double steps);
  void _Pan(double dx, double dy);
  void _Orbit(double dx, double dy);
  void _SyncAnglesFromCamera();
  void _ApplyEgoMouseLook(double dx, double dy);
  void _SetCursorCaptured(bool captured);
  // Selects the prim under the cursor, or clears the selection. The result may arrive after this returns;
  // with `dragOnHit`, a hit then starts a free transform drag if the mouse button is still down.
  void _PickSelectedPrim(double x, double y, bool toggle, bool dragOnHit);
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
  // Applies the render settings chosen in Edit > Preferences to the active renderer.
  void _ApplyRendererSettings();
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
  // Settings revision whose renderer settings the active renderer has; see _ApplyRendererSettings.
  std::uint64_t _appliedSettingsRevision = 0;
  // Frame intervals of the last few seconds, used for the FPS overlay.
  std::deque<FrameSample> _frameSamples;
  std::chrono::steady_clock::time_point _lastFrameTime{};
  std::chrono::steady_clock::time_point _lastStatsRefresh{};
  bool _hasLastFrameTime = false;
  double _displayedCurrentFps = 0.0;
  double _displayedAverageFps = 0.0;
  double _displayedP95Fps = 0.0;
  pxr::TfToken _rendererId;
  std::unique_ptr<render::ViewportBackend> _backend;
  // Increases when the stage or the backend changes, so late pick results for the old one are ignored.
  std::uint64_t _pickGeneration = 0;
  scene::StageLightTracker _stageLights;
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
  // Color + depth set for the composite pass (rendered image, ground grid, transform gizmo); only valid for
  // the current frame when _compositeReady.
  VkDescriptorSet _viewportDescriptorSet = VK_NULL_HANDLE;
  bool _compositeReady = false;
  // False when the renderer has no depth AOV: the grid is then off and the gizmo is never occluded.
  bool _compositeDepthValid = false;
  // Camera matrices the displayed image was rendered with, for the composite shader and for picking.
  pxr::GfMatrix4d _compositeViewMatrix{1.0};
  pxr::GfMatrix4d _compositeProjectionMatrix{1.0};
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
  bool _leftButtonDown = false;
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
