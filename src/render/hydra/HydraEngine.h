#pragma once

#include "pxr/pxr.h"
#include "pxr/usdImaging/usdImaging/version.h"
#include "render/hydra/api.h"
#include "render/hydra/version.h"

#include "render/hydra/renderParams.h"
#include "render/hydra/rendererSettings.h"

#include "pxr/imaging/cameraUtil/conformWindow.h"

#include "pxr/imaging/hd/cachingSceneIndex.h"
#include "pxr/imaging/hd/driver.h"
#include "pxr/imaging/hd/mergingSceneIndex.h"
#include "pxr/imaging/hd/noticeBatchingSceneIndex.h"
#include "pxr/imaging/hd/pluginRendererUniqueHandle.h"
#include "pxr/imaging/hd/rendererCreateArgsSchema.h"
#include "pxr/imaging/hd/retainedSceneIndex.h"
#include "pxr/imaging/hd/rprimCollection.h"
#include "pxr/imaging/hd/sceneIndex.h"

#include "pxr/imaging/hdx/renderSetupTask.h"
#include "pxr/imaging/hdx/selectionTracker.h"
#include "pxr/imaging/hdx/taskControllerSceneIndex.h"

#include "pxr/imaging/hgi/hgi.h"

#include "pxr/imaging/glf/simpleLight.h"
#include "pxr/imaging/glf/simpleLightingContext.h"
#include "pxr/imaging/glf/simpleMaterial.h"

#include "pxr/imaging/hdsi/legacyDisplayStyleOverrideSceneIndex.h"
#include "pxr/imaging/hdsi/primTypeAndPathPruningSceneIndex.h"
#include "pxr/imaging/hdsi/sceneGlobalsSceneIndex.h"

#include "pxr/imaging/hgi/hgi.h"

#include "pxr/usd/sdf/path.h"
#include "pxr/usd/usd/prim.h"
#include "pxr/usd/usd/stage.h"
#include "pxr/usd/usd/timeCode.h"
#include "pxr/usdImaging/usdImaging/delegate.h"
#include "pxr/usdImaging/usdImaging/rootOverridesSceneIndex.h"
#include "pxr/usdImaging/usdImaging/sceneIndex.h"

#include "pxr/base/gf/frustum.h"
#include "pxr/base/gf/matrix4d.h"
#include "pxr/base/gf/vec4d.h"
#include "pxr/base/gf/vec4f.h"
#include "pxr/base/gf/vec4i.h"

#include "pxr/base/vt/dictionary.h"

PXR_NAMESPACE_USING_DIRECTIVE

namespace wolfi::hydra {

using pxr::GlfSimpleLightingContextPtr;
using pxr::GlfSimpleLightingContextRefPtr;
using pxr::HdCachingSceneIndexRefPtr;
using pxr::HdMergingSceneIndexRefPtr;
using pxr::HdNoticeBatchingSceneIndexRefPtr;
using pxr::HdRetainedSceneIndexRefPtr;
using pxr::HdSceneIndexBaseRefPtr;
using pxr::HdsiLegacyDisplayStyleOverrideSceneIndexRefPtr;
using pxr::HdsiPrimTypeAndPathPruningSceneIndexRefPtr;
using pxr::HdsiSceneGlobalsSceneIndexRefPtr;
using pxr::HdxTaskControllerSceneIndexRefPtr;
using pxr::UsdImagingDelegate;
using pxr::UsdImagingRootOverridesSceneIndexRefPtr;
using pxr::UsdImagingSceneIndexRefPtr;
using pxr::UsdPrim;
using pxr::UsdStage;

using UsdStageWeakPtr = TfWeakPtr<UsdStage>;

enum class WolfiHydraTransformGizmoMode { None, Move, Rotate, Scale };

/// Engine-local disk spot light attached to the viewing camera. It is injected
/// into this engine's Hydra scene only and never authored on the USD stage.
struct WolfiHydraCameraLight {
  GfMatrix4d transform{1.0};
  float radius = 0.05f;
  float intensity = 1.0f;
  float coneAngle = 45.0f;
  float coneSoftness = 0.25f;

