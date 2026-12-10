#include "ui/panels/Viewport.h"
#include "app/PluginPathResolver.h"
#include "app/RendererSettings.h"
#include "app/Settings.h"
#include "logging/Logger.h"
#include "render/VulkanDevice.h"
#include "render/viewport/ViewportBackend.h"
#include "render/viewport/ViewportBackendRegistry.h"
#include "scene/PlaybackState.h"
#include "scene/StageSelection.h"

#include <pxr/base/gf/frustum.h>
#include <pxr/base/gf/rotation.h>
#include <pxr/base/gf/vec3d.h>
#include <pxr/base/gf/vec4d.h>
#include <pxr/usd/usdGeom/bboxCache.h>
#include <pxr/usd/usdGeom/metrics.h>
#include <pxr/usd/usdGeom/tokens.h>
#include <pxr/usd/usdGeom/xformCache.h>
#include <pxr/usd/usdGeom/xformOp.h>
#include <pxr/usd/usdGeom/xformable.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kDegToRad = kPi / 180.0;
constexpr double kMinPitch = -89.0 * kDegToRad;
constexpr double kMaxPitch = 89.0 * kDegToRad;
constexpr double kPerspectiveFov = 45.0;
constexpr double kCameraLightOffsetRatio = 0.03;
constexpr double kCameraLightRadiusRatio = 0.005;
constexpr float kCameraLightConeAngle = 45.0f;
constexpr float kCameraLightConeSoftness = 0.25f;
constexpr double kMouseLookSensitivity = 0.003;
constexpr double kOrbitSensitivity = 0.006;
constexpr double kPanSensitivity = 0.0025;
constexpr double kZoomBase = 0.88;
constexpr double kSelectionDragThreshold = 4.0;
// How far (in UI points) from a gizmo handle the cursor still picks it.
constexpr double kGizmoHitThreshold = 12.0;
// Smallest on-screen axis length / ring radius of the transform gizmo, in UI points.
constexpr double kGizmoMinimumScreenSize = 60.0;
constexpr double kViewportGuideSize = 500.0;
// Finest ground grid cell size in world units; coarser powers of ten take over as the view zooms out.
constexpr double kViewportGridSpacing = 1.0;
constexpr double kTransformRotateDegreesPerPixel = 0.5;
constexpr double kTransformScalePerPixel = 0.005;
constexpr double kTransformScreenVectorEpsilon = 4.0;
constexpr float kControlTextSize = 14.0f;
constexpr float kNavigationLabelWidth = 82.0f;
constexpr float kControlGap = 8.0f;
constexpr float kToolButtonSize = 42.0f;
constexpr float kToolButtonGap = 6.0f;
constexpr float kControlsX = 12.0f;
constexpr float kControlsTopMargin = 12.0f;
constexpr float kControlsRowHeight = 24.0f;
constexpr std::string_view kNavigationLabel = "Camera Mode";
constexpr wolfi::render::Color kControlLabelColor{0.74f, 0.78f, 0.86f, 1.0f};
// Window over which average and 95th-percentile frame rates are accumulated.
constexpr double kFrameStatsWindowSeconds = 5.0;
// How often the displayed FPS numbers are refreshed, so they stay readable.
constexpr double kFrameStatsRefreshSeconds = 0.25;
constexpr float kFrameStatsTextSize = 14.0f;
constexpr float kFrameStatsLineHeight = 18.0f;
constexpr float kFrameStatsWidth = 170.0f;

// Viewport background as it should appear on screen (linear-encoded display values).
constexpr float kViewportBackgroundLinear[3] = {0.00719f, 0.00854f, 0.01341f};

// The clear color is written into the linear color AOV before sRGB color correction.
pxr::GfVec4f ViewportClearColor()
{
  return pxr::GfVec4f(kViewportBackgroundLinear[0], kViewportBackgroundLinear[1], kViewportBackgroundLinear[2], 1.0f);
}

pxr::GfVec3d Normalized(const pxr::GfVec3d& value, const pxr::GfVec3d& fallback)
{
  if (value.GetLength() < 1e-8) {
    return fallback;
  }
  return value.GetNormalized();
}

pxr::GfVec3d ForwardFromAngles(double yaw, double pitch)
{
  const double cosPitch = std::cos(pitch);
  return Normalized(pxr::GfVec3d(std::sin(yaw) * cosPitch, std::sin(pitch), -std::cos(yaw) * cosPitch),
                    pxr::GfVec3d(0.0, 0.0, -1.0));
}

pxr::GfVec3d CameraUpFromForward(const pxr::GfVec3d& forward, const pxr::GfVec3d& upHint = pxr::GfVec3d::YAxis())
{
  pxr::GfVec3d right = pxr::GfCross(forward, upHint);
  if (right.GetLength() < 1e-8) {
    const pxr::GfVec3d fallbackUp = std::abs(forward[2]) < 0.9 ? pxr::GfVec3d::ZAxis() : pxr::GfVec3d::YAxis();
    right = pxr::GfCross(forward, fallbackUp);
  }
  return pxr::GfCross(right, forward).GetNormalized();
}

pxr::GfVec3d AxisVector(wolfi::ui::TransformAxis axis)
{
  switch (axis) {
    case wolfi::ui::TransformAxis::X:
      return pxr::GfVec3d(1.0, 0.0, 0.0);
    case wolfi::ui::TransformAxis::Y:
      return pxr::GfVec3d(0.0, 1.0, 0.0);
    case wolfi::ui::TransformAxis::Z:
      return pxr::GfVec3d(0.0, 0.0, 1.0);
    default:
      return pxr::GfVec3d(0.0);
  }
}

wolfi::render::ViewportGizmoMode ToGizmoMode(wolfi::ui::ViewportTool tool)
{
  switch (tool) {
    case wolfi::ui::ViewportTool::Move:
      return wolfi::render::ViewportGizmoMode::Move;
    case wolfi::ui::ViewportTool::Rotate:
      return wolfi::render::ViewportGizmoMode::Rotate;
    case wolfi::ui::ViewportTool::Scale:
      return wolfi::render::ViewportGizmoMode::Scale;
    default:
      return wolfi::render::ViewportGizmoMode::None;
  }
}

// Index of an axis in the gizmo shader (0..2 for X..Z), or -1 when the axis has no handle of its own.
int GizmoAxisIndex(wolfi::ui::TransformAxis axis)
{
  switch (axis) {
    case wolfi::ui::TransformAxis::X:
      return 0;
    case wolfi::ui::TransformAxis::Y:
      return 1;
    case wolfi::ui::TransformAxis::Z:
      return 2;
    default:
      return -1;
  }
}

// Gizmo axis length / ring radius for a selection with world bounds `range`: its largest half-extent plus a
// margin, so the arrowheads and scale boxes sit just outside a box-like selection's faces and the rings hug
// a round one. A selection without extent (an empty Xform, a single point) falls back to a small fraction
// of the scene.
double GizmoSizeForRange(const pxr::GfRange3d& range, double sceneSize)
{
  constexpr double kExtentMargin = 1.25;
  constexpr double kFallbackSceneFraction = 0.05;
  const pxr::GfVec3d size = range.IsEmpty() ? pxr::GfVec3d(0.0) : range.GetSize();
  const double halfExtent = std::max({size[0], size[1], size[2]}) * 0.5;
  return halfExtent > 1e-9 ? halfExtent * kExtentMargin : std::max(sceneSize * kFallbackSceneFraction, 1e-3);
}

// ---------------------------------------------------------------------------------------------------------
// Transform gizmo distance math: a double-precision mirror of the "Transform gizmo" section of
// viewport_composite.slang, which draws the shapes these functions pick. Keep the two in step, constants
// included. Sizes are in UI points; distances are in pixels.
// ---------------------------------------------------------------------------------------------------------

constexpr double kGizmoLineHalfWidth = 1.5;  // kGizmoLineWidth / 2 in the shader
constexpr double kGizmoArrowHalfWidth = 5.0;
constexpr double kGizmoScaleBoxHalfSize = 5.0;
constexpr double kGizmoArrowLength = 0.18;

// The camera ray through one pixel, built like the shader's (see render::BuildCameraRayFrame).
struct GizmoRay {
  pxr::GfVec3d eye;        // world-space camera position; everything below is relative to it
  pxr::GfVec3d origin;     // ray origin
  pxr::GfVec3d direction;  // unit component along the view direction, so a ray parameter is a view depth
  pxr::GfVec3d screenRight;
  pxr::GfVec3d screenUp;
  double pixelSize = 0.0;  // world size of one pixel per unit of depth (perspective) or absolute (ortho)
  bool orthographic = false;
};

