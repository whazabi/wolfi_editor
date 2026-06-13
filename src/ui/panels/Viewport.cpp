#include "ui/panels/Viewport.h"
#include "logging/Logger.h"
#include "render/VulkanDevice.h"
#include "render/hydra/HydraEngine.h"
#include "render/hydra/renderParams.h"
#include "scene/StageSelection.h"

#include <pxr/imaging/hd/tokens.h>
#include <pxr/imaging/hgi/texture.h>
#include <pxr/imaging/hgiVulkan/device.h>
#include <pxr/imaging/hgiVulkan/texture.h>

#include <pxr/base/gf/frustum.h>
#include <pxr/base/gf/rect2i.h>
#include <pxr/base/gf/vec3d.h>
#include <pxr/imaging/cameraUtil/conformWindow.h>
#include <pxr/imaging/cameraUtil/framing.h>
#include <pxr/usd/usd/primRange.h>
#include <pxr/usd/usdGeom/bboxCache.h>
#include <pxr/usd/usdGeom/metrics.h>
#include <pxr/usd/usdGeom/tokens.h>
#include <pxr/usd/usdLux/lightAPI.h>

#if defined(_WIN32)
#  if !defined(WIN32_LEAN_AND_MEAN)
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <Windows.h>
#  include <shobjidl.h>
#elif defined(__linux__) || defined(__unix__)
#  include <cstdio>
#endif

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <utility>

namespace {

std::string OpenUsdFileDialog()
{
#if defined(_WIN32)
  std::string result;

  const HRESULT hrInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
  const bool shouldUninitialize = SUCCEEDED(hrInit);

  IFileOpenDialog* pfd = nullptr;
  if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&pfd)))) {
    const COMDLG_FILTERSPEC filters[] = {
        {L"USD Files", L"*.usd;*.usda;*.usdc;*.usdz"},
        {L"All Files", L"*.*"},
    };
    pfd->SetFileTypes(2, filters);
    pfd->SetDefaultExtension(L"usd");

    if (SUCCEEDED(pfd->Show(nullptr))) {
      IShellItem* psi = nullptr;
      if (SUCCEEDED(pfd->GetResult(&psi))) {
        PWSTR pszPath = nullptr;
        if (SUCCEEDED(psi->GetDisplayName(SIGDN_FILESYSPATH, &pszPath))) {
          const int len = WideCharToMultiByte(CP_UTF8, 0, pszPath, -1, nullptr, 0, nullptr, nullptr);
          if (len > 1) {
            result.resize(static_cast<size_t>(len) - 1);
            WideCharToMultiByte(CP_UTF8, 0, pszPath, -1, result.data(), len, nullptr, nullptr);
          }
          CoTaskMemFree(pszPath);
        }
        psi->Release();
      }
    }
    pfd->Release();
  }

  if (shouldUninitialize) {
    CoUninitialize();
  }
  return result;
#elif defined(__linux__) || defined(__unix__)
  auto tryDialog = [](const char* cmd) -> std::string {
    FILE* pipe = popen(cmd, "r");
    if (!pipe) {
      return {};
    }
    std::string result;
    char buf[4096];
    while (fgets(buf, sizeof(buf), pipe) != nullptr) {
      result += buf;
    }
    if (pclose(pipe) != 0) {
      return {};
    }
    if (!result.empty() && result.back() == '\n') {
      result.pop_back();
    }
    return result;
  };

  std::string path = tryDialog(
      "zenity --file-selection"
      " --title='Open USD File'"
      " --file-filter='USD Files | *.usd *.usda *.usdc *.usdz'"
      " --file-filter='All Files | *'"
      " 2>/dev/null");
  if (!path.empty()) {
    return path;
  }
  return tryDialog(
      "kdialog --getopenfilename ."
      " 'USD Files (*.usd *.usda *.usdc *.usdz)'"
      " --title 'Open USD File'"
      " 2>/dev/null");
#else
  return {};
#endif
}