  bool operator==(const WolfiHydraCameraLight&) const = default;
};

namespace WolfiHydraEngine_Impl {
using _AppSceneIndicesSharedPtr = std::shared_ptr<struct _AppSceneIndices>;
}

/// \class WolfiHydraEngine
///
/// The WolfiHydraEngine is the main entry point API for rendering USD scenes.
///
class WolfiHydraEngine {
 public:
  /// Parameters to construct WolfiHydraEngine.
  struct Parameters {
    SdfPath rootPath = SdfPath::AbsoluteRootPath();
    SdfPathVector excludedPaths;
    SdfPathVector invisedPaths;
    /// The \p rendererPluginId argument indicates the renderer plugin that
    /// Hydra should use. If the empty token is passed in, a default renderer
    /// plugin will be chosen depending on the value of \p gpuEnabled.
    TfToken rendererPluginId;
    /// The \p gpuEnabled argument determines if this instance will allow Hydra
    /// to use the GPU to produce images.
    bool gpuEnabled = true;
    /// \p displayUnloadedPrimsWithBounds draws bounding boxes for unloaded
    /// prims if they have extents/extentsHint authored.
    bool displayUnloadedPrimsWithBounds = false;
    /// \p allowAsynchronousSceneProcessing indicates to constructed hydra
    /// scene indices that asynchronous processing is allowow. Applications
    /// should perodically call PollForAsynchronousUpdates on the engine.
    bool allowAsynchronousSceneProcessing = false;
    /// \p enableUsdDrawModes enables the UsdGeomModelAPI draw mode
    /// feature.
    bool enableUsdDrawModes = true;
    /// Optional app-owned Hgi shared through HdDriver.
    Hgi* externalHgi = nullptr;
  };

  // ---------------------------------------------------------------------
  /// \name Construction
  /// @{
  // ---------------------------------------------------------------------

  WOLFIHYDRA_API
  WolfiHydraEngine(const Parameters& params);

  /// The \p rendererPluginId argument indicates the renderer plugin that
  /// Hyrda should use. If the empty token is passed in, a default renderer
  /// plugin will be chosen depending on the value of \p gpuEnabled.
  /// The \p gpuEnabled argument determines if this instance will allow Hydra
  /// to use the GPU to produce images.
  WOLFIHYDRA_API
  WolfiHydraEngine(const TfToken& rendererPluginId = TfToken(), bool gpuEnabled = true);

  WOLFIHYDRA_API
  WolfiHydraEngine(const TfToken& rendererPluginId, Hgi* externalHgi, bool gpuEnabled = true);

  WOLFIHYDRA_API
  WolfiHydraEngine(const SdfPath& rootPath,
                   const SdfPathVector& excludedPaths,
                   const SdfPathVector& invisedPaths = SdfPathVector(),
                   const TfToken& rendererPluginId = TfToken(),
                   const bool gpuEnabled = true,
                   const bool displayUnloadedPrimsWithBounds = false,
                   const bool allowAsynchronousSceneProcessing = false,
                   const bool enableUsdDrawModes = true,
                   Hgi* externalHgi = nullptr);

  // Disallow copies
  WolfiHydraEngine(const WolfiHydraEngine&) = delete;
  WolfiHydraEngine& operator=(const WolfiHydraEngine&) = delete;

  WOLFIHYDRA_API
  ~WolfiHydraEngine();

  /// @}

  // ---------------------------------------------------------------------
  /// \name Rendering
  /// @{
  // ---------------------------------------------------------------------

  /// Support for batched drawing
  WOLFIHYDRA_API
  void PrepareBatch(const UsdPrim& root, const WolfiHydraRenderParams& params);
  WOLFIHYDRA_API
  void RenderBatch(const SdfPathVector& paths, const WolfiHydraRenderParams& params);

  /// Entry point for kicking off a render
  WOLFIHYDRA_API
  void Render(const UsdPrim& root, const WolfiHydraRenderParams& params);

  /// Returns true if the resulting image is fully converged.
  /// (otherwise, caller may need to call Render() again to refine the result)
  WOLFIHYDRA_API
  bool IsConverged() const;