// `ndcX` / `ndcY` are camera NDC (+y up); `widthPixels` is the viewport width.
GizmoRay BuildGizmoRay(const pxr::GfMatrix4d& viewMatrix,
                       const pxr::GfMatrix4d& projectionMatrix,
                       double ndcX,
                       double ndcY,
                       double widthPixels)
{
  // Gf uses row vectors: the rows of the inverse view matrix are the camera's world-space basis and origin.
  const pxr::GfMatrix4d cameraToWorld = viewMatrix.GetInverse();
  const pxr::GfVec3d right =
      pxr::GfVec3d(cameraToWorld[0][0], cameraToWorld[0][1], cameraToWorld[0][2]).GetNormalized();
  const pxr::GfVec3d up = pxr::GfVec3d(cameraToWorld[1][0], cameraToWorld[1][1], cameraToWorld[1][2]).GetNormalized();
  const pxr::GfVec3d forward =
      -pxr::GfVec3d(cameraToWorld[2][0], cameraToWorld[2][1], cameraToWorld[2][2]).GetNormalized();
  const pxr::GfVec3d scaledRight = right / projectionMatrix[0][0];
  const pxr::GfVec3d scaledUp = up / projectionMatrix[1][1];
  const pxr::GfVec3d offset = scaledRight * ndcX + scaledUp * ndcY;

  GizmoRay ray;
  ray.eye = pxr::GfVec3d(cameraToWorld[3][0], cameraToWorld[3][1], cameraToWorld[3][2]);
  ray.orthographic = std::abs(projectionMatrix[3][3]) > 0.5;
  ray.origin = ray.orthographic ? offset : pxr::GfVec3d(0.0);
  ray.direction = ray.orthographic ? forward : forward + offset;
  ray.screenRight = right;
  ray.screenUp = up;
  ray.pixelSize = scaledRight.GetLength() * 2.0 / std::max(widthPixels, 1.0);
  return ray;
}

double WorldPerPixel(const GizmoRay& ray, double depth)
{
  return ray.orthographic ? ray.pixelSize : ray.pixelSize * std::max(depth, 1e-6);
}

// Ray parameter (clamped to the front of the camera) of the point on the ray closest to `point`.
double ClosestRayParameter(const GizmoRay& ray, const pxr::GfVec3d& point)
{
  return std::max(((point - ray.origin) * ray.direction) / (ray.direction * ray.direction), 0.0);
}

struct RaySegmentResult {
  double pixelDistance = 0.0;
  double segmentParameter = 0.0;  // [0, 1] along the segment
};

RaySegmentResult RaySegmentDistance(const GizmoRay& ray, const pxr::GfVec3d& a, const pxr::GfVec3d& b)
{
  const pxr::GfVec3d& d1 = ray.direction;
  const pxr::GfVec3d d2 = b - a;
  const pxr::GfVec3d r = ray.origin - a;
  const double a11 = d1 * d1;
  const double b12 = d1 * d2;
  const double e = std::max(d2 * d2, 1e-20);
  const double c = d1 * r;
  const double f = d2 * r;
  const double denom = a11 * e - b12 * b12;

  // Closest points of the infinite lines, then clamp onto the segment and the front of the ray.
  double s = denom > 1e-12 * a11 * e ? (b12 * f - c * e) / denom : 0.0;
  double u = std::clamp((f + s * b12) / e, 0.0, 1.0);
  s = std::max((u * b12 - c) / a11, 0.0);
  u = std::clamp((f + s * b12) / e, 0.0, 1.0);

  const double distanceWorld = (ray.origin + d1 * s - (a + d2 * u)).GetLength();
  return {distanceWorld / WorldPerPixel(ray, s), u};
}

// Distance from the pixel to a move / scale handle, measured like a distance to a plain axis line: the
// arrowhead and the scale box count from their edges, so they pick as generously as they are drawn.
double AxisHandleDistance(const GizmoRay& ray,
                          const pxr::GfVec3d& center,
                          const pxr::GfVec3d& axis,
                          double size,
                          bool scaleHandle,
                          double scale)
{
  const pxr::GfVec3d tip = center + axis * size;
  const RaySegmentResult shaft = RaySegmentDistance(ray, center, tip);
  const double lineHalfWidth = kGizmoLineHalfWidth * scale;

  double distance = shaft.pixelDistance;
  if (!scaleHandle && shaft.segmentParameter > 1.0 - kGizmoArrowLength) {
    const double head = (shaft.segmentParameter - (1.0 - kGizmoArrowLength)) / kGizmoArrowLength;
    distance -= std::max(kGizmoArrowHalfWidth * scale * (1.0 - head) - lineHalfWidth, 0.0);
  }

  if (scaleHandle) {
    // Square handle facing the camera: Chebyshev distance in the camera's screen axes.
    const double s = ClosestRayParameter(ray, tip);
    const pxr::GfVec3d delta = tip - (ray.origin + ray.direction * s);
    const double boxDistance = std::max(std::abs(delta * ray.screenRight), std::abs(delta * ray.screenUp)) /
                               WorldPerPixel(ray, s);
    distance = std::min(distance, boxDistance - (kGizmoScaleBoxHalfSize * scale - lineHalfWidth));
  }
  return distance;
}

// Pixel distance for one candidate ray parameter, refined into a ray/ring point pair.
double RingCandidateDistance(const GizmoRay& ray,
                             const pxr::GfVec3d& center,
                             const pxr::GfVec3d& axis,
                             const pxr::GfVec3d& fallback,
                             double radius,
                             double s)
{
  pxr::GfVec3d radial = ray.origin + ray.direction * std::max(s, 0.0) - center;
  radial -= axis * (radial * axis);
  const double radialLength = radial.GetLength();
  radial = radialLength > 1e-12 * radius ? radial / radialLength : fallback;

  const pxr::GfVec3d ringPoint = center + radial * radius;
  const double depth = ClosestRayParameter(ray, ringPoint);
  return (ray.origin + ray.direction * depth - ringPoint).GetLength() / WorldPerPixel(ray, depth);
}

// Distance from the pixel to a rotation ring, from the same candidates as the shader's RotationRing.
double RingDistance(
    const GizmoRay& ray, const pxr::GfVec3d& center, const pxr::GfVec3d& axis, int axisIndex, double radius)
{
  const pxr::GfVec3d fallback = axisIndex == 0 ? pxr::GfVec3d(0.0, 1.0, 0.0) : pxr::GfVec3d(1.0, 0.0, 0.0);
  double distance = std::numeric_limits<double>::max();

  const double facing = ray.direction * axis;
  if (std::abs(facing) > 1e-6 * ray.direction.GetLength()) {
    const double s = ((center - ray.origin) * axis) / facing;
    distance = std::min(distance, RingCandidateDistance(ray, center, axis, fallback, radius, s));
  }

  // In-plane parts of the ray, relative to the center: a + b * s.
  pxr::GfVec3d a = ray.origin - center;
  a -= axis * (a * axis);
  const pxr::GfVec3d b = ray.direction - axis * facing;
  const double bb = b * b;
  if (bb > 1e-12 * (ray.direction * ray.direction)) {
    const double ab = a * b;
    const double discriminant = ab * ab - bb * (a * a - radius * radius);
    if (discriminant >= 0.0) {
      const double root = std::sqrt(discriminant);
      distance = std::min(distance, RingCandidateDistance(ray, center, axis, fallback, radius, (-ab - root) / bb));
      distance = std::min(distance, RingCandidateDistance(ray, center, axis, fallback, radius, (-ab + root) / bb));
    }
    else {
      distance = std::min(distance, RingCandidateDistance(ray, center, axis, fallback, radius, -ab / bb));
    }
  }
  return distance;
}

}  // namespace