constexpr double kPi = 3.14159265358979323846;
constexpr double kDegToRad = kPi / 180.0;
constexpr double kMinPitch = -89.0 * kDegToRad;
constexpr double kMaxPitch = 89.0 * kDegToRad;
constexpr double kPerspectiveFov = 45.0;
constexpr double kMouseLookSensitivity = 0.003;
constexpr double kOrbitSensitivity = 0.006;
constexpr double kPanSensitivity = 0.0025;
constexpr double kZoomBase = 0.88;
constexpr float kControlTextSize = 14.0f;
constexpr float kNavigationLabelWidth = 82.0f;
constexpr float kControlGap = 8.0f;
constexpr std::string_view kNavigationLabel = "Camera Mode";
constexpr wolfi::render::Color kControlLabelColor{0.74f, 0.78f, 0.86f, 1.0f};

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

bool ContainsButton(const wolfi::ui::Button& button, float x, float y)
{
  return x >= button.x && x <= button.x + button.width && y >= button.y && y <= button.y + button.height;
}

bool ContainsDropdown(const wolfi::ui::DropdownButton& button, float x, float y)
{
  if (ContainsButton(button, x, y)) {
    return true;
  }
  if (!button.IsOpen() || button.options.empty()) {
    return false;
  }

  const float popupY = button.y + button.height;
  const float popupHeight = button.height * static_cast<float>(button.options.size());
  return x >= button.x && x <= button.x + button.width && y >= popupY && y <= popupY + popupHeight;
}

}  // namespace