  /// @}

  // ---------------------------------------------------------------------
  /// \name Root Transform and Visibility
  /// @{
  // ---------------------------------------------------------------------

  /// Sets the root transform.
  WOLFIHYDRA_API
  void SetRootTransform(GfMatrix4d const& xf);

  /// Sets the root visibility.
  WOLFIHYDRA_API
  void SetRootVisibility(bool isVisible);

  /// Sets the Hydra-side viewport guide (the vertical Y axis of length \p size). The ground grid itself
  /// is drawn by the viewport composite pass.
  WOLFIHYDRA_API
  void SetViewportGuide(double size, bool visible);

  WOLFIHYDRA_API
  void SetViewportGuideVisible(bool visible);

  WOLFIHYDRA_API
  void SetTransformGizmo(const GfVec3d& pivot, double size, WolfiHydraTransformGizmoMode mode, bool visible);

  WOLFIHYDRA_API
  void SetTransformGizmoVisible(bool visible);

  WOLFIHYDRA_API
  void SetCameraLight(const WolfiHydraCameraLight& light, bool visible);

  WOLFIHYDRA_API
  void SetCameraLightVisible(bool visible);

  /// @}

  // ---------------------------------------------------------------------
  /// \name Camera State
  /// @{
  // ---------------------------------------------------------------------

  /// Scene camera API
  /// Set the scene camera path to use for rendering.
  WOLFIHYDRA_API
  void SetCameraPath(SdfPath const& id);

  /// Determines how the filmback of the camera is mapped into
  /// the pixels of the render buffer and what pixels of the render
  /// buffer will be rendered into.
  WOLFIHYDRA_API
  void SetFraming(CameraUtilFraming const& framing);

  /// Specifies whether to force a window policy when conforming
  /// the frustum of the camera to match the display window of
  /// the camera framing.
  ///
  /// If set to {false, ...}, the window policy of the specified camera
  /// will be used.
  ///
  /// Note: std::pair<bool, ...> is used instead of std::optional<...>
  /// because the latter is only available in C++17 or later.
  WOLFIHYDRA_API
  void SetOverrideWindowPolicy(const std::optional<CameraUtilConformWindowPolicy>& policy);

  /// Set the size of the render buffers baking the AOVs.
  /// GUI applications should set this to the size of the window.
  ///
  WOLFIHYDRA_API
  void SetRenderBufferSize(GfVec2i const& size);

  /// Set the viewport to use for rendering as (x,y,w,h), where (x,y)
  /// represents the lower left corner of the viewport rectangle, and (w,h)
  /// is the width and height of the viewport in pixels.
  ///
  /// \deprecated Use SetFraming and SetRenderBufferSize instead.
  WOLFIHYDRA_API
  void SetRenderViewport(GfVec4d const& viewport);

  /// Set the window policy to use.
  /// XXX: This is currently used for scene cameras set via SetCameraPath.
  /// See comment in SetCameraState for the free cam.
  WOLFIHYDRA_API
  void SetWindowPolicy(CameraUtilConformWindowPolicy policy);

  /// Free camera API
  /// Set camera framing state directly (without pointing to a camera on the
  /// USD stage). The projection matrix is expected to be pre-adjusted for the
  /// window policy.
  WOLFIHYDRA_API
  void SetCameraState(const GfMatrix4d& viewMatrix, const GfMatrix4d& projectionMatrix);

  /// @}

  // ---------------------------------------------------------------------
  /// \name Light State
  /// @{
  // ---------------------------------------------------------------------

  /// Copy lighting state from another lighting context.
  WOLFIHYDRA_API
  void SetLightingState(GlfSimpleLightingContextPtr const& src);

  /// Set lighting state
  /// Derived classes should ensure that passing an empty lights
  /// vector disables lighting.
  /// \param lights is the set of lights to use, or empty to disable lighting.
  WOLFIHYDRA_API
  void SetLightingState(GlfSimpleLightVector const& lights,
                        GlfSimpleMaterial const& material,
                        GfVec4f const& sceneAmbient);

  /// @}