namespace wolfi::ui {

namespace {

}  // namespace

Viewport::Viewport()
{
  _header.label = "Viewport";

  const std::array<std::pair<ViewportTool, const char*>, 4> tools = {{{ViewportTool::Select, "Sel"},
                                                                      {ViewportTool::Move, "Move"},
                                                                      {ViewportTool::Rotate, "Rot"},
                                                                      {ViewportTool::Scale, "Scale"}}};
  for (size_t i = 0; i < tools.size(); ++i) {
    _toolButtons[i].SetSize(kToolButtonSize, kToolButtonSize);
    _toolButtons[i].label.text = tools[i].second;
    _toolButtons[i].onClick = [this, tool = tools[i].first] { _SelectTool(tool); };
  }

  _rendererButton.SetSize(144.0f, 22.0f);
  _rendererButton.label.text = "Renderer";

  _fpsCheckbox.SetSize(52.0f, 22.0f);
  _fpsCheckbox.text = "FPS";
  _fpsCheckbox.onToggle = [this](bool) { _ResetFrameStats(); };

  _navigationButton.SetSize(92.0f, 22.0f);
  _navigationButton.label.text = "Editor";
  _navigationButton.options = {"Editor", "Ego"};
  _navigationButton.onSelect = [this](int index) {
    _SelectNavigationMode(index == 1 ? ViewportNavigationMode::Ego : ViewportNavigationMode::Editor);
  };
}

Viewport::~Viewport() = default;

void Viewport::SetStage(pxr::UsdStageRefPtr stage)
{
  if (_stage == stage) {
    return;
  }

  wolfi::logging::Logger::Log("Setting stage in viewport");
  _stage = std::move(stage);
  _stageLights.SetStage(_stage);
  _cameraInitialized = false;
  if (_transformDragActive && _clipboard != nullptr) {
    _clipboard->CancelChange();
  }
  _transformDragActive = false;
  _selectionDragActive = false;
  _ClearOutput(_device);
  ++_pickGeneration;
  if (_backend != nullptr && !_backend->SetStage(_stage)) {
    // Recreated for the new stage by the next frame (see _EnsureBackend).
    _backend.reset();
  }
}

void Viewport::ReleaseRenderResources(render::VulkanDevice& device)
{
  _ClearOutput(&device);
  ++_pickGeneration;
  _backend.reset();
  Panel::ReleaseRenderResources(device);
}

void Viewport::OnRenderResourcesReady(render::VulkanDevice& /*device*/)
{
  wolfi::logging::Logger::Log("Viewport render resources are ready");
  _EnsureBackend();
}

void Viewport::RenderContent(render::VulkanDevice& device)
{
  static int frameCount = 0;
  ++frameCount;

  _EnsureBackend();
  // This runs every frame, so only report when the missing-renderer / missing-stage state changes.
  static bool loggedMissingBackend = false;
  static bool loggedMissingStage = false;
  if (_backend == nullptr && !loggedMissingBackend) {
    wolfi::logging::Logger::Error("RenderContent: no renderer is active");
  }
  loggedMissingBackend = _backend == nullptr;
  if (_stage == nullptr && !loggedMissingStage) {
    wolfi::logging::Logger::Log("RenderContent: no stage loaded");
  }
  loggedMissingStage = _stage == nullptr;
  if (_backend == nullptr || _stage == nullptr || device.GetHgi() == nullptr) {
    return;
  }

  const uint32_t width = std::max(_bounds.extent.width, 1u);
  const uint32_t height = std::max(_bounds.extent.height, 1u);

  if (!_cameraInitialized) {
    _ResetCameraToStage();
  }

  _viewMatrix.SetLookAt(_cameraEye, _cameraTarget, _cameraUp);
  _projectionMatrix = _ComputeProjectionMatrix(width, height);
  _ApplyPendingTransformDrag();
  _UpdateTransformGizmo();

  render::ViewportViewState state;
  state.width = width;
  state.height = height;
  state.viewMatrix = _viewMatrix;
  state.projectionMatrix = _projectionMatrix;
  state.clearColor = ViewportClearColor();
  state.guideSize = kViewportGuideSize;
  state.selectedPaths = scene::GetStageSelectedPrimPaths(_stage);
  state.cameraLight = _BuildCameraLight();
  if (_playbackState) {
    state.time = pxr::UsdTimeCode(_playbackState->GetCurrentFrame());
  }

  const render::ViewportFrame frame = _backend->Render(device, state);
  _compositeReady = false;
  if (frame.color != VK_NULL_HANDLE) {
    // The grid and the gizmo are drawn in the composite pass and use the depth for occlusion. Without depth
    // the color view fills the depth binding and the shader ignores it.
    _compositeDepthValid = frame.depth != VK_NULL_HANDLE;
    if (_viewportDescriptorSet == VK_NULL_HANDLE) {
      _viewportDescriptorSet = device.AllocateViewportDescriptorSet();
    }
    device.UpdateViewportDescriptor(
        _viewportDescriptorSet, frame.color, _compositeDepthValid ? frame.depth : frame.color);
    _compositeViewMatrix = frame.viewMatrix;
    _compositeProjectionMatrix = frame.projectionMatrix;
    _compositeReady = true;
  }
  else {
    _ClearOutput(&device);
    _compositeViewMatrix = _viewMatrix;
    _compositeProjectionMatrix = _projectionMatrix;
  }

  if (_fpsCheckbox.checked) {
    _RecordFrameTime();
  }
}

void Viewport::RecordRenderCommands(render::VulkanDevice& device)
{
  if (_compositeReady && _viewportDescriptorSet != VK_NULL_HANDLE) {
    const VkViewport viewport = GetViewport();
    const VkRect2D scissor = GetScissor();
    vkCmdSetViewport(GetCommandBuffer(), 0, 1, &viewport);
    vkCmdSetScissor(GetCommandBuffer(), 0, 1, &scissor);

    render::ViewportCompositeParams params;
    params.camera = render::BuildCameraRayFrame(_compositeViewMatrix, _compositeProjectionMatrix);
    params.depthValid = _compositeDepthValid;
    params.pixelScale = std::max(GetContentScale(), 1.0f);
    params.gridSpacing = static_cast<float>(kViewportGridSpacing);
    if (_transformGizmoVisible && _transformGizmoSize > 0.0) {
      // Camera-relative in double precision, so the shader keeps precision far from the origin.
      const pxr::GfVec3d eye = _compositeViewMatrix.GetInverse().ExtractTranslation();
      const pxr::GfVec3d center = _transformPivot - eye;
      for (int i = 0; i < 3; ++i) {
        params.gizmoCenter[i] = static_cast<float>(center[i]);
      }
      params.gizmoSize = static_cast<float>(_transformGizmoSize);
      params.gizmoMode = ToGizmoMode(_activeTool);
      params.gizmoHighlightedAxis = GizmoAxisIndex(_transformDragActive ? _activeTransformAxis : _hoveredTransformAxis);
    }
    device.RecordViewportComposite(GetCommandBuffer(), _viewportDescriptorSet, params);
  }

  Panel::RecordRenderCommands(device);
}

void Viewport::Draw()
{
  const float width = GetContentWidth();
  const float height = GetContentHeight();
  const float border = 2.0f;

  if (!_compositeReady) {
    Panel::Draw(0.0f, 0.0f, width, height, render::Color{0.11f, 0.12f, 0.15f, 1.0f});
  }

  Panel::Draw(0.0f, 0.0f, width, border, render::Color{0.28f, 0.33f, 0.42f, 1.0f});
  Panel::Draw(0.0f, 0.0f, border, height, render::Color{0.28f, 0.33f, 0.42f, 1.0f});

  DrawHeader();

  _LayoutControls();
  const float navigationLabelX = kControlsX;
  const float navigationLabelY = _header.size + kControlsTopMargin + (kControlsRowHeight - kControlTextSize) * 0.5f;
  DrawText(kNavigationLabel, navigationLabelX, navigationLabelY, kControlTextSize, kControlLabelColor);
  _navigationButton.Draw(*this);
  _fpsCheckbox.Draw(*this);
  _rendererButton.Draw(*this);
  if (_fpsCheckbox.checked) {
    _DrawFrameStats();
  }
  if (_backend != nullptr) {
    if (const std::string status = _backend->GetStatusText(); !status.empty()) {
      const float statusWidth = MeasureTextWidth(status, kControlTextSize);
      DrawText(status, (width - statusWidth) * 0.5f, height * 0.5f, kControlTextSize, kControlLabelColor);
    }
  }
  for (size_t i = 0; i < _toolButtons.size(); ++i) {
    _toolButtons[i].Draw(*this);
    const ViewportTool tool = static_cast<ViewportTool>(i);
    if (tool == _activeTool) {
      const Bounds& bounds = _toolButtons[i].GetBounds();
      Panel::Draw(
          bounds.x + 3.0f, bounds.y + 3.0f, 4.0f, bounds.height - 6.0f, render::Color{0.35f, 0.68f, 1.0f, 1.0f});
    }
  }
  _DrawSelectionBox();
  DrawHeaderDropdown();
}

void Viewport::OnCursorPos(double x, double y)
{
  Panel::OnCursorPos(x, y);

  const float localX = GetCursorLocalX();
  const float localY = GetCursorLocalY();
  _LayoutControls();
  for (Button& button : _toolButtons) {
    button.OnCursorPos(localX, localY);
  }
  _navigationButton.OnCursorPos(localX, localY);
  _rendererButton.OnCursorPos(localX, localY);
  _fpsCheckbox.OnCursorPos(localX, localY);

  if (_hasLastCursor) {
    const double dx = x - _lastCursorX;
    const double dy = y - _lastCursorY;
    if (_transformDragActive) {
      _UpdateTransformDrag(x, y);
    }
    else if (_selectionDragActive) {
      _selectionCurrentX = x;
      _selectionCurrentY = y;
      const double dragDx = _selectionCurrentX - _selectionStartX;
      const double dragDy = _selectionCurrentY - _selectionStartY;
      _selectionDragMoved = _selectionDragMoved ||
                            std::sqrt(dragDx * dragDx + dragDy * dragDy) > kSelectionDragThreshold;
    }
    else if (_cursorCaptured) {
      _ApplyEgoMouseLook(dx, dy);
    }
    else if (_dragMode == DragMode::Orbit) {
      _Orbit(dx, dy);
    }
    else if (_dragMode == DragMode::Pan) {
      _Pan(dx, dy);
    }
  }

  _lastCursorX = x;
  _lastCursorY = y;
  _hasLastCursor = true;
  _hoveredTransformAxis = _PickTransformAxis(x, y);
}

bool Viewport::OnMouseButton(int button, int action, int mods)
{
  if (HandleHeaderMouseButton(button, action, mods)) {
    return true;
  }

  const float localX = GetCursorLocalX();
  const float localY = GetCursorLocalY();
  const bool controlsCaptureClick = _PointerOverControls(localX, localY) || _navigationButton.IsOpen() ||
                                    _rendererButton.IsOpen();

  if (button == GLFW_MOUSE_BUTTON_LEFT && action == GLFW_RELEASE) {
    _leftButtonDown = false;
    if (_selectionDragActive) {
      _FinishSelectionDrag(_lastCursorX, _lastCursorY);
      return true;
    }
    if (_transformDragActive) {
      _ApplyPendingTransformDrag();
      _EndTransformDrag();
      return true;
    }
  }

  for (Button& toolButton : _toolButtons) {
    toolButton.OnMouseButton(button, action);
  }
  _navigationButton.OnMouseButton(button, action);
  _rendererButton.OnMouseButton(button, action);
  _fpsCheckbox.OnMouseButton(button, action);

  if (controlsCaptureClick) {
    return true;
  }
  if (!_PointerInContent(localX, localY)) {
    return false;
  }

  if (_navigationMode == ViewportNavigationMode::Ego) {
    if (button == GLFW_MOUSE_BUTTON_LEFT && action == GLFW_PRESS) {
      _SetCursorCaptured(true);
      return true;
    }
    return false;
  }

  if (button == GLFW_MOUSE_BUTTON_MIDDLE) {
    if (action == GLFW_PRESS) {
      _dragMode = (mods & GLFW_MOD_SHIFT) != 0 ? DragMode::Pan : DragMode::Orbit;
    }
    else if (action == GLFW_RELEASE) {
      _dragMode = DragMode::None;
    }
    return true;
  }

  if (button == GLFW_MOUSE_BUTTON_LEFT && action == GLFW_PRESS) {
    const bool ctrl = (mods & GLFW_MOD_CONTROL) != 0;
    if (_activeTool == ViewportTool::Select) {
      _BeginSelectionDrag(_lastCursorX, _lastCursorY, ctrl);
      return true;
    }

    const TransformAxis axis = _PickTransformAxis(_lastCursorX, _lastCursorY);
    if (axis != TransformAxis::None) {
      _BeginTransformDrag(axis, _lastCursorX, _lastCursorY);
      return true;
    }

    _leftButtonDown = true;
    _PickSelectedPrim(_lastCursorX, _lastCursorY, ctrl, true);
    // A left press in the viewport always acts: it picks or clears the selection.
    return true;
  }
  return false;
}

void Viewport::OnScroll(double yoffset)
{
  if (_navigationMode == ViewportNavigationMode::Editor) {
    _Zoom(yoffset);
  }
}

void Viewport::OnKey(int key, int action, int mods)
{
  if (key >= 0 && key <= GLFW_KEY_LAST) {
    if (action == GLFW_PRESS) {
      _keyDown[static_cast<size_t>(key)] = true;
    }
    else if (action == GLFW_RELEASE) {
      _keyDown[static_cast<size_t>(key)] = false;
    }
  }

  if (key == GLFW_KEY_ESCAPE && action == GLFW_PRESS) {
    _SetCursorCaptured(false);
    return;
  }

  if (_navigationMode != ViewportNavigationMode::Editor || (action != GLFW_PRESS && action != GLFW_REPEAT)) {
    return;
  }

  const bool ctrl = (mods & GLFW_MOD_CONTROL) != 0;
  switch (key) {
    case GLFW_KEY_HOME:
      _ResetCameraToStage();
      break;
    case GLFW_KEY_PERIOD:
    case GLFW_KEY_KP_DECIMAL: {
      const pxr::GfRange3d range = _ComputeSelectionRange(scene::GetStageSelectedPrimPaths(_stage));
      _FrameRange(range.IsEmpty() ? _ComputeStageRange() : range);
      break;
    }
    case GLFW_KEY_KP_1:
      _SetOrbitView(ctrl ? pxr::GfVec3d(0.0, 0.0, -1.0) : pxr::GfVec3d(0.0, 0.0, 1.0), pxr::GfVec3d(0.0, 1.0, 0.0));
      break;
    case GLFW_KEY_KP_3:
      _SetOrbitView(ctrl ? pxr::GfVec3d(-1.0, 0.0, 0.0) : pxr::GfVec3d(1.0, 0.0, 0.0), pxr::GfVec3d(0.0, 1.0, 0.0));
      break;
    case GLFW_KEY_KP_7:
      _SetOrbitView(ctrl ? pxr::GfVec3d(0.0, -1.0, 0.0) : pxr::GfVec3d(0.0, 1.0, 0.0),
                    ctrl ? pxr::GfVec3d(0.0, 0.0, 1.0) : pxr::GfVec3d(0.0, 0.0, -1.0));
      break;
    case GLFW_KEY_KP_5:
      _orthographic = !_orthographic;
      break;
    case GLFW_KEY_KP_ADD:
      _Zoom(1.0);
      break;
    case GLFW_KEY_KP_SUBTRACT:
      _Zoom(-1.0);
      break;
    default:
      break;
  }
}

void Viewport::OnTick(double deltaSeconds)
{
  // Render settings edited in Edit > Preferences (or a reloaded settings file) reach the renderer here.
  if (_backend != nullptr && _appliedSettingsRevision != app::Settings::Get().GetRevision()) {
    _ApplyRendererSettings();
  }

  if (_navigationMode != ViewportNavigationMode::Ego || !_cursorCaptured || deltaSeconds <= 0.0) {
    return;
  }

  pxr::GfVec3d movement(0.0);
  const pxr::GfVec3d forward = _Forward();
  const pxr::GfVec3d right = _Right();

  if (_keyDown[GLFW_KEY_W]) {
    movement += forward;
  }
  if (_keyDown[GLFW_KEY_S]) {
    movement -= forward;
  }
  if (_keyDown[GLFW_KEY_D]) {
    movement += right;
  }
  if (_keyDown[GLFW_KEY_A]) {
    movement -= right;
  }
  if (_keyDown[GLFW_KEY_SPACE]) {
    movement += _cameraUp;
  }
  if (_keyDown[GLFW_KEY_C]) {
    movement -= _cameraUp;
  }

  if (movement.GetLength() < 1e-8) {
    return;
  }

  const double speedMultiplier = (_keyDown[GLFW_KEY_LEFT_SHIFT] || _keyDown[GLFW_KEY_RIGHT_SHIFT]) ? 1.0 : 0.05;
  const double speed = std::max(_sceneSize * 0.35, 1.0) * speedMultiplier;
  const pxr::GfVec3d delta = movement.GetNormalized() * speed * deltaSeconds;
  _cameraEye += delta;
  _cameraTarget += delta;
  _orbitPivot += delta;
}

pxr::GfRange3d Viewport::_ComputeStageRange() const
{
  if (_stage == nullptr) {
    return pxr::GfRange3d();
  }

  const pxr::TfTokenVector purposes = {pxr::UsdGeomTokens->default_, pxr::UsdGeomTokens->render};
  pxr::UsdGeomBBoxCache bboxCache(pxr::UsdTimeCode::Default(), purposes, true);
  return bboxCache.ComputeWorldBound(_stage->GetPseudoRoot()).ComputeAlignedRange();
}

pxr::GfRange3d Viewport::_ComputePrimRange(const pxr::SdfPath& path) const
{
  if (_stage == nullptr || path.IsEmpty()) {
    return pxr::GfRange3d();
  }

  const pxr::UsdPrim prim = _stage->GetPrimAtPath(path);
  if (!prim.IsValid()) {
    return pxr::GfRange3d();
  }

  const pxr::TfTokenVector purposes = {pxr::UsdGeomTokens->default_, pxr::UsdGeomTokens->render};
  pxr::UsdGeomBBoxCache bboxCache(pxr::UsdTimeCode::Default(), purposes, true);
  return bboxCache.ComputeWorldBound(prim).ComputeAlignedRange();
}

pxr::GfRange3d Viewport::_ComputeSelectionRange(const pxr::SdfPathVector& paths) const
{
  pxr::GfRange3d combined;
  for (const pxr::SdfPath& path : paths) {
    const pxr::GfRange3d range = _ComputePrimRange(path);
    if (!range.IsEmpty()) {
      combined.UnionWith(range);
    }
  }
  return combined;
}

pxr::GfVec3d Viewport::_Forward() const
{
  return Normalized(_cameraTarget - _cameraEye, pxr::GfVec3d(0.0, 0.0, -1.0));
}

pxr::GfVec3d Viewport::_Right() const
{
  return pxr::GfCross(_Forward(), _cameraUp).GetNormalized();
}

bool Viewport::_PointerInContent(float localX, float localY) const
{
  return localX >= 0.0f && localY >= _header.size && localX <= GetContentWidth() && localY <= GetContentHeight();
}

bool Viewport::_PointerOverControls(float localX, float localY) const
{
  const bool overToolButton = std::any_of(
      _toolButtons.begin(), _toolButtons.end(), [&](const Button& button) { return button.Contains(localX, localY); });
  return overToolButton || _navigationButton.Contains(localX, localY) || _rendererButton.Contains(localX, localY) ||
         _fpsCheckbox.Contains(localX, localY);
}

pxr::GfMatrix4d Viewport::_ComputeProjectionMatrix(uint32_t width, uint32_t height) const
{
  const double aspect = static_cast<double>(std::max(width, 1u)) / static_cast<double>(std::max(height, 1u));
  const double sceneExtent = std::max(_sceneSize, 1.0);
  const double nearPlane = std::max(0.001, _orbitDistance - sceneExtent * 4.0);
  const double farPlane = std::max(nearPlane + 100.0, _orbitDistance + sceneExtent * 8.0);

  pxr::GfFrustum frustum;
  if (_orthographic) {
    const double halfHeight = std::max(_orthoHeight, 0.01) * 0.5;
    const double halfWidth = halfHeight * aspect;
    frustum.SetOrthographic(-halfWidth, halfWidth, -halfHeight, halfHeight, nearPlane, farPlane);
  }
  else {
    frustum.SetPerspective(kPerspectiveFov, aspect, nearPlane, farPlane);
  }
  return frustum.ComputeProjectionMatrix();
}

Viewport::DisplayedCamera Viewport::_DisplayedCamera() const
{
  const pxr::GfMatrix4d& projection = _compositeProjectionMatrix;
  // Gf uses row vectors: the rows of the inverse view matrix are the camera's world-space basis and origin.
  const pxr::GfMatrix4d cameraToWorld = _compositeViewMatrix.GetInverse();
  DisplayedCamera camera;
  camera.eye = cameraToWorld.ExtractTranslation();
  camera.right = cameraToWorld.GetRow3(0).GetNormalized();
  camera.up = cameraToWorld.GetRow3(1).GetNormalized();
  camera.forward = -cameraToWorld.GetRow3(2).GetNormalized();
  camera.halfWidth = 1.0 / projection[0][0];
  camera.halfHeight = 1.0 / projection[1][1];
  camera.orthographic = std::abs(projection[3][3]) > 0.5;
  return camera;
}

pxr::GfMatrix4d Viewport::_ComputePickProjectionMatrix() const
{
  const DisplayedCamera camera = _DisplayedCamera();
  const double sceneExtent = std::max(_sceneSize, 1.0);
  const double nearPlane = 0.001;
  const double farPlane = std::max(sceneExtent * 10.0, _orbitDistance + sceneExtent * 8.0);

  pxr::GfFrustum frustum;
  if (camera.orthographic) {
    const double pickSize = std::max(camera.halfHeight * 0.02, 0.01);
    frustum.SetOrthographic(-pickSize, pickSize, -pickSize, pickSize, nearPlane, farPlane);
  }
  else {
    frustum.SetPerspective(1.0, 1.0, nearPlane, farPlane);
  }
  return frustum.ComputeProjectionMatrix();
}

pxr::GfMatrix4d Viewport::_ComputeBoxPickProjectionMatrix(double x0, double y0, double x1, double y1) const
{
  const double width = static_cast<double>(std::max(_bounds.extent.width, 1u));
  const double height = static_cast<double>(std::max(_bounds.extent.height, 1u));
  const double minX = std::clamp((std::min(x0, x1) - static_cast<double>(_bounds.offset.x)) / width, 0.0, 1.0);
  const double maxX = std::clamp((std::max(x0, x1) - static_cast<double>(_bounds.offset.x)) / width, 0.0, 1.0);
  const double minY = std::clamp((std::min(y0, y1) - static_cast<double>(_bounds.offset.y)) / height, 0.0, 1.0);
  const double maxY = std::clamp((std::max(y0, y1) - static_cast<double>(_bounds.offset.y)) / height, 0.0, 1.0);

  const double sceneExtent = std::max(_sceneSize, 1.0);
  const double nearPlane = 0.001;
  const double farPlane = std::max(sceneExtent * 10.0, _orbitDistance + sceneExtent * 8.0);

  // The part of the displayed image plane inside the rectangle.
  const DisplayedCamera camera = _DisplayedCamera();
  const double left = camera.halfWidth * (2.0 * minX - 1.0);
  const double right = camera.halfWidth * (2.0 * maxX - 1.0);
  const double top = camera.halfHeight * (1.0 - 2.0 * minY);
  const double bottom = camera.halfHeight * (1.0 - 2.0 * maxY);

  pxr::GfFrustum frustum;
  if (camera.orthographic) {
    frustum.SetOrthographic(left, right, bottom, top, nearPlane, farPlane);
  }
  else {
    frustum.SetWindow(pxr::GfRange2d(pxr::GfVec2d(left, bottom), pxr::GfVec2d(right, top)));
    frustum.SetNearFar(pxr::GfRange1d(nearPlane, farPlane));
    frustum.SetProjectionType(pxr::GfFrustum::Perspective);
  }
  return frustum.ComputeProjectionMatrix();
}

bool Viewport::_ProjectWorldToScreen(const pxr::GfVec3d& point, pxr::GfVec3d* screen) const
{
  const pxr::GfVec4d clip = pxr::GfVec4d(point[0], point[1], point[2], 1.0) * _compositeViewMatrix *
                            _compositeProjectionMatrix;
  if (std::abs(clip[3]) < 1e-8) {
    return false;
  }

  const double ndcX = clip[0] / clip[3];
  const double ndcY = clip[1] / clip[3];
  const double ndcZ = clip[2] / clip[3];
  if (ndcZ < -1.0 || ndcZ > 1.0) {
    return false;
  }

  const double width = static_cast<double>(std::max(_bounds.extent.width, 1u));
  const double height = static_cast<double>(std::max(_bounds.extent.height, 1u));
  *screen = pxr::GfVec3d(static_cast<double>(_bounds.offset.x) + (ndcX * 0.5 + 0.5) * width,
                         static_cast<double>(_bounds.offset.y) + (1.0 - (ndcY * 0.5 + 0.5)) * height,
                         ndcZ);
  return true;
}

pxr::GfVec3d Viewport::_ComputePickRay(double x, double y) const
{
  const DisplayedCamera camera = _DisplayedCamera();
  if (camera.orthographic) {
    return camera.forward;
  }

  const double width = static_cast<double>(std::max(_bounds.extent.width, 1u));
  const double height = static_cast<double>(std::max(_bounds.extent.height, 1u));
  const double ndcX = ((x - static_cast<double>(_bounds.offset.x)) / width) * 2.0 - 1.0;
  const double ndcY = 1.0 - ((y - static_cast<double>(_bounds.offset.y)) / height) * 2.0;
  const pxr::GfVec3d ray = camera.forward + camera.right * (ndcX * camera.halfWidth) +
                           camera.up * (ndcY * camera.halfHeight);
  return Normalized(ray, camera.forward);
}

pxr::GfVec3d Viewport::_ComputePickEye(double x, double y) const
{
  const DisplayedCamera camera = _DisplayedCamera();
  if (!camera.orthographic) {
    return camera.eye;
  }

  const double width = static_cast<double>(std::max(_bounds.extent.width, 1u));
  const double height = static_cast<double>(std::max(_bounds.extent.height, 1u));
  const double ndcX = ((x - static_cast<double>(_bounds.offset.x)) / width) * 2.0 - 1.0;
  const double ndcY = 1.0 - ((y - static_cast<double>(_bounds.offset.y)) / height) * 2.0;
  return camera.eye + camera.right * (ndcX * camera.halfWidth) + camera.up * (ndcY * camera.halfHeight);
}

bool Viewport::_IntersectPlane(
    double x, double y, const pxr::GfVec3d& planePoint, const pxr::GfVec3d& planeNormal, pxr::GfVec3d* hit) const
{
  if (hit == nullptr || planeNormal.GetLength() < 1e-8) {
    return false;
  }

  const pxr::GfVec3d eye = _ComputePickEye(x, y);
  const pxr::GfVec3d ray = _ComputePickRay(x, y);
  const double denom = ray * planeNormal;
  if (std::abs(denom) < 1e-8) {
    return false;
  }

  const double t = ((planePoint - eye) * planeNormal) / denom;
  if (t < 0.0) {
    return false;
  }

  *hit = eye + ray * t;
  return true;
}

void Viewport::_ResetCameraToStage()
{
  _FrameRange(_ComputeStageRange());
}

TransformAxis Viewport::_PickTransformAxis(double x, double y) const
{
  // The gizmo as last drawn (see _UpdateTransformGizmo and RecordRenderCommands).
  if (_activeTool == ViewportTool::Select || !_transformGizmoVisible || _transformGizmoSize <= 0.0) {
    return TransformAxis::None;
  }

  const double width = static_cast<double>(std::max(_bounds.extent.width, 1u));
  const double height = static_cast<double>(std::max(_bounds.extent.height, 1u));
  const double ndcX = ((x - static_cast<double>(_bounds.offset.x)) / width) * 2.0 - 1.0;
  const double ndcY = 1.0 - ((y - static_cast<double>(_bounds.offset.y)) / height) * 2.0;
  const GizmoRay ray = BuildGizmoRay(_compositeViewMatrix, _compositeProjectionMatrix, ndcX, ndcY, width);
  const pxr::GfVec3d center = _transformPivot - ray.eye;
  const double scale = std::max(static_cast<double>(GetContentScale()), 1.0);

  constexpr std::array<TransformAxis, 3> kAxes = {TransformAxis::X, TransformAxis::Y, TransformAxis::Z};
  double bestDistance = kGizmoHitThreshold * scale;
  TransformAxis bestAxis = TransformAxis::None;
  for (int i = 0; i < 3; ++i) {
    const pxr::GfVec3d axis = AxisVector(kAxes[i]);
    const double distance = _activeTool == ViewportTool::Rotate ?
                                RingDistance(ray, center, axis, i, _transformGizmoSize) :
                                AxisHandleDistance(
                                    ray, center, axis, _transformGizmoSize, _activeTool == ViewportTool::Scale, scale);
    if (distance < bestDistance) {
      bestDistance = distance;
      bestAxis = kAxes[i];
    }
  }
  return bestAxis;
}

void Viewport::_UpdateTransformGizmo()
{
  const pxr::SdfPathVector selectedPaths = scene::GetStageSelectedPrimPaths(_stage);
  const pxr::GfRange3d range = _ComputeSelectionRange(selectedPaths);
  if (selectedPaths.empty() || range.IsEmpty() || _activeTool == ViewportTool::Select) {
    _transformGizmoVisible = false;
    return;
  }

  // Drawn by the composite pass (RecordRenderCommands); only the pivot and size live here. The pivot follows
  // the selection, but the size holds still while a drag is active and is refit once it ends.
  _transformPivot = range.GetMidpoint();
  if (!_transformDragActive) {
    _transformGizmoSize = _ComputeTransformGizmoSize(range);
  }
  _transformGizmoVisible = true;
}

double Viewport::_ComputeTransformGizmoSize(const pxr::GfRange3d& range) const
{
  // World size of one pixel at the pivot's depth, from the center ray of the current camera.
  const double width = static_cast<double>(std::max(_bounds.extent.width, 1u));
  const GizmoRay ray = BuildGizmoRay(_viewMatrix, _projectionMatrix, 0.0, 0.0, width);
  const double pivotDepth = (range.GetMidpoint() - ray.eye) * ray.direction;
  const double scale = std::max(static_cast<double>(GetContentScale()), 1.0);
  const double minimumSize = kGizmoMinimumScreenSize * scale * WorldPerPixel(ray, pivotDepth);
  return std::max(GizmoSizeForRange(range, _sceneSize), minimumSize);
}

void Viewport::_DrawSelectionBox()
{
  if (!_selectionDragActive || !_selectionDragMoved) {
    return;
  }

  const float x0 = ToLocalX(std::min(_selectionStartX, _selectionCurrentX));
  const float y0 = ToLocalY(std::min(_selectionStartY, _selectionCurrentY));
  const float x1 = ToLocalX(std::max(_selectionStartX, _selectionCurrentX));
  const float y1 = ToLocalY(std::max(_selectionStartY, _selectionCurrentY));
  const Bounds box{x0, y0, std::max(x1 - x0, 1.0f), std::max(y1 - y0, 1.0f)};
  Panel::Draw(box, render::Color{0.25f, 0.48f, 0.90f, 0.18f});
  DrawBorder(box, 2.0f, render::Color{0.35f, 0.68f, 1.0f, 0.9f});
}

void Viewport::_FrameRange(const pxr::GfRange3d& range)
{
  const pxr::GfVec3d center = range.IsEmpty() ? pxr::GfVec3d(0.0) : range.GetMidpoint();
  double sceneSize = range.IsEmpty() ? 10.0 : range.GetSize().GetLength();
  if (sceneSize < 1e-6) {
    sceneSize = 10.0;
  }

  _sceneSize = sceneSize;
  _orbitPivot = center;
  _orbitDistance = sceneSize * 1.5;
  _orthoHeight = sceneSize * 1.2;
  _cameraTarget = center;
  // Look at the content from above, mostly from the +Z side.
  _cameraEye = center + pxr::GfVec3d(0.2, 0.1, 0.7) * _orbitDistance;
  _cameraUp = CameraUpFromForward(_Forward());
  _cameraInitialized = true;
  _SyncAnglesFromCamera();
}

void Viewport::_SetOrbitView(const pxr::GfVec3d& directionFromPivot, const pxr::GfVec3d& up)
{
  _orbitDistance = std::max((_cameraEye - _orbitPivot).GetLength(), 0.1);
  const pxr::GfVec3d direction = Normalized(directionFromPivot, pxr::GfVec3d(0.0, 0.0, 1.0));
  _cameraEye = _orbitPivot + direction * _orbitDistance;
  _cameraTarget = _orbitPivot;
  _cameraUp = CameraUpFromForward(-direction, up);
  _SyncAnglesFromCamera();
}

void Viewport::_Zoom(double steps)
{
  if (_orthographic) {
    _orthoHeight = std::clamp(_orthoHeight * std::pow(kZoomBase, steps), 0.01, std::max(_sceneSize * 100.0, 100.0));
    return;
  }

  _orbitDistance = std::max(_orbitDistance * std::pow(kZoomBase, steps), 0.01);
  const pxr::GfVec3d forward = _Forward();
  _cameraEye = _cameraTarget - forward * _orbitDistance;
}

void Viewport::_Pan(double dx, double dy)
{
  const double scale = (_orthographic ? _orthoHeight : _orbitDistance) * kPanSensitivity;
  const pxr::GfVec3d delta = _Right() * (-dx * scale) + _cameraUp * (dy * scale);
  _cameraEye += delta;
  _cameraTarget += delta;
  _orbitPivot += delta;
}

void Viewport::_Orbit(double dx, double dy)
{
  _SyncAnglesFromCamera();
  _yaw -= dx * kOrbitSensitivity;
  _pitch = std::clamp(_pitch + dy * kOrbitSensitivity, kMinPitch, kMaxPitch);
  const pxr::GfVec3d forward = ForwardFromAngles(_yaw, _pitch);
  _orbitDistance = std::max((_cameraEye - _orbitPivot).GetLength(), 0.1);
  _cameraTarget = _orbitPivot;
  _cameraEye = _orbitPivot - forward * _orbitDistance;
  _cameraUp = CameraUpFromForward(forward);
}

void Viewport::_SyncAnglesFromCamera()
{
  const pxr::GfVec3d forward = _Forward();
  _pitch = std::clamp(std::asin(std::clamp(forward[1], -1.0, 1.0)), kMinPitch, kMaxPitch);
  _yaw = std::atan2(forward[0], -forward[2]);
  _orbitDistance = std::max((_cameraEye - _orbitPivot).GetLength(), 0.1);
}

void Viewport::_ApplyEgoMouseLook(double dx, double dy)
{
  _yaw += dx * kMouseLookSensitivity;
  _pitch = std::clamp(_pitch - dy * kMouseLookSensitivity, kMinPitch, kMaxPitch);
  const pxr::GfVec3d forward = ForwardFromAngles(_yaw, _pitch);
  _cameraTarget = _cameraEye + forward;
  _cameraUp = CameraUpFromForward(forward);
}

void Viewport::_SetCursorCaptured(bool captured)
{
  if (_cursorCaptured == captured) {
    return;
  }

  _cursorCaptured = captured;
  _hasLastCursor = false;
  NotifyCursorCaptureChanged(captured);
}

void Viewport::_PickSelectedPrim(double x, double y, bool toggle, bool dragOnHit)
{
  if (_backend == nullptr || _stage == nullptr) {
    return;
  }

  const DisplayedCamera camera = _DisplayedCamera();
  const pxr::GfVec3d pickEye = _ComputePickEye(x, y);
  const pxr::GfVec3d pickRay = _ComputePickRay(x, y);
  render::ViewportPickRequest request;
  request.viewMatrix.SetLookAt(pickEye, pickEye + pickRay, camera.up);
  request.projectionMatrix = _ComputePickProjectionMatrix();

  _backend->Pick(request,
                 [this, x, y, toggle, dragOnHit, generation = _pickGeneration](const pxr::SdfPathVector& paths) {
                   if (generation != _pickGeneration) {
                     return;
                   }
                   if (paths.empty()) {
                     if (!toggle) {
                       scene::ClearStageSelectedPrimPath(_stage);
                     }
                     return;
                   }
                   if (toggle) {
                     scene::ToggleStageSelectedPrimPath(_stage, paths.front());
                   }
                   else {
                     scene::SetStageSelectedPrimPath(_stage, paths.front());
                   }
                   if (dragOnHit && _leftButtonDown) {
                     _BeginTransformDrag(TransformAxis::Free, x, y);
                   }
                 });
}

void Viewport::_BoxSelectPrims(double x0, double y0, double x1, double y1, bool additive)
{
  if (_backend == nullptr || _stage == nullptr) {
    return;
  }

  render::ViewportPickRequest request;
  request.viewMatrix = _compositeViewMatrix;
  request.projectionMatrix = _ComputeBoxPickProjectionMatrix(x0, y0, x1, y1);
  request.allPrims = true;

  _backend->Pick(request, [this, additive, generation = _pickGeneration](const pxr::SdfPathVector& paths) {
    if (generation != _pickGeneration) {
      return;
    }
    pxr::SdfPathVector selected = additive ? scene::GetStageSelectedPrimPaths(_stage) : pxr::SdfPathVector();
    for (const pxr::SdfPath& path : paths) {
      if (path.IsEmpty() || !_stage->GetPrimAtPath(path).IsValid()) {
        continue;
      }
      if (std::find(selected.begin(), selected.end(), path) == selected.end()) {
        selected.push_back(path);
      }
    }
    scene::SetStageSelectedPrimPaths(_stage, selected);
  });
}

void Viewport::_BeginSelectionDrag(double x, double y, bool additive)
{
  _selectionDragActive = true;
  _selectionDragMoved = false;
  _selectionDragAdditive = additive;
  _selectionStartX = x;
  _selectionStartY = y;
  _selectionCurrentX = x;
  _selectionCurrentY = y;
}

void Viewport::_FinishSelectionDrag(double x, double y)
{
  const bool moved = _selectionDragMoved;
  const bool additive = _selectionDragAdditive;
  const double startX = _selectionStartX;
  const double startY = _selectionStartY;
  _selectionDragActive = false;
  _selectionDragMoved = false;
  if (moved) {
    _BoxSelectPrims(startX, startY, x, y, additive);
  }
  else {
    _PickSelectedPrim(x, y, additive, false);
  }
}

void Viewport::_BeginTransformDrag(TransformAxis axis, double x, double y)
{
  if (_stage == nullptr || axis == TransformAxis::None) {
    return;
  }

  const pxr::SdfPathVector selectedPaths = scene::GetStageSelectedPrimPaths(_stage);
  if (selectedPaths.empty()) {
    return;
  }

  const pxr::GfRange3d range = _ComputeSelectionRange(selectedPaths);
  if (range.IsEmpty()) {
    return;
  }

  _transformPivot = range.GetMidpoint();
  _transformStartPivot = _transformPivot;
  if (!_transformGizmoVisible) {
    _transformGizmoSize = _ComputeTransformGizmoSize(range);
  }
  _transformDragPlaneNormal = Normalized(_Forward(), pxr::GfVec3d(0.0, 0.0, 1.0));
  if (!_IntersectPlane(x, y, _transformStartPivot, _transformDragPlaneNormal, &_transformStartPlaneHit)) {
    _transformStartPlaneHit = _transformStartPivot;
  }
  if (!_ProjectWorldToScreen(_transformStartPivot, &_transformStartPivotScreen)) {
    _transformStartPivotScreen = pxr::GfVec3d(x, y, 0.0);
  }
  _transformStartCursorScreen = pxr::GfVec3d(x, y, 0.0);
  _transformStartRight = _Right();
  _transformStartUp = _cameraUp;
  _transformStartForward = _Forward();

  _transformDragEntries.clear();
  pxr::UsdGeomXformCache xformCache(pxr::UsdTimeCode::Default());
  for (const pxr::SdfPath& path : selectedPaths) {
    const pxr::UsdPrim prim = _stage->GetPrimAtPath(path);
    const pxr::UsdGeomXformable xformable(prim);
    if (!xformable.GetPrim().IsValid()) {
      wolfi::logging::Logger::Warning("Skipping non-transformable selection: " + path.GetString());
      continue;
    }
    _transformDragEntries.push_back(
        {path, xformCache.GetParentToWorldTransform(prim), xformCache.GetLocalToWorldTransform(prim)});
  }

  if (_transformDragEntries.empty()) {
    return;
  }

  _activeTransformAxis = axis;
  _transformStartX = x;
  _transformStartY = y;
  _pendingTransformDelta = pxr::GfMatrix4d(1.0);
  _hasPendingTransformDelta = false;
  _transformDragActive = true;

  if (_clipboard != nullptr) {
    const char* label = _activeTool == ViewportTool::Rotate ? "Rotate" :
                        _activeTool == ViewportTool::Scale  ? "Scale" :
                                                              "Move";
    _clipboard->BeginChange(label);
  }
}

void Viewport::_UpdateTransformDrag(double x, double y)
{
  if (!_transformDragActive || _activeTransformAxis == TransformAxis::None) {
    return;
  }

  pxr::GfMatrix4d delta(1.0);

  if (_activeTool == ViewportTool::Move) {
    pxr::GfVec3d currentHit;
    if (_IntersectPlane(x, y, _transformStartPivot, _transformDragPlaneNormal, &currentHit)) {
      const pxr::GfVec3d planeDelta = currentHit - _transformStartPlaneHit;
      pxr::GfVec3d translation(0.0);
      if (_activeTransformAxis == TransformAxis::Free) {
        translation = planeDelta;
      }
      else {
        const pxr::GfVec3d axis = AxisVector(_activeTransformAxis);
        translation = axis * (planeDelta * axis);
      }
      delta.SetTranslate(translation);
    }
  }
  else if (_activeTool == ViewportTool::Rotate) {
    if (_activeTransformAxis == TransformAxis::Free) {
      const double dx = x - _transformStartX;
      const double dy = y - _transformStartY;
      const double angleX = dy * kTransformRotateDegreesPerPixel;
      const double angleY = dx * kTransformRotateDegreesPerPixel;

      pxr::GfMatrix4d pitch(1.0);
      pxr::GfMatrix4d yaw(1.0);
      pitch.SetRotate(pxr::GfRotation(_transformStartRight, angleX));
      yaw.SetRotate(pxr::GfRotation(_transformStartUp, angleY));
      delta = pitch * yaw;
    }
    else {
      pxr::GfVec3d startVector = _transformStartCursorScreen - _transformStartPivotScreen;
      pxr::GfVec3d currentVector = pxr::GfVec3d(x, y, 0.0) - _transformStartPivotScreen;
      startVector[2] = 0.0;
      currentVector[2] = 0.0;

      double scalar = 0.0;
      const double startLength = startVector.GetLength();
      const double currentLength = currentVector.GetLength();
      if (startLength > kTransformScreenVectorEpsilon && currentLength > kTransformScreenVectorEpsilon) {
        startVector /= startLength;
        currentVector /= currentLength;
        const double cross = startVector[0] * currentVector[1] - startVector[1] * currentVector[0];
        const double dot = std::clamp(startVector * currentVector, -1.0, 1.0);
        scalar = std::atan2(cross, dot) / kDegToRad;
      }
      else {
        const pxr::GfVec3d drag(x - _transformStartX, y - _transformStartY, 0.0);
        scalar = (drag[0] + drag[1]) * 0.5 * kTransformRotateDegreesPerPixel;
      }
      delta.SetRotate(pxr::GfRotation(AxisVector(_activeTransformAxis), scalar));
    }
  }
  else if (_activeTool == ViewportTool::Scale) {
    const pxr::GfVec3d drag(x - _transformStartX, y - _transformStartY, 0.0);
    double scalar = 0.0;
    if (_activeTransformAxis == TransformAxis::Free) {
      scalar = (drag[0] - drag[1]) * 0.5 * kTransformScalePerPixel;
    }
    else {
      pxr::GfVec3d axisScreen;
      pxr::GfVec3d screenDir;
      if (_ProjectWorldToScreen(_transformStartPivot +
                                    AxisVector(_activeTransformAxis) * std::max(_transformGizmoSize, 0.001),
                                &axisScreen))
      {
        screenDir = axisScreen - _transformStartPivotScreen;
        screenDir[2] = 0.0;
      }

      const double screenLength = screenDir.GetLength();
      if (screenLength > kTransformScreenVectorEpsilon) {
        screenDir /= screenLength;
        scalar = (drag * screenDir) * kTransformScalePerPixel;
      }
      else {
        scalar = (drag[0] + drag[1]) * 0.5 * kTransformScalePerPixel;
      }
    }

    const double factor = std::max(0.05, 1.0 + scalar);
    if (_activeTransformAxis == TransformAxis::Free) {
      delta.SetScale(pxr::GfVec3d(factor, factor, factor));
    }
    else {
      pxr::GfVec3d scale(1.0, 1.0, 1.0);
      if (_activeTransformAxis == TransformAxis::X) {
        scale[0] = factor;
      }
      else if (_activeTransformAxis == TransformAxis::Y) {
        scale[1] = factor;
      }
      else if (_activeTransformAxis == TransformAxis::Z) {
        scale[2] = factor;
      }
      delta.SetScale(scale);
    }
  }

  _pendingTransformDelta = delta;
  _hasPendingTransformDelta = true;
}

void Viewport::_EndTransformDrag()
{
  // Records the whole drag as one change; drags that did not modify the stage are skipped.
  if (_transformDragActive && _clipboard != nullptr) {
    _clipboard->CommitChange();
  }
  _hasPendingTransformDelta = false;
  _pendingTransformDelta = pxr::GfMatrix4d(1.0);
  _transformDragActive = false;
  _activeTransformAxis = TransformAxis::None;
  _transformDragEntries.clear();
}

void Viewport::_ApplyPendingTransformDrag()
{
  if (!_transformDragActive || !_hasPendingTransformDelta) {
    return;
  }

  _ApplyTransformDrag(_pendingTransformDelta);
  _hasPendingTransformDelta = false;
}

void Viewport::_ApplyTransformDrag(const pxr::GfMatrix4d& delta)
{
  if (_stage == nullptr || _activeTransformAxis == TransformAxis::None) {
    return;
  }

  if (_activeTool != ViewportTool::Move && _activeTool != ViewportTool::Rotate && _activeTool != ViewportTool::Scale) {
    return;
  }

  pxr::GfMatrix4d toPivot(1.0);
  pxr::GfMatrix4d fromPivot(1.0);
  toPivot.SetTranslate(-_transformStartPivot);
  fromPivot.SetTranslate(_transformStartPivot);

  for (const TransformDragEntry& entry : _transformDragEntries) {
    pxr::GfMatrix4d desiredWorld = entry.localToWorld;
    if (_activeTool == ViewportTool::Move) {
      desiredWorld = entry.localToWorld * delta;
    }
    else {
      desiredWorld = entry.localToWorld * toPivot * delta * fromPivot;
    }
    const pxr::GfMatrix4d desiredLocal = desiredWorld / entry.parentToWorld;
    _AuthorLocalTransform(entry.path, desiredLocal);
  }
}

void Viewport::_AuthorLocalTransform(const pxr::SdfPath& path, const pxr::GfMatrix4d& localTransform)
{
  if (_stage == nullptr || path.IsEmpty()) {
    return;
  }

  const pxr::UsdPrim prim = _stage->GetPrimAtPath(path);
  const pxr::UsdGeomXformable xformable(prim);
  if (!xformable.GetPrim().IsValid()) {
    wolfi::logging::Logger::Warning("Skipping non-transformable selection: " + path.GetString());
    return;
  }

  pxr::UsdGeomXformOp matrixOp = xformable.MakeMatrixXform();
  matrixOp.Set(localTransform);
}

void Viewport::_SelectNavigationMode(ViewportNavigationMode mode)
{
  if (_navigationMode == mode) {
    return;
  }

  _navigationMode = mode;
  _navigationButton.label.text = _navigationMode == ViewportNavigationMode::Ego ? "Ego" : "Editor";
  _dragMode = DragMode::None;
  if (_navigationMode != ViewportNavigationMode::Ego) {
    _SetCursorCaptured(false);
  }
  _SyncAnglesFromCamera();
}

std::optional<hydra::WolfiHydraCameraLight> Viewport::_BuildCameraLight()
{
  // The camera light only lives in this viewport's renderer. It is never authored on the shared USD stage,
  // and is only used while the stage provides no lights of its own.
  if (_stageLights.HasLights()) {
    return std::nullopt;
  }

  const pxr::GfMatrix4d offset = pxr::GfMatrix4d().SetTranslate(
      pxr::GfVec3d(0.0, _sceneSize * kCameraLightOffsetRatio, 0.0));
  hydra::WolfiHydraCameraLight light;
  light.transform = offset * _viewMatrix.GetInverse();
  light.radius = static_cast<float>(_sceneSize * kCameraLightRadiusRatio);
  // Scale power for distance falloff at the framing distance.
  light.intensity = static_cast<float>(_sceneSize * _sceneSize);
  light.coneAngle = kCameraLightConeAngle;
  light.coneSoftness = kCameraLightConeSoftness;
  return light;
}

void Viewport::_ClearOutput(render::VulkanDevice* device)
{
  if (device != nullptr && _viewportDescriptorSet != VK_NULL_HANDLE) {
    device->FreeDescriptorSet(_viewportDescriptorSet);
  }
  _viewportDescriptorSet = VK_NULL_HANDLE;
  _compositeReady = false;
}

void Viewport::_EnsureBackend()
{
  if (_backend != nullptr) {
    return;
  }
  if (_device == nullptr || _device->GetHgi() == nullptr) {
    return;
  }

  _PopulateRendererButton();
  const render::ViewportBackendRegistry& registry = render::ViewportBackendRegistry::Get();
  // Preference order: this session's renderer, the default chosen in Edit > Preferences, the bundled renderer.
  std::vector<pxr::TfToken> preferredRenderers;
  if (!_rendererId.IsEmpty()) {
    preferredRenderers.push_back(_rendererId);
  }
  if (const std::string configured = app::Settings::Get().GetString(app::kDefaultRendererSettingKey);
      !configured.empty())
  {
    if (registry.Contains(pxr::TfToken(configured))) {
      preferredRenderers.emplace_back(configured);
    }
    else {
      wolfi::logging::Logger::Warning("Default renderer " + configured + " is not installed; using the fallback");
    }
  }
#ifdef WOLFI_BUNDLED_RENDERER_PLUGIN
  preferredRenderers.emplace_back(WOLFI_BUNDLED_RENDERER_PLUGIN);
#endif
  if (const pxr::TfToken storm("HdStormRendererPlugin"); registry.Contains(storm)) {
    preferredRenderers.push_back(storm);
  }
  else if (!registry.GetEntries().empty()) {
    preferredRenderers.push_back(registry.GetEntries().front().id);
  }
  for (const pxr::TfToken& preferredRenderer : preferredRenderers) {
    if (_ActivateRenderer(preferredRenderer)) {
      return;
    }
  }
}

bool Viewport::_ActivateRenderer(const pxr::TfToken& id)
{
  // Create the candidate first so a renderer that fails to load cannot discard the working viewport.
  std::string error;
  std::unique_ptr<render::ViewportBackend> candidate = render::ViewportBackendRegistry::Get().Create(
      id, *_device, error);
  if (candidate != nullptr && !candidate->SetStage(_stage)) {
    candidate.reset();
    error = "The renderer does not accept the stage";
  }
  if (candidate == nullptr) {
    wolfi::logging::Logger::Error("Cannot activate renderer " + id.GetString() + ": " + error);
    return false;
  }

  _ClearOutput(_device);
  ++_pickGeneration;
  _backend = std::move(candidate);
  _rendererId = _backend->GetId();
  _ResetFrameStats();

  // Offer the renderer's own settings in Edit > Preferences > Viewport, then apply the saved values.
  app::renderer_settings::PublishDescriptors(_rendererId, _backend->GetSettings());
  _ApplyRendererSettings();
  _RefreshRendererButtonLabel();
  wolfi::logging::Logger::Log("Active renderer: " + _rendererId.GetString());
  return true;
}

void Viewport::_ApplyRendererSettings()
{
  _appliedSettingsRevision = app::Settings::Get().GetRevision();
  if (_backend != nullptr) {
    app::renderer_settings::ApplyToBackend(*_backend);
  }
}

void Viewport::_RefreshRendererButtonLabel()
{
  _rendererButton.label.text = _backend != nullptr ?
                                   render::ViewportBackendRegistry::Get().GetDisplayName(_backend->GetId()) :
                                   "Renderer";
}

void Viewport::_SelectTool(ViewportTool tool)
{
  if (_activeTool == tool) {
    return;
  }

  _activeTool = tool;
  _selectionDragActive = false;
  if (_transformDragActive && _clipboard != nullptr) {
    _clipboard->CommitChange();
  }
  _transformDragActive = false;
  _activeTransformAxis = TransformAxis::None;
  _UpdateTransformGizmo();
}

void Viewport::_PopulateRendererButton()
{
  // The registry does not change after startup, so option indices stay valid.
  _rendererButton.options.clear();
  for (const render::ViewportBackendRegistry::Entry& entry : render::ViewportBackendRegistry::Get().GetEntries()) {
    _rendererButton.options.push_back(render::ViewportBackendRegistry::Get().GetDisplayName(entry.id));
  }

  _rendererButton.onSelect = [this](int index) {
    const auto& entries = render::ViewportBackendRegistry::Get().GetEntries();
    if (_device == nullptr || index < 0 || index >= static_cast<int>(entries.size())) {
      return;
    }

    const pxr::TfToken id = entries[static_cast<size_t>(index)].id;
    if (!_backend || id != _rendererId) {
      _ActivateRenderer(id);
    }
  };

  _RefreshRendererButtonLabel();
}

void Viewport::_LayoutControls()
{
  const float width = GetContentWidth();
  const float controlsY = _header.size + kControlsTopMargin;
  _navigationButton.SetPosition(kControlsX + kNavigationLabelWidth + kControlGap,
                                controlsY + (kControlsRowHeight - _navigationButton.GetBounds().height) * 0.5f);

  constexpr float kRendererRowY = 3.0f;
  const float rendererX = std::max(12.0f, width - _rendererButton.GetBounds().width - 12.0f);
  _rendererButton.SetPosition(rendererX, kRendererRowY);
  const float fpsX = std::max(12.0f, rendererX - _fpsCheckbox.GetBounds().width - kControlGap);
  _fpsCheckbox.SetPosition(fpsX, kRendererRowY);

  float toolY = controlsY + kControlsRowHeight + 16.0f;
  for (Button& button : _toolButtons) {
    button.SetPosition(kControlsX, toolY);
    toolY += kToolButtonSize + kToolButtonGap;
  }
}

void Viewport::_ResetFrameStats()
{
  _frameSamples.clear();
  _hasLastFrameTime = false;
  _lastStatsRefresh = {};
  _displayedCurrentFps = 0.0;
  _displayedAverageFps = 0.0;
  _displayedP95Fps = 0.0;
}

void Viewport::_RecordFrameTime()
{
  using Clock = std::chrono::steady_clock;
  const Clock::time_point now = Clock::now();
  if (!_hasLastFrameTime) {
    _lastFrameTime = now;
    _lastStatsRefresh = now;
    _hasLastFrameTime = true;
    return;
  }

  const double frameSeconds = std::chrono::duration<double>(now - _lastFrameTime).count();
  _lastFrameTime = now;
  if (frameSeconds <= 0.0) {
    return;
  }
  _frameSamples.push_back(FrameSample{now, frameSeconds});

  const Clock::time_point windowStart = now - std::chrono::duration_cast<Clock::duration>(
                                                  std::chrono::duration<double>(kFrameStatsWindowSeconds));
  while (!_frameSamples.empty() && _frameSamples.front().time < windowStart) {
    _frameSamples.pop_front();
  }

  if (std::chrono::duration<double>(now - _lastStatsRefresh).count() < kFrameStatsRefreshSeconds &&
      _displayedCurrentFps > 0.0)
  {
    return;
  }
  _lastStatsRefresh = now;

  _displayedCurrentFps = 1.0 / frameSeconds;

  double totalSeconds = 0.0;
  std::vector<double> frameTimes;
  frameTimes.reserve(_frameSamples.size());
  for (const FrameSample& sample : _frameSamples) {
    totalSeconds += sample.seconds;
    frameTimes.push_back(sample.seconds);
  }
  _displayedAverageFps = totalSeconds > 0.0 ? static_cast<double>(frameTimes.size()) / totalSeconds : 0.0;

  // 95th-percentile frame time (only 5% of frames were slower), expressed as FPS.
  if (!frameTimes.empty()) {
    const size_t index = std::min(frameTimes.size() - 1,
                                  static_cast<size_t>(std::ceil(0.95 * static_cast<double>(frameTimes.size()))) - 1);
    std::nth_element(frameTimes.begin(), frameTimes.begin() + static_cast<std::ptrdiff_t>(index), frameTimes.end());
    _displayedP95Fps = 1.0 / frameTimes[index];
  }
}

void Viewport::_DrawFrameStats()
{
  const float x = std::max(12.0f, GetContentWidth() - kFrameStatsWidth - 12.0f);
  float y = _header.size + kControlsTopMargin;
  const std::vector<std::pair<std::string, std::string>> statistics =
      _backend != nullptr ? _backend->GetStatistics() : std::vector<std::pair<std::string, std::string>>();
  const float height = kFrameStatsLineHeight * (3.0f + static_cast<float>(statistics.size())) + 8.0f;
  Panel::Draw(x - 6.0f, y - 4.0f, kFrameStatsWidth, height, render::Color{0.05f, 0.06f, 0.08f, 0.7f});

  const auto drawLine = [&](const char* label, double fps) {
    char buffer[64];
    if (fps > 0.0) {
      std::snprintf(buffer, sizeof(buffer), "%-8s %7.1f", label, fps);
    }
    else {
      std::snprintf(buffer, sizeof(buffer), "%-8s     --", label);
    }
    DrawText(buffer, x, y, kFrameStatsTextSize, kControlLabelColor);
    y += kFrameStatsLineHeight;
  };
  drawLine("FPS", _displayedCurrentFps);
  drawLine("Avg 5s", _displayedAverageFps);
  drawLine("P95", _displayedP95Fps);
  for (const auto& [label, value] : statistics) {
    DrawText(label + "  " + value, x, y, kFrameStatsTextSize, kControlLabelColor);
    y += kFrameStatsLineHeight;
  }
}

}  // namespace wolfi::ui