namespace wolfi::ui {

Viewport::Viewport()
{
  _header.label = "Viewport";

  _openButton.x = 12.0f;
  _openButton.y = _header.size + 12.0f;
  _openButton.width = 80.0f;
  _openButton.height = 24.0f;
  _openButton.label.text = "Open";

  _rendererButton.width = 144.0f;
  _rendererButton.height = 22.0f;
  _rendererButton.label.text = "Renderer";

  _navigationButton.width = 92.0f;
  _navigationButton.height = 22.0f;
  _navigationButton.label.text = "Editor";
  _navigationButton.options = {"Editor", "Ego"};
  _navigationButton.onSelect = [this](int index) {
    _SelectNavigationMode(index == 1 ? ViewportNavigationMode::Ego : ViewportNavigationMode::Editor);
  };

  _openButton.onClick = [this] {
    const std::string path = OpenUsdFileDialog();
    if (!path.empty() && onStageLoaded) {
      pxr::UsdStageRefPtr newStage = pxr::UsdStage::Open(path);
      if (newStage) {
        onStageLoaded(std::move(newStage));
      }
    }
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
  _cameraInitialized = false;
  _lastHydraSelectedPath = pxr::SdfPath();
  _ClearHydraOutput(_device);
  _hydraEngine.reset();
}

void Viewport::ReleaseRenderResources(render::VulkanDevice& device)
{
  _ClearHydraOutput(&device);
  _hydraEngine.reset();
  Panel::ReleaseRenderResources(device);
}

void Viewport::OnRenderResourcesReady(render::VulkanDevice& device)
{
  wolfi::logging::Logger::Log("Viewport render resources are ready");
  _EnsureEngine(&device);
  if (_hydraEngine != nullptr) {
    _hydraEngine->SetRenderBufferSize(pxr::GfVec2i(static_cast<int>(std::max(_bounds.extent.width, 1u)),
                                                   static_cast<int>(std::max(_bounds.extent.height, 1u))));
  }
}

void Viewport::RenderContent(render::VulkanDevice& device)
{
  static int frameCount = 0;
  ++frameCount;

  _EnsureEngine(&device);
  if (_hydraEngine == nullptr || _stage == nullptr || device.GetHgi() == nullptr) {
    if (_hydraEngine == nullptr) {
      wolfi::logging::Logger::Log("RenderContent: hydra engine is null");
    }
    if (_stage == nullptr) {
      wolfi::logging::Logger::Log("RenderContent: stage is null");
    }
    return;
  }

  const uint32_t width = std::max(_bounds.extent.width, 1u);
  const uint32_t height = std::max(_bounds.extent.height, 1u);

  _hydraEngine->SetRenderBufferSize(pxr::GfVec2i(static_cast<int>(width), static_cast<int>(height)));

  if (!_aovInitialized) {
    _hydraEngine->SetRendererAov(pxr::HdAovTokens->color);
    _aovInitialized = true;
  }

  // Set up framing to cover the full render buffer.
  const pxr::GfRect2i dataWindow(pxr::GfVec2i(0, 0), pxr::GfVec2i(static_cast<int>(width), static_cast<int>(height)));
  _hydraEngine->SetFraming(pxr::CameraUtilFraming(dataWindow));
  _hydraEngine->SetWindowPolicy(pxr::CameraUtilConformWindowPolicy::CameraUtilMatchVertically);

  if (!_cameraInitialized) {
    _ResetCameraToStage();
  }

  _viewMatrix.SetLookAt(_cameraEye, _cameraTarget, _cameraUp);
  _projectionMatrix = _ComputeProjectionMatrix(width, height);
  _hydraEngine->SetCameraState(_viewMatrix, _projectionMatrix);
  _UpdateHydraSelection();
  if (_StageHasSceneLights()) {
    _ClearFallbackLighting();
  }
  else {
    _ApplyFallbackLighting();
  }

  hydra::WolfiHydraRenderParams params;
  params.clearColor = pxr::GfVec4f(0.08f, 0.09f, 0.12f, 1.0f);
  params.highlight = !scene::GetStageSelectedPrimPath(_stage).IsEmpty();
  device.GetHgi()->StartFrame();
  _hydraEngine->Render(_stage->GetPseudoRoot(), params);
  device.GetHgi()->EndFrame();

  pxr::HgiTextureHandle texture = _hydraEngine->GetAovTexture(pxr::HdAovTokens->color);
  if (!texture) {
    wolfi::logging::Logger::Log("RenderContent: GetAovTexture returned null");
    return;
  }

  const auto* vulkanTexture = dynamic_cast<const pxr::HgiVulkanTexture*>(texture.Get());
  if (vulkanTexture == nullptr) {
    wolfi::logging::Logger::Log("RenderContent: vulkanTexture cast failed");
    return;
  }

  _hydraImage = vulkanTexture->GetImage();
  _hydraImageLayout = vulkanTexture->GetImageLayout();
  _hydraImageView = vulkanTexture->GetImageView();

  if (_hydraDescriptorSet == VK_NULL_HANDLE) {
    _hydraDescriptorSet = device.AllocateSampledImageDescriptorSet();
  }
  device.UpdateSampledImageDescriptor(_hydraDescriptorSet, _hydraImageView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

void Viewport::RecordRenderCommands(render::VulkanDevice& device)
{
  if (_hydraDescriptorSet != VK_NULL_HANDLE && _hydraImage != VK_NULL_HANDLE) {
    device.RecordImageBarrier(
        GetCommandBuffer(), _hydraImage, _hydraImageLayout, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    _hydraImageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    device.RecordBlitImage(GetCommandBuffer(),
                           _hydraDescriptorSet,
                           static_cast<float>(std::max(_bounds.extent.width, 1u)),
                           static_cast<float>(std::max(_bounds.extent.height, 1u)));
  }

  Panel::RecordRenderCommands(device);
}

void Viewport::Draw()
{
  const float width = GetContentWidth();
  const float height = GetContentHeight();
  const float border = 2.0f;

  if (_hydraImage == VK_NULL_HANDLE) {
    Panel::Draw(0.0f, 0.0f, width, height, render::Color{0.11f, 0.12f, 0.15f, 1.0f});
  }
  Panel::Draw(0.0f, 0.0f, width, border, render::Color{0.28f, 0.33f, 0.42f, 1.0f});
  Panel::Draw(0.0f, 0.0f, border, height, render::Color{0.28f, 0.33f, 0.42f, 1.0f});

  DrawHeader();

  _LayoutControls();
  _openButton.Draw(*this);
  const float navigationLabelX = _openButton.x + _openButton.width + kControlGap;
  const float navigationLabelY = _openButton.y + (_openButton.height - kControlTextSize) * 0.5f;
  DrawText(kNavigationLabel, navigationLabelX, navigationLabelY, kControlTextSize, kControlLabelColor);
  _navigationButton.Draw(*this);
  _rendererButton.Draw(*this);
  DrawHeaderDropdown();
}

void Viewport::OnCursorPos(double x, double y)
{
  Panel::OnCursorPos(x, y);

  const float scale = std::max(GetContentScale(), 1.0f);
  const float localX = (static_cast<float>(x) - static_cast<float>(_bounds.offset.x)) / scale;
  const float localY = (static_cast<float>(y) - static_cast<float>(_bounds.offset.y)) / scale;
  _LayoutControls();
  _openButton.OnCursorPos(localX, localY);
  _navigationButton.OnCursorPos(localX, localY);
  _rendererButton.OnCursorPos(localX, localY);

  if (_hasLastCursor) {
    const double dx = x - _lastCursorX;
    const double dy = y - _lastCursorY;
    if (_cursorCaptured) {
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
}

void Viewport::OnMouseButton(int button, int action, int mods)
{
  if (HandleHeaderMouseButton(button, action, mods)) {
    return;
  }

  const float scale = std::max(GetContentScale(), 1.0f);
  const float localX = (static_cast<float>(_lastCursorX) - static_cast<float>(_bounds.offset.x)) / scale;
  const float localY = (static_cast<float>(_lastCursorY) - static_cast<float>(_bounds.offset.y)) / scale;
  const bool controlsCaptureClick = _PointerOverControls(localX, localY) || _navigationButton.IsOpen() ||
                                    _rendererButton.IsOpen();

  const bool navigationWasOpen = _navigationButton.IsOpen();
  const bool rendererWasOpen = _rendererButton.IsOpen();
  _navigationButton.OnMouseButton(button, action);
  _rendererButton.OnMouseButton(button, action);
  if (!rendererWasOpen && !navigationWasOpen) {
    _openButton.OnMouseButton(button, action);
  }

  if (controlsCaptureClick || !_PointerInContent(localX, localY)) {
    return;
  }

  if (_navigationMode == ViewportNavigationMode::Ego) {
    if (button == GLFW_MOUSE_BUTTON_LEFT && action == GLFW_PRESS) {
      _SetCursorCaptured(true);
    }
    return;
  }

  if (button == GLFW_MOUSE_BUTTON_MIDDLE) {
    if (action == GLFW_PRESS) {
      _dragMode = (mods & GLFW_MOD_SHIFT) != 0 ? DragMode::Pan : DragMode::Orbit;
    }
    else if (action == GLFW_RELEASE) {
      _dragMode = DragMode::None;
    }
    return;
  }

  if (button == GLFW_MOUSE_BUTTON_LEFT && action == GLFW_PRESS) {
    _PickSelectedPrim(_lastCursorX, _lastCursorY);
  }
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
    case GLFW_KEY_KP_DECIMAL: {
      const pxr::SdfPath selectedPath = scene::GetStageSelectedPrimPath(_stage);
      const pxr::GfRange3d range = _ComputePrimRange(selectedPath);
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
  if (_navigationMode != ViewportNavigationMode::Ego || !_cursorCaptured || deltaSeconds <= 0.0) {
    return;
  }

  pxr::GfVec3d movement(0.0);
  const pxr::GfVec3d forward = _Forward();
  const pxr::GfVec3d right = _Right();
  const pxr::GfVec3d up(0.0, 1.0, 0.0);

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
    movement += up;
  }
  if (_keyDown[GLFW_KEY_C]) {
    movement -= up;
  }

  if (movement.GetLength() < 1e-8) {
    return;
  }

  const double speedMultiplier = (_keyDown[GLFW_KEY_LEFT_SHIFT] || _keyDown[GLFW_KEY_RIGHT_SHIFT]) ? 3.0 : 1.0;
  const double speed = std::max(_sceneSize * 0.35, 1.0) * speedMultiplier;
  const pxr::GfVec3d delta = movement.GetNormalized() * speed * deltaSeconds;
  _cameraEye += delta;
  _cameraTarget += delta;
  _orbitPivot += delta;
}

bool Viewport::_StageHasSceneLights() const
{
  if (_stage == nullptr) {
    return false;
  }

  for (const pxr::UsdPrim& prim : _stage->Traverse()) {
    if (prim.HasAPI<pxr::UsdLuxLightAPI>()) {
      return true;
    }
  }
  return false;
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

pxr::GfVec3d Viewport::_Forward() const
{
  return Normalized(_cameraTarget - _cameraEye, pxr::GfVec3d(0.0, 0.0, -1.0));
}

pxr::GfVec3d Viewport::_Right() const
{
  pxr::GfVec3d right = pxr::GfCross(_Forward(), _cameraUp);
  if (right.GetLength() < 1e-8) {
    right = pxr::GfCross(_Forward(), pxr::GfVec3d(0.0, 0.0, 1.0));
  }
  return Normalized(right, pxr::GfVec3d(1.0, 0.0, 0.0));
}

pxr::GfVec3d Viewport::_Up() const
{
  return Normalized(pxr::GfCross(_Right(), _Forward()), _cameraUp);
}

bool Viewport::_PointerInContent(float localX, float localY) const
{
  return localX >= 0.0f && localY >= _header.size && localX <= GetContentWidth() && localY <= GetContentHeight();
}

bool Viewport::_PointerOverControls(float localX, float localY) const
{
  return ContainsButton(_openButton, localX, localY) || ContainsDropdown(_navigationButton, localX, localY) ||
         ContainsDropdown(_rendererButton, localX, localY);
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

pxr::GfMatrix4d Viewport::_ComputePickProjectionMatrix() const
{
  const double sceneExtent = std::max(_sceneSize, 1.0);
  const double nearPlane = 0.001;
  const double farPlane = std::max(sceneExtent * 10.0, _orbitDistance + sceneExtent * 8.0);

  pxr::GfFrustum frustum;
  if (_orthographic) {
    const double pickSize = std::max(_orthoHeight * 0.01, 0.01);
    frustum.SetOrthographic(-pickSize, pickSize, -pickSize, pickSize, nearPlane, farPlane);
  }
  else {
    frustum.SetPerspective(1.0, 1.0, nearPlane, farPlane);
  }
  return frustum.ComputeProjectionMatrix();
}

pxr::GfVec3d Viewport::_ComputePickRay(double x, double y) const
{
  const double width = static_cast<double>(std::max(_bounds.extent.width, 1u));
  const double height = static_cast<double>(std::max(_bounds.extent.height, 1u));
  const double ndcX = ((x - static_cast<double>(_bounds.offset.x)) / width) * 2.0 - 1.0;
  const double ndcY = 1.0 - ((y - static_cast<double>(_bounds.offset.y)) / height) * 2.0;

  if (_orthographic) {
    return _Forward();
  }

  const double aspect = width / height;
  const double tanHalfFov = std::tan(kPerspectiveFov * kDegToRad * 0.5);
  const pxr::GfVec3d ray = _Forward() + _Right() * (ndcX * tanHalfFov * aspect) + _Up() * (ndcY * tanHalfFov);
  return Normalized(ray, _Forward());
}

pxr::GfVec3d Viewport::_ComputePickEye(double x, double y) const
{
  if (!_orthographic) {
    return _cameraEye;
  }

  const double width = static_cast<double>(std::max(_bounds.extent.width, 1u));
  const double height = static_cast<double>(std::max(_bounds.extent.height, 1u));
  const double aspect = width / height;
  const double ndcX = ((x - static_cast<double>(_bounds.offset.x)) / width) * 2.0 - 1.0;
  const double ndcY = 1.0 - ((y - static_cast<double>(_bounds.offset.y)) / height) * 2.0;
  return _cameraEye + _Right() * (ndcX * _orthoHeight * aspect * 0.5) + _Up() * (ndcY * _orthoHeight * 0.5);
}

void Viewport::_ResetCameraToStage()
{
  _FrameRange(_ComputeStageRange());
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
  _cameraEye = center + pxr::GfVec3d(_orbitDistance * 0.5, _orbitDistance * 0.3, _orbitDistance * 0.5);
  _cameraUp = pxr::GfVec3d(0.0, 1.0, 0.0);
  _cameraInitialized = true;
  _SyncAnglesFromCamera();
}

void Viewport::_SetOrbitView(const pxr::GfVec3d& directionFromPivot, const pxr::GfVec3d& up)
{
  _orbitDistance = std::max((_cameraEye - _orbitPivot).GetLength(), 0.1);
  const pxr::GfVec3d direction = Normalized(directionFromPivot, pxr::GfVec3d(0.0, 0.0, 1.0));
  _cameraEye = _orbitPivot + direction * _orbitDistance;
  _cameraTarget = _orbitPivot;
  _cameraUp = Normalized(up, pxr::GfVec3d(0.0, 1.0, 0.0));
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
  const pxr::GfVec3d delta = _Right() * (-dx * scale) + _Up() * (dy * scale);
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
  _cameraUp = pxr::GfVec3d(0.0, 1.0, 0.0);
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
  _cameraTarget = _cameraEye + ForwardFromAngles(_yaw, _pitch);
  _cameraUp = pxr::GfVec3d(0.0, 1.0, 0.0);
}

void Viewport::_SetCursorCaptured(bool captured)
{
  if (_cursorCaptured == captured) {
    return;
  }

  _cursorCaptured = captured;
  _hasLastCursor = false;
  if (onCursorCaptureChanged) {
    onCursorCaptureChanged(captured);
  }
}

void Viewport::_UpdateHydraSelection()
{
  if (_hydraEngine == nullptr) {
    return;
  }

  const pxr::SdfPath selectedPath = scene::GetStageSelectedPrimPath(_stage);
  if (selectedPath == _lastHydraSelectedPath) {
    return;
  }

  _lastHydraSelectedPath = selectedPath;
  if (_lastHydraSelectedPath.IsEmpty()) {
    _hydraEngine->ClearSelected();
  }
  else {
    _hydraEngine->SetSelected({selectedPath});
  }
}

void Viewport::_PickSelectedPrim(double x, double y)
{
  if (_hydraEngine == nullptr || _stage == nullptr) {
    return;
  }

  const pxr::GfVec3d pickEye = _ComputePickEye(x, y);
  const pxr::GfVec3d pickRay = _ComputePickRay(x, y);
  pxr::GfMatrix4d pickViewMatrix;
  pickViewMatrix.SetLookAt(pickEye, pickEye + pickRay, _Up());

  hydra::WolfiHydraRenderParams params;
  params.clearColor = pxr::GfVec4f(0.08f, 0.09f, 0.12f, 1.0f);
  pxr::GfVec3d hitPoint;
  pxr::GfVec3d hitNormal;
  pxr::SdfPath hitPath;
  if (_hydraEngine->TestIntersection(pickViewMatrix,
                                     _ComputePickProjectionMatrix(),
                                     _stage->GetPseudoRoot(),
                                     params,
                                     &hitPoint,
                                     &hitNormal,
                                     &hitPath))
  {
    scene::SetStageSelectedPrimPath(_stage, hitPath);
  }
  else {
    scene::ClearStageSelectedPrimPath(_stage);
  }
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

void Viewport::_ApplyFallbackLighting()
{
  if (_hydraEngine == nullptr || _fallbackLightingActive) {
    return;
  }

  pxr::GlfSimpleLight light(pxr::GfVec4f(0.0f, 0.0f, 1.0f, 0.0f));
  light.SetAmbient(pxr::GfVec4f(0.08f, 0.08f, 0.08f, 1.0f));
  light.SetDiffuse(pxr::GfVec4f(0.85f, 0.85f, 0.82f, 1.0f));
  light.SetSpecular(pxr::GfVec4f(0.15f, 0.15f, 0.15f, 1.0f));
  light.SetIsCameraSpaceLight(true);

  pxr::GlfSimpleMaterial material;
  material.SetAmbient(pxr::GfVec4f(0.2f, 0.2f, 0.2f, 1.0f));
  material.SetDiffuse(pxr::GfVec4f(0.8f, 0.8f, 0.8f, 1.0f));
  material.SetSpecular(pxr::GfVec4f(0.1f, 0.1f, 0.1f, 1.0f));
  material.SetShininess(16.0);

  _hydraEngine->SetLightingState({light}, material, pxr::GfVec4f(0.04f, 0.04f, 0.04f, 1.0f));
  _fallbackLightingActive = true;
}

void Viewport::_ClearFallbackLighting()
{
  if (_hydraEngine == nullptr || !_fallbackLightingActive) {
    return;
  }

  _hydraEngine->SetLightingState(pxr::GlfSimpleLightVector(), pxr::GlfSimpleMaterial(), pxr::GfVec4f(0.0f));
  _fallbackLightingActive = false;
}

void Viewport::_ClearHydraOutput(render::VulkanDevice* device)
{
  _ClearFallbackLighting();
  if (device != nullptr && _hydraDescriptorSet != VK_NULL_HANDLE) {
    device->FreeDescriptorSet(_hydraDescriptorSet);
  }
  _hydraDescriptorSet = VK_NULL_HANDLE;
  _hydraImage = VK_NULL_HANDLE;
  _hydraImageLayout = VK_IMAGE_LAYOUT_UNDEFINED;
  _hydraImageView = VK_NULL_HANDLE;
  _aovInitialized = false;
  _fallbackLightingActive = false;
}

void Viewport::_EnsureEngine(render::VulkanDevice* device)
{
  if (_hydraEngine != nullptr) {
    return;
  }
  if (device == nullptr || device->GetHgi() == nullptr) {
    return;
  }

  wolfi::logging::Logger::Log("Creating Hydra engine");
  const pxr::TfToken stormRendererPlugin("HdStormRendererPlugin");
  const pxr::TfTokenVector plugins = hydra::WolfiHydraEngine::GetRendererPlugins();
  const bool stormAvailable = std::find(plugins.begin(), plugins.end(), stormRendererPlugin) != plugins.end();
  if (!stormAvailable) {
    wolfi::logging::Logger::Log("Storm renderer not found. Check PXR_PLUGINPATH_NAME.");
  }

  _hydraEngine = std::make_unique<hydra::WolfiHydraEngine>(stormAvailable ? stormRendererPlugin : pxr::TfToken(),
                                                           device->GetHgi());
  _hydraEngine->SetEnablePresentation(false);
  wolfi::logging::Logger::Log("Populating renderer plugin list");
  _PopulateRendererButton();
  if (_hydraEngine != nullptr) {
    wolfi::logging::Logger::Log("Active Hydra renderer: " + _hydraEngine->GetCurrentRendererId().GetString());
  }
}

void Viewport::_RefreshRendererButtonLabel()
{
  if (_hydraEngine == nullptr) {
    _rendererButton.label.text = "Renderer";
    return;
  }

  const pxr::TfToken currentRenderer = _hydraEngine->GetCurrentRendererId();
  std::string displayName = hydra::WolfiHydraEngine::GetRendererDisplayName(currentRenderer);
  if (displayName.empty()) {
    displayName = currentRenderer.IsEmpty() ? "Renderer" : currentRenderer.GetString();
  }
  _rendererButton.label.text = std::move(displayName);
}

void Viewport::_PopulateRendererButton()
{
  _rendererPluginIds.clear();
  _rendererButton.options.clear();

  const pxr::TfTokenVector plugins = hydra::WolfiHydraEngine::GetRendererPlugins();
  _rendererPluginIds.reserve(plugins.size());
  _rendererButton.options.reserve(plugins.size());

  for (const pxr::TfToken& plugin : plugins) {
    std::string displayName = hydra::WolfiHydraEngine::GetRendererDisplayName(plugin);
    if (displayName.empty()) {
      displayName = plugin.GetString();
    }

    _rendererPluginIds.push_back(plugin.GetString());
    _rendererButton.options.push_back(std::move(displayName));
  }

  _rendererButton.onSelect = [this](int index) {
    if (_hydraEngine == nullptr || index < 0 || index >= static_cast<int>(_rendererPluginIds.size())) {
      return;
    }

    if (_hydraEngine->SetRendererPlugin(pxr::TfToken(_rendererPluginIds[static_cast<size_t>(index)]))) {
      _ClearHydraOutput(_device);
      _RefreshRendererButtonLabel();
    }
  };

  _RefreshRendererButtonLabel();
}

void Viewport::_LayoutControls()
{
  const float width = GetContentWidth();
  _navigationButton.x = _openButton.x + _openButton.width + kControlGap + kNavigationLabelWidth + kControlGap;
  _navigationButton.y = _openButton.y + (_openButton.height - _navigationButton.height) * 0.5f;
  _rendererButton.x = std::max(12.0f, width - _rendererButton.width - 12.0f);
  _rendererButton.y = 3.0f;
}

}  // namespace wolfi::ui