  // ---------------------------------------------------------------------
  /// \name Selection Highlighting
  /// @{
  // ---------------------------------------------------------------------

  /// Sets (replaces) the list of prim paths that should be included in
  /// selection highlighting. These paths may include root paths which will
  /// be expanded internally.
  WOLFIHYDRA_API
  void SetSelected(SdfPathVector const& paths);

  /// Clear the list of prim paths that should be included in selection
  /// highlighting.
  WOLFIHYDRA_API
  void ClearSelected();

  /// Add a path with instanceIndex to the list of prim paths that should be
  /// included in selection highlighting. UsdImagingDelegate::ALL_INSTANCES
  /// can be used for highlighting all instances if path is an instancer.
  WOLFIHYDRA_API
  void AddSelected(SdfPath const& path, int instanceIndex);

  /// Sets the selection highlighting color.
  WOLFIHYDRA_API
  void SetSelectionColor(GfVec4f const& color);

  /// @}

  // ---------------------------------------------------------------------
  /// \name Picking
  /// @{
  // ---------------------------------------------------------------------

  /// Finds closest point of intersection with a frustum by rendering.
  ///
  /// This method uses a PickRender and a customized depth buffer to find an
  /// approximate point of intersection by rendering. This is less accurate
  /// than implicit methods or rendering with GL_SELECT, but leverages any
  /// data already cached in the renderer.
  ///
  /// Returns whether a hit occurred and if so, \p outHitPoint will contain
  /// the intersection point in world space (i.e. \p projectionMatrix and
  /// \p viewMatrix factored back out of the result), and \p outHitNormal
  /// will contain the world space normal at that point.
  ///
  /// \p outHitPrimPath will point to the gprim selected by the pick.
  /// \p outHitInstancerPath will point to the point instancer (if applicable)
  /// of that gprim. For nested instancing, outHitInstancerPath points to
  /// the closest instancer.
  ///
  /// \deprecated Please use the override of TestIntersection that takes
  /// PickParams and returns an IntersectionResultVector instead!
  WOLFIHYDRA_API
  bool TestIntersection(const GfMatrix4d& viewMatrix,
                        const GfMatrix4d& projectionMatrix,
                        const UsdPrim& root,
                        const WolfiHydraRenderParams& params,
                        GfVec3d* outHitPoint,
                        GfVec3d* outHitNormal,
                        SdfPath* outHitPrimPath = NULL,
                        SdfPath* outHitInstancerPath = NULL,
                        int* outHitInstanceIndex = NULL,
                        HdInstancerContext* outInstancerContext = NULL);

  // Pick result
  struct IntersectionResult {
    GfVec3d hitPoint;
    GfVec3d hitNormal;
    SdfPath hitPrimPath;
    SdfPath hitInstancerPath;
    int hitInstanceIndex;
    HdInstancerContext instancerContext;
  };

  typedef std::vector<struct IntersectionResult> IntersectionResultVector;

  // Pick params
  struct PickParams {
    TfToken resolveMode;
  };

  /// Perform picking by finding the intersection of objects in the scene with a renderered frustum.
  /// Depending on the resolve mode it may find all objects intersecting the frustum or the closest
  /// point of intersection within the frustum.
  ///
  /// If resolve mode is set to resolveDeep it uses Deep Selection to gather all paths within
  /// the frustum even if obscured by other visible objects.
  /// If resolve mode is set to resolveNearestToCenter it uses a PickRender and
  /// a customized depth buffer to find all approximate points of intersection by rendering.
  /// This is less accurate than implicit methods or rendering with GL_SELECT, but leverages any
  /// data already cached in the renderer.
  ///
  /// Returns whether a hit occurred and if so, \p outResults will point to all the
  /// gprims selected by the pick as determined by the resolve mode.
  /// \p outHitPoint will contain the intersection point in world space
  /// (i.e. \p projectionMatrix and \p viewMatrix factored back out of the result)
  /// \p outHitNormal will contain the world space normal at that point.
  /// \p hitPrimPath will point to the gprim selected by the pick.
  /// \p hitInstancerPath will point to the point instancer (if applicable) of each gprim.
  ///
  WOLFIHYDRA_API
  bool TestIntersection(const PickParams& pickParams,
                        const GfMatrix4d& viewMatrix,
                        const GfMatrix4d& projectionMatrix,
                        const UsdPrim& root,
                        const WolfiHydraRenderParams& params,
                        IntersectionResultVector* outResults);

  /// Decodes a pick result given hydra prim ID/instance ID (like you'd get
  /// from an ID render), where ID is represented as a vec4 color.
  WOLFIHYDRA_API
  bool DecodeIntersection(unsigned char const primIdColor[4],
                          unsigned char const instanceIdColor[4],
                          SdfPath* outHitPrimPath = NULL,
                          SdfPath* outHitInstancerPath = NULL,
                          int* outHitInstanceIndex = NULL,
                          HdInstancerContext* outInstancerContext = NULL);

  /// Decodes a pick result given hydra prim ID/instance ID (like you'd get
  /// from an ID render), where ID is represented as a int.
  WOLFIHYDRA_API
  bool DecodeIntersection(int primIdx,
                          int instanceIdx,
                          SdfPath* outHitPrimPath = NULL,
                          SdfPath* outHitInstancerPath = NULL,
                          int* outHitInstanceIndex = NULL,
                          HdInstancerContext* outInstancerContext = NULL);

  /// @}

  // ---------------------------------------------------------------------
  /// \name Renderer Plugin Management
  /// @{
  // ---------------------------------------------------------------------

  /// Return the vector of available render-graph delegate plugins.
  WOLFIHYDRA_API
  static TfTokenVector GetRendererPlugins();

  /// Return the user-friendly name of a renderer plugin.
  WOLFIHYDRA_API
  static std::string GetRendererDisplayName(TfToken const& id);

  /// Return the user-friendly name of the Hgi implementation.
  /// For example: OpenGL, Metal, Vulkan. This is only available
  /// if a render plugin was set and it uses Hgi.
  WOLFIHYDRA_API
  std::string GetRendererHgiDisplayName() const;

  /// Return if the GPU is enabled and can be used for any rendering tasks.
  WOLFIHYDRA_API
  bool GetGPUEnabled() const;

  /// Return the id of the currently used renderer plugin.
  WOLFIHYDRA_API
  TfToken GetCurrentRendererId() const;

  /// Set the current render-graph delegate to \p id.
  /// the plugin will be loaded if it's not yet.
  WOLFIHYDRA_API
  bool SetRendererPlugin(TfToken const& id);

  /// @}

  // ---------------------------------------------------------------------
  /// \name AOVs
  /// @{
  // ---------------------------------------------------------------------

  /// Return the vector of available renderer AOV settings.
  WOLFIHYDRA_API
  TfTokenVector GetRendererAovs() const;

  /// Set the current renderer AOV to \p id.
  WOLFIHYDRA_API
  bool SetRendererAov(TfToken const& id);

  /// Set the current renderer AOVs to a list of \p ids.
  WOLFIHYDRA_API
  bool SetRendererAovs(TfTokenVector const& ids);

  /// Returns an AOV texture handle for the given token.
  WOLFIHYDRA_API
  HgiTextureHandle GetAovTexture(TfToken const& name) const;

  /// Returns the AOV render buffer for the given token.
  WOLFIHYDRA_API
  HdRenderBuffer* GetAovRenderBuffer(TfToken const& name) const;

  // ---------------------------------------------------------------------
  /// \name Render Settings (Legacy)
  /// @{
  // ---------------------------------------------------------------------

  /// Returns the list of renderer settings.
  WOLFIHYDRA_API
  WolfiHydraRendererSettingsList GetRendererSettingsList() const;

  /// Gets a renderer setting's current value.
  WOLFIHYDRA_API
  VtValue GetRendererSetting(TfToken const& id) const;

  /// Sets a renderer setting's value.
  WOLFIHYDRA_API
  void SetRendererSetting(TfToken const& id, VtValue const& value);

  /// @}

  // ---------------------------------------------------------------------
  /// \name Scene-defined Render Pass and Render Settings
  /// \note Support is WIP.
  /// @{
  // ---------------------------------------------------------------------

  /// Returns the active render pass prim path by querying the terminal scene
  /// index. Returns an empty path if none was found.
  WOLFIHYDRA_API
  SdfPath GetActiveRenderPassPrimPath() const;

  /// Returns the active render settings prim path by querying the terminal
  /// scene index. Returns an empty path if none was found.
  WOLFIHYDRA_API
  SdfPath GetActiveRenderSettingsPrimPath() const;

  /// Utility method to query available render settings prims.
  WOLFIHYDRA_API
  static SdfPathVector GetAvailableRenderSettingsPrimPaths(UsdPrim const& root);

  /// Set active render pass prim to use to drive rendering.
  WOLFIHYDRA_API
  void SetActiveRenderPassPrimPath(SdfPath const&);

  /// Set active render settings prim to use to drive rendering.
  WOLFIHYDRA_API
  void SetActiveRenderSettingsPrimPath(SdfPath const&);

  /// @}

  // ---------------------------------------------------------------------
  /// \name Presentation
  /// @{
  // ---------------------------------------------------------------------

  /// Enable / disable presenting the render to bound framebuffer.
  /// An application may choose to manage the AOVs that are rendered into
  /// itself and skip the engine's presentation.
  WOLFIHYDRA_API
  void SetEnablePresentation(bool enabled);

  /// The destination API (e.g., OpenGL, see hgiInterop for details) and
  /// framebuffer that the AOVs are presented into. The framebuffer
  /// is a VtValue that encoding a framebuffer in a destination API
  /// specific way.
  /// E.g., a uint32_t (aka GLuint) for framebuffer object for OpenGL.
  WOLFIHYDRA_API
  void SetPresentationOutput(TfToken const& api, VtValue const& framebuffer);

  /// @}

  // ---------------------------------------------------------------------
  /// \name Renderer Command API
  /// @{
  // ---------------------------------------------------------------------

  /// Return command deescriptors for commands supported by the active
  /// render delegate.
  ///
  WOLFIHYDRA_API
  HdCommandDescriptors GetRendererCommandDescriptors() const;

  /// Invokes command on the active render delegate. If successful, returns
  /// \c true, returns \c false otherwise. Note that the command will not
  /// succeeed if it is not among those returned by
  /// GetRendererCommandDescriptors() for the same active render delegate.
  ///
  WOLFIHYDRA_API
  bool InvokeRendererCommand(const TfToken& command, const HdCommandArgs& args = HdCommandArgs()) const;

  // ---------------------------------------------------------------------
  /// \name Control of background rendering threads.
  /// @{
  // ---------------------------------------------------------------------

  /// Query the renderer as to whether it supports pausing and resuming.
  WOLFIHYDRA_API
  bool IsPauseRendererSupported() const;

  /// Pause the renderer.
  ///
  /// Returns \c true if successful.
  WOLFIHYDRA_API
  bool PauseRenderer();

  /// Resume the renderer.
  ///
  /// Returns \c true if successful.
  WOLFIHYDRA_API
  bool ResumeRenderer();

  /// Query the renderer as to whether it supports stopping and restarting.
  WOLFIHYDRA_API
  bool IsStopRendererSupported() const;

  /// Stop the renderer.
  ///
  /// Returns \c true if successful.
  WOLFIHYDRA_API
  bool StopRenderer();

  /// Restart the renderer.
  ///
  /// Returns \c true if successful.
  WOLFIHYDRA_API
  bool RestartRenderer();

  /// @}

  // ---------------------------------------------------------------------
  /// \name Color Correction
  /// @{
  // ---------------------------------------------------------------------

  /// Set \p ccType to one of the HdxColorCorrectionTokens:
  /// {disabled, sRGB, openColorIO}
  ///
  /// If 'openColorIO' is used, \p ocioDisplay, \p ocioView, \p ocioColorSpace
  /// and \p ocioLook are options the client may supply to configure OCIO.
  /// \p ocioColorSpace refers to the input (source) color space.
  /// The default value is substituted if an option isn't specified.
  /// You can find the values for these strings inside the
  /// profile/config .ocio file. For example:
  ///
  ///  displays:
  ///    rec709g22:
  ///      !<View> {name: studio, colorspace: linear, looks: studio_65_lg2}
  ///
  WOLFIHYDRA_API
  void SetColorCorrectionSettings(TfToken const& ccType,
                                  TfToken const& ocioDisplay = {},
                                  TfToken const& ocioView = {},
                                  TfToken const& ocioColorSpace = {},
                                  TfToken const& ocioLook = {});

  /// @}

  /// Returns true if the platform is color correction capable.
  WOLFIHYDRA_API
  static bool IsColorCorrectionCapable();

  // ---------------------------------------------------------------------
  /// \name Render Statistics
  /// @{
  // ---------------------------------------------------------------------

  /// Returns render statistics.
  ///
  /// The contents of the dictionary will depend on the current render
  /// delegate.
  ///
  WOLFIHYDRA_API
  VtDictionary GetRenderStats() const;

  /// @}

  // ---------------------------------------------------------------------
  /// \name HGI
  /// @{
  // ---------------------------------------------------------------------

  /// Returns the HGI interface.
  ///
  WOLFIHYDRA_API
  Hgi* GetHgi();

  /// @}

  // ---------------------------------------------------------------------
  /// \name Asynchronous
  /// @{
  // ---------------------------------------------------------------------

  /// If \p allowAsynchronousSceneProcessing is true within the Parameters
  /// provided to the WolfiHydraEngine constructor, an application can
  /// periodically call this from the main thread.
  ///
  /// A return value of true indicates that the scene has changed and the
  /// render should be updated.
  WOLFIHYDRA_API
  bool PollForAsynchronousUpdates() const;

  /// @}

  // ---------------------------------------------------------------------
  /// \name Miscellaneous
  /// @{
  // ---------------------------------------------------------------------

  /// Returns true if using the UsdImaging scene index.
  WOLFIHYDRA_API
  static bool UseUsdImagingSceneIndex();
  /// @}

 protected:
  /// Open some protected methods for whitebox testing.
  friend class WolfiHydra_UnitTestGLDrawing;

  WOLFIHYDRA_API
  void _Execute(const WolfiHydraRenderParams& params, const SdfPathVector& taskPaths);

  WOLFIHYDRA_API
  bool _CanPrepare(const UsdPrim& root);
  WOLFIHYDRA_API
  void _PreSetTime(const WolfiHydraRenderParams& params);
  WOLFIHYDRA_API
  void _PostSetTime(const WolfiHydraRenderParams& params);

  WOLFIHYDRA_API
  void _PrepareRender(const WolfiHydraRenderParams& params);

  WOLFIHYDRA_API
  void _SetActiveRenderSettingsPrimFromStageMetadata(UsdStageWeakPtr stage);

  WOLFIHYDRA_API
  void _SetSceneGlobalsCurrentFrame(UsdTimeCode const& time);

  WOLFIHYDRA_API
  void _UpdateDomeLightCameraVisibility();

  using BBoxVector = std::vector<GfBBox3d>;

  WOLFIHYDRA_API
  void _SetBBoxParams(const BBoxVector& bboxes, const GfVec4f& bboxLineColor, float bboxLineDashSize);

  // Create a hydra collection given root paths and render params.
  // Returns true if the collection was updated.
  WOLFIHYDRA_API
  static bool _UpdateHydraCollection(HdRprimCollection* collection,
                                     SdfPathVector const& roots,
                                     WolfiHydraRenderParams const& params);
  WOLFIHYDRA_API
  static HdxRenderTaskParams _MakeHydraWolfiHydraRenderParams(WolfiHydraRenderParams const& params);
  WOLFIHYDRA_API
  static void _ComputeRenderTags(WolfiHydraRenderParams const& params, TfTokenVector* renderTags);

  WOLFIHYDRA_API
  void _InitializeHgiIfNecessary();

  WOLFIHYDRA_API
  SdfPath _ComputeControllerPath(const TfToken& pluginId);

  WOLFIHYDRA_API
  static TfToken _GetDefaultRendererPluginId();

  /// Get a direct pointer to the scene delegate.
  /// \deprecated Existing instances of this call will be replaced with new
  ///             APIs on this class, to support multiplexing between the
  ///             scene delegate and scene index. This API is scheduled for
  ///             deletion.
  WOLFIHYDRA_API
  UsdImagingDelegate* _GetSceneDelegate() const;

  WOLFIHYDRA_API
  HdSelectionSharedPtr _GetSelection() const;

  // Create the USD imaging scene index and its display style overrides.
  void _CreateUsdImagingSceneIndices(HdContainerDataSourceHandle const& sceneIndexCreateArgs);

 protected:
  // Note that any of the fields below might become private
  // in the future and subclasses should use the above getters
  // to access them instead.

  HgiUniquePtr _hgi;
  // Similar for HdDriver.
  HdDriver _hgiDriver;

  VtValue _userFramebuffer;

 protected:
  bool _displayUnloadedPrimsWithBounds;
  bool _gpuEnabled;

  HdPluginRendererUniqueHandle _renderer;
  HdxTaskControllerSceneIndexRefPtr _taskControllerSceneIndex;

  HdxSelectionTrackerSharedPtr _selTracker;
  HdRprimCollection _renderCollection;
  HdRprimCollection _intersectCollection;

  GlfSimpleLightingContextRefPtr _lightingContextForOpenGLState;

  // Data we want to live across render plugin switches:
  GfVec4f _selectionColor;
  bool _domeLightCameraVisibility;

  SdfPath _rootPath;
  SdfPathVector _excludedPrimPaths;
  SdfPathVector _invisedPrimPaths;
  bool _isPopulated;

 private:
  bool _HasRenderer() const;
  HdSceneIndexBaseRefPtr _GetTerminalSceneIndex() const;

  HdSceneIndexBaseRefPtr _AppendOverridesSceneIndices(const HdSceneIndexBaseRefPtr& inputScene);

  WolfiHydraEngine_Impl::_AppSceneIndicesSharedPtr _appSceneIndices;

  bool _CreateSceneIndicesAndRenderer(HdRendererPluginHandle const& plugin,
                                      HdRendererCreateArgsSchema const& rendererCreateArgs,
                                      HdContainerDataSourceHandle const& sceneIndexCreateArgs);

  void _DestroyHydraObjects();

  SdfPath _GetInstancerForPrim(const SdfPath& sceneIndexPath) const;

  UsdImagingSceneIndexRefPtr _usdImagingSceneIndex;
  UsdImagingRootOverridesSceneIndexRefPtr _rootOverridesSceneIndex;
  HdsiLegacyDisplayStyleOverrideSceneIndexRefPtr _displayStyleSceneIndex;
  HdsiPrimTypeAndPathPruningSceneIndexRefPtr _lightPruningSceneIndex;
  // State of the _lightPruningSceneIndex.
  bool _lightPruningSceneIndexEnableSceneLights;
  HdRetainedSceneIndexRefPtr _viewportGuideSceneIndex;
  bool _viewportGuideVisible = false;
  bool _viewportGuideInserted = false;
  double _viewportGuideSize = 0.0;
  HdRetainedSceneIndexRefPtr _transformGizmoSceneIndex;
  GfVec3d _transformGizmoPivot{0.0, 0.0, 0.0};
  WolfiHydraTransformGizmoMode _transformGizmoMode = WolfiHydraTransformGizmoMode::None;
  bool _transformGizmoVisible = false;
  bool _transformGizmoInserted = false;
  double _transformGizmoSize = 0.0;
  HdRetainedSceneIndexRefPtr _cameraLightSceneIndex;
  WolfiHydraCameraLight _cameraLight;
  bool _cameraLightValid = false;
  bool _cameraLightVisible = false;
  bool _cameraLightInserted = false;

  HdMergingSceneIndexRefPtr _mergingSceneIndex;
  HdCachingSceneIndexRefPtr _cachingSceneIndex;
  HdSceneIndexBaseRefPtr _terminalSceneIndex;

  bool _allowAsynchronousSceneProcessing = false;
  bool _enableUsdDrawModes = true;
};

}  // namespace wolfi::hydra
