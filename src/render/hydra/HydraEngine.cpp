#include "render/hydra/HydraEngine.h"

#include "pxr/usdImaging/usdImaging/delegate.h"
#include "pxr/usdImaging/usdImaging/rootOverridesSceneIndex.h"
#include "pxr/usdImaging/usdImaging/sceneIndexCreateArgsSchema.h"

#include "pxr/usd/usdGeom/camera.h"
#include "pxr/usd/usdGeom/tokens.h"
#include "pxr/usd/usdRender/settings.h"
#include "pxr/usd/usdRender/tokens.h"

#include "pxr/imaging/hd/basisCurvesSchema.h"
#include "pxr/imaging/hd/basisCurvesTopologySchema.h"
#include "pxr/imaging/hd/cachingSceneIndex.h"
#include "pxr/imaging/hd/dataSourceTypeDefs.h"
#include "pxr/imaging/hd/instancedBySchema.h"
#include "pxr/imaging/hd/legacyRenderControlInterface.h"
#include "pxr/imaging/hd/light.h"
#include "pxr/imaging/hd/lightSchema.h"
#include "pxr/imaging/hd/materialConnectionSchema.h"
#include "pxr/imaging/hd/materialNetworkSchema.h"
#include "pxr/imaging/hd/materialNodeParameterSchema.h"
#include "pxr/imaging/hd/materialNodeSchema.h"
#include "pxr/imaging/hd/materialSchema.h"
#include "pxr/imaging/hd/materialBindingsSchema.h"
#include "pxr/imaging/hd/noticeBatchingSceneIndex.h"
#include "pxr/imaging/hd/overlayContainerDataSource.h"
#include "pxr/imaging/hd/prefixingSceneIndex.h"
#include "pxr/imaging/hd/primvarSchema.h"
#include "pxr/imaging/hd/primvarsSchema.h"
#include "pxr/imaging/hd/purposeSchema.h"
#include "pxr/imaging/hd/renderBuffer.h"
#include "pxr/imaging/hd/renderer.h"
#include "pxr/imaging/hd/rendererCreateArgsSchema.h"
#include "pxr/imaging/hd/rendererPlugin.h"
#include "pxr/imaging/hd/rendererPluginRegistry.h"
#include "pxr/imaging/hd/retainedDataSource.h"
#include "pxr/imaging/hd/retainedSceneIndex.h"
#include "pxr/imaging/hd/sceneIndexPluginRegistry.h"
#include "pxr/imaging/hd/systemMessages.h"
#include "pxr/imaging/hd/tokens.h"
#include "pxr/imaging/hd/utils.h"
#include "pxr/imaging/hd/visibilitySchema.h"
#include "pxr/imaging/hd/xformSchema.h"
#include "pxr/imaging/hdsi/domeLightCameraVisibilitySceneIndex.h"
#include "pxr/imaging/hdsi/legacyDisplayStyleOverrideSceneIndex.h"
#include "pxr/imaging/hdsi/prefixPathPruningSceneIndex.h"
#include "pxr/imaging/hdsi/primTypeAndPathPruningSceneIndex.h"
#include "pxr/imaging/hdsi/sceneGlobalsSceneIndex.h"
#include "pxr/imaging/hdsi/sceneMaterialPruningSceneIndex.h"
#include "pxr/imaging/hdx/pickTask.h"
#include "pxr/imaging/hdx/task.h"
#include "pxr/imaging/hdx/taskControllerSceneIndex.h"
#include "pxr/imaging/hdx/tokens.h"

#include "pxr/imaging/hgi/hgi.h"
#include "pxr/imaging/hgi/tokens.h"

#include "pxr/base/tf/envSetting.h"
#include "pxr/base/tf/getenv.h"
#include "pxr/base/tf/staticData.h"
#include "pxr/base/tf/stl.h"

#include "pxr/base/gf/matrix4d.h"
#include "pxr/base/gf/vec3d.h"
#include "pxr/base/gf/vec3f.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace wolfi::hydra {

TF_DEFINE_ENV_SETTING(WOLFIHYDRA_ENGINE_ENABLE_CACHING_SCENE_INDEX, false, "Use caching scene index");

namespace {

constexpr double kViewportGuideEpsilon = 1e-6;
constexpr int kViewportGuideMaxHalfSteps = 1000;
const SdfPath kViewportGuideRootPath("/__WolfiViewportGuide");
const SdfPath kViewportGuideGridPath("/__WolfiViewportGuide/Grid");
const SdfPath kViewportGuideAxesPath("/__WolfiViewportGuide/Axes");
const SdfPath kTransformGizmoRootPath("/__WolfiTransformGizmo");
const SdfPath kTransformGizmoAxesPath("/__WolfiTransformGizmo/Axes");
const SdfPath kTransformGizmoRingsPath("/__WolfiTransformGizmo/Rings");
const SdfPath kCameraLightPath("/__WolfiCameraLight");

template<typename T> typename HdRetainedTypedSampledDataSource<T>::Handle _Retained(const T& value)
{
  return HdRetainedTypedSampledDataSource<T>::New(value);
}

HdContainerDataSourceHandle _BuildPrimvar(const HdSampledDataSourceHandle& value,
                                          const TfToken& interpolation,
                                          const TfToken& role = TfToken())
{
  HdPrimvarSchema::Builder builder;
  builder.SetPrimvarValue(value);
  builder.SetInterpolation(HdPrimvarSchema::BuildInterpolationDataSource(interpolation));
  if (!role.IsEmpty()) {
    builder.SetRole(HdPrimvarSchema::BuildRoleDataSource(role));
  }
  return builder.Build();
}

HdContainerDataSourceHandle _BuildCurveDataSource(const VtArray<GfVec3f>& points,
                                                  const VtArray<int>& vertexCounts,
                                                  const VtArray<GfVec3f>& displayColors,
                                                  const TfToken& displayColorInterpolation,
                                                  float width)
{
  HdContainerDataSourceHandle topology = HdBasisCurvesTopologySchema::Builder()
                                             .SetCurveVertexCounts(_Retained(vertexCounts))
                                             .SetType(_Retained(HdTokens->linear))
                                             .SetWrap(_Retained(HdTokens->nonperiodic))
                                             .Build();

  HdContainerDataSourceHandle curves = HdBasisCurvesSchema::Builder().SetTopology(topology).Build();

  VtArray<float> widths;
  widths.push_back(width);

  const TfToken names[] = {HdPrimvarsSchemaTokens->points, HdTokens->widths, HdTokens->displayColor};
  const HdDataSourceBaseHandle values[] = {
      _BuildPrimvar(_Retained(points), HdPrimvarSchemaTokens->vertex, HdPrimvarSchemaTokens->point),
      _BuildPrimvar(_Retained(widths), HdPrimvarSchemaTokens->constant),
      _BuildPrimvar(_Retained(displayColors), displayColorInterpolation, HdPrimvarSchemaTokens->color),
  };
  HdContainerDataSourceHandle primvars = HdPrimvarsSchema::BuildRetained(3, names, values);

  HdContainerDataSourceHandle purpose =
      HdPurposeSchema::Builder().SetPurpose(_Retained(HdRenderTagTokens->guide)).Build();
  HdContainerDataSourceHandle visibility = HdVisibilitySchema::Builder().SetVisibility(_Retained(true)).Build();

  return HdRetainedContainerDataSource::New(HdBasisCurvesSchema::GetSchemaToken(),
                                            curves,
                                            HdPrimvarsSchema::GetSchemaToken(),
                                            primvars,
                                            HdPurposeSchema::GetSchemaToken(),
                                            purpose,
                                            HdVisibilitySchema::GetSchemaToken(),
                                            visibility);
}

HdContainerDataSourceHandle _BuildGuideRootDataSource()
{
  return HdRetainedContainerDataSource::New(
      HdXformSchema::GetSchemaToken(),
      HdXformSchema::Builder().SetMatrix(_Retained(GfMatrix4d(1.0))).SetResetXformStack(_Retained(false)).Build(),
      HdVisibilitySchema::GetSchemaToken(),
      HdVisibilitySchema::Builder().SetVisibility(_Retained(true)).Build());
}

// Overlay colors are specified as on-screen (sRGB) values. The viewport renders into a linear color AOV
// that is converted to sRGB by the color correction task, so convert them to linear here.
float _SrgbToLinear(float value)
{
  return value <= 0.04045f ? value / 12.92f : std::pow((value + 0.055f) / 1.055f, 2.4f);
}

GfVec3f _DisplayColor(float r, float g, float b)
{
  return GfVec3f(_SrgbToLinear(r), _SrgbToLinear(g), _SrgbToLinear(b));
}

void _BuildGuidePrims(double size, double spacing, HdRetainedSceneIndex::AddedPrimEntries* entries)
{
  entries->clear();
  if (size <= 0.0 || spacing <= 0.0) {
    return;
  }

  const int halfSteps = std::clamp(static_cast<int>(std::ceil(size / spacing)), 1, kViewportGuideMaxHalfSteps);
  const float extent = static_cast<float>(static_cast<double>(halfSteps) * spacing);

  VtArray<GfVec3f> gridPoints;
  VtArray<int> gridVertexCounts;
  gridPoints.reserve(static_cast<size_t>((halfSteps * 2 + 1) * 4));
  gridVertexCounts.reserve(static_cast<size_t>((halfSteps * 2 + 1) * 2));

  for (int i = -halfSteps; i <= halfSteps; ++i) {
    const float offset = static_cast<float>(static_cast<double>(i) * spacing);
    gridPoints.push_back(GfVec3f(-extent, 0.0f, offset));
    gridPoints.push_back(GfVec3f(extent, 0.0f, offset));
    gridVertexCounts.push_back(2);
    gridPoints.push_back(GfVec3f(offset, 0.0f, -extent));
    gridPoints.push_back(GfVec3f(offset, 0.0f, extent));
    gridVertexCounts.push_back(2);
  }

  VtArray<GfVec3f> gridColor;
  gridColor.push_back(_DisplayColor(0.32f, 0.35f, 0.40f));

  VtArray<GfVec3f> axisPoints;
  VtArray<int> axisVertexCounts;
  VtArray<GfVec3f> axisColors;
  axisPoints.reserve(6);
  axisVertexCounts.reserve(3);
  axisColors.reserve(6);

  auto addAxis = [&](const GfVec3f& a, const GfVec3f& b, const GfVec3f& color) {
    axisPoints.push_back(a);
    axisPoints.push_back(b);
    axisVertexCounts.push_back(2);
    axisColors.push_back(color);
    axisColors.push_back(color);
  };

  addAxis(GfVec3f(-extent, 0.0f, 0.0f), GfVec3f(extent, 0.0f, 0.0f), _DisplayColor(0.88f, 0.20f, 0.20f));
  addAxis(GfVec3f(0.0f, 0.0f, 0.0f), GfVec3f(0.0f, extent, 0.0f), _DisplayColor(0.20f, 0.82f, 0.35f));
  addAxis(GfVec3f(0.0f, 0.0f, -extent), GfVec3f(0.0f, 0.0f, extent), _DisplayColor(0.22f, 0.48f, 0.92f));

  entries->push_back({kViewportGuideRootPath, TfToken(), _BuildGuideRootDataSource()});
  entries->push_back(
      {kViewportGuideGridPath,
       HdPrimTypeTokens->basisCurves,
       _BuildCurveDataSource(gridPoints, gridVertexCounts, gridColor, HdPrimvarSchemaTokens->constant, 1.0f)});
  entries->push_back(
      {kViewportGuideAxesPath,
       HdPrimTypeTokens->basisCurves,
       _BuildCurveDataSource(axisPoints, axisVertexCounts, axisColors, HdPrimvarSchemaTokens->vertex, 2.5f)});
}

void _AddLine(VtArray<GfVec3f>* points,
              VtArray<int>* vertexCounts,
              VtArray<GfVec3f>* colors,
              const GfVec3f& a,
              const GfVec3f& b,
              const GfVec3f& color)
{
  points->push_back(a);
  points->push_back(b);
  vertexCounts->push_back(2);
  colors->push_back(color);
  colors->push_back(color);
}

void _AddRing(VtArray<GfVec3f>* points,
              VtArray<int>* vertexCounts,
              VtArray<GfVec3f>* colors,
              const GfVec3f& center,
              float radius,
              int axis,
              const GfVec3f& color)
{
  constexpr int kSegments = 96;
  vertexCounts->push_back(kSegments + 1);
  for (int i = 0; i <= kSegments; ++i) {
    const float t = static_cast<float>(i) / static_cast<float>(kSegments) * 6.28318530718f;
    const float c = std::cos(t) * radius;
    const float s = std::sin(t) * radius;
    if (axis == 0) {
      points->push_back(center + GfVec3f(0.0f, c, s));
    }
    else if (axis == 1) {
      points->push_back(center + GfVec3f(c, 0.0f, s));
    }
    else {
      points->push_back(center + GfVec3f(c, s, 0.0f));
    }
    colors->push_back(color);
  }
}

void _BuildTransformGizmoPrims(const GfVec3d& pivot,
                               double size,
                               WolfiHydraTransformGizmoMode mode,
                               HdRetainedSceneIndex::AddedPrimEntries* entries)
{
  entries->clear();
  if (mode == WolfiHydraTransformGizmoMode::None || size <= 0.0) {
    return;
  }

  const GfVec3f center(static_cast<float>(pivot[0]), static_cast<float>(pivot[1]), static_cast<float>(pivot[2]));
  const float extent = static_cast<float>(size);
  const GfVec3f xColor = _DisplayColor(0.95f, 0.20f, 0.18f);
  const GfVec3f yColor = _DisplayColor(0.20f, 0.90f, 0.32f);
  const GfVec3f zColor = _DisplayColor(0.22f, 0.48f, 0.98f);

  entries->push_back({kTransformGizmoRootPath, TfToken(), _BuildGuideRootDataSource()});

  VtArray<GfVec3f> points;
  VtArray<int> vertexCounts;
  VtArray<GfVec3f> colors;

  if (mode == WolfiHydraTransformGizmoMode::Rotate) {
    points.reserve(291);
    vertexCounts.reserve(3);
    colors.reserve(291);
    _AddRing(&points, &vertexCounts, &colors, center, extent, 0, xColor);
    _AddRing(&points, &vertexCounts, &colors, center, extent, 1, yColor);
    _AddRing(&points, &vertexCounts, &colors, center, extent, 2, zColor);
    entries->push_back({kTransformGizmoRingsPath,
                        HdPrimTypeTokens->basisCurves,
                        _BuildCurveDataSource(points, vertexCounts, colors, HdPrimvarSchemaTokens->vertex, 3.0f)});
    return;
  }

  points.reserve(12);
  vertexCounts.reserve(6);
  colors.reserve(12);
  _AddLine(&points, &vertexCounts, &colors, center, center + GfVec3f(extent, 0.0f, 0.0f), xColor);
  _AddLine(&points, &vertexCounts, &colors, center, center + GfVec3f(0.0f, extent, 0.0f), yColor);
  _AddLine(&points, &vertexCounts, &colors, center, center + GfVec3f(0.0f, 0.0f, extent), zColor);
  if (mode == WolfiHydraTransformGizmoMode::Scale) {
    const float tick = extent * 0.12f;
    _AddLine(&points,
             &vertexCounts,
             &colors,
             center + GfVec3f(extent, -tick, 0.0f),
             center + GfVec3f(extent, tick, 0.0f),
             xColor);
    _AddLine(&points,
             &vertexCounts,
             &colors,
             center + GfVec3f(-tick, extent, 0.0f),
             center + GfVec3f(tick, extent, 0.0f),
             yColor);
    _AddLine(&points,
             &vertexCounts,
             &colors,
             center + GfVec3f(-tick, 0.0f, extent),
             center + GfVec3f(tick, 0.0f, extent),
             zColor);
  }
  entries->push_back({kTransformGizmoAxesPath,
                      HdPrimTypeTokens->basisCurves,
                      _BuildCurveDataSource(points, vertexCounts, colors, HdPrimvarSchemaTokens->vertex, 3.0f)});
}

HdContainerDataSourceHandle _BuildCameraLightDataSource(const WolfiHydraCameraLight& light)
{
  const TfToken names[] = {
      HdLightTokens->color,
      HdLightTokens->intensity,
      HdLightTokens->exposure,
      HdLightTokens->diffuse,
      HdLightTokens->specular,
      HdLightTokens->normalize,
      HdLightTokens->enableColorTemperature,
      HdLightTokens->colorTemperature,
      HdLightTokens->radius,
      HdLightTokens->shapingFocus,
      HdLightTokens->shapingConeAngle,
      HdLightTokens->shapingConeSoftness,
      HdLightTokens->hasShadow,
      HdLightTokens->shadowEnable,
  };
  const HdSampledDataSourceHandle values[] = {
      _Retained(GfVec3f(1.0f, 1.0f, 1.0f)),
      _Retained(light.intensity),
      _Retained(0.0f),
      _Retained(1.0f),
      _Retained(1.0f),
      _Retained(true),
      _Retained(false),
      _Retained(6500.0f),
      _Retained(light.radius),
      _Retained(0.0f),
      _Retained(light.coneAngle),
      _Retained(light.coneSoftness),
      _Retained(false),
      _Retained(false),
  };
  static_assert(std::size(names) == std::size(values));
  constexpr size_t kParamCount = std::size(names);

  // Storm and the scene index emulation read light parameters from the
  // 'light' container.
  HdDataSourceBaseHandle lightValues[kParamCount];
  std::copy(std::begin(values), std::end(values), lightValues);
  HdContainerDataSourceHandle lightParams = HdRetainedContainerDataSource::New(kParamCount, names, lightValues);

  // Renderers such as HdWolfi read light parameters from the light shader
  // network instead, as UsdImaging provides it for UsdLux lights: a node
  // connected to the 'light' terminal of the universal render context.
  HdDataSourceBaseHandle nodeParams[kParamCount];
  for (size_t i = 0; i < kParamCount; ++i) {
    nodeParams[i] = HdMaterialNodeParameterSchema::Builder().SetValue(values[i]).Build();
  }
  static const TfToken kLightNodeName("light");
  static const TfToken kLightShaderId("DiskLight");
  HdContainerDataSourceHandle lightNode =
      HdMaterialNodeSchema::Builder()
          .SetNodeIdentifier(_Retained(kLightShaderId))
          .SetParameters(HdRetainedContainerDataSource::New(kParamCount, names, nodeParams))
          .SetInputConnections(HdRetainedContainerDataSource::New())
          .Build();
  HdContainerDataSourceHandle lightTerminal = HdMaterialConnectionSchema::Builder()
                                                  .SetUpstreamNodePath(_Retained(kLightNodeName))
                                                  .SetUpstreamNodeOutputName(_Retained(TfToken("out")))
                                                  .Build();
  HdContainerDataSourceHandle network =
      HdMaterialNetworkSchema::Builder()
          .SetNodes(HdRetainedContainerDataSource::New(kLightNodeName, lightNode))
          .SetTerminals(HdRetainedContainerDataSource::New(HdMaterialTerminalTokens->light, lightTerminal))
          .Build();
  const TfToken contextNames[] = {HdMaterialSchemaTokens->universalRenderContext};
  const HdDataSourceBaseHandle contextNetworks[] = {network};
  HdContainerDataSourceHandle material = HdMaterialSchema::BuildRetained(1, contextNames, contextNetworks);

  HdContainerDataSourceHandle xform = HdXformSchema::Builder()
                                          .SetMatrix(_Retained(light.transform))
                                          .SetResetXformStack(_Retained(true))
                                          .Build();
  HdContainerDataSourceHandle visibility = HdVisibilitySchema::Builder().SetVisibility(_Retained(true)).Build();

  return HdRetainedContainerDataSource::New(HdLightSchema::GetSchemaToken(),
                                            lightParams,
                                            HdMaterialSchema::GetSchemaToken(),
                                            material,
                                            HdXformSchema::GetSchemaToken(),
                                            xform,
                                            HdVisibilitySchema::GetSchemaToken(),
                                            visibility);
}

}  // namespace

namespace WolfiHydraEngine_Impl {

// Struct that holds application scene indices created via the
// scene index plugin registration callback facility.
//
// It is also in charge of registering the callback with the scene index
// plugin registration and tracking itself so that it can populate itself
// during the callback.
//
struct _AppSceneIndices : std::enable_shared_from_this<_AppSceneIndices> {
  HdsiSceneGlobalsSceneIndexRefPtr sceneGlobalsSceneIndex;
  HdsiDomeLightCameraVisibilitySceneIndexRefPtr domeLightCameraVisibilitySceneIndex;
  HdsiSceneMaterialPruningSceneIndexRefPtr sceneMaterialPruningSceneIndex;

  _AppSceneIndicesSharedPtr static New(const TfToken& renderInstanceId)
  {
    // Register application managed scene indices via the callback
    // facility which will be invoked during render index construction.
    static std::once_flag registerOnce;
    std::call_once(registerOnce, _Register);

    auto result = std::make_shared<_AppSceneIndices>(renderInstanceId);
    _GetTracker().RegisterInstance(renderInstanceId, result);
    return result;
  }

  _AppSceneIndices(const TfToken& renderInstanceId) : _renderInstanceId(renderInstanceId) {}

  ~_AppSceneIndices()
  {
    _GetTracker().UnregisterInstance(_renderInstanceId);
  }

 private:
  const TfToken _renderInstanceId;

  using _Tracker = HdUtils::RenderInstanceTracker<_AppSceneIndices>;
  static _Tracker& _GetTracker()
  {
    static _Tracker tracker;
    return tracker;
  }

  HdSceneIndexBaseRefPtr _Append(const HdSceneIndexBaseRefPtr& inputScene)
  {
    HdSceneIndexBaseRefPtr sceneIndex = inputScene;

    sceneIndex = sceneGlobalsSceneIndex = HdsiSceneGlobalsSceneIndex::New(sceneIndex);

    sceneIndex = domeLightCameraVisibilitySceneIndex = HdsiDomeLightCameraVisibilitySceneIndex::New(sceneIndex);

    sceneIndex = sceneMaterialPruningSceneIndex = HdsiSceneMaterialPruningSceneIndex::New(sceneIndex);

    return sceneIndex;
  }

  static HdSceneIndexBaseRefPtr _AppendCallback(const std::string& renderInstanceId,
                                                const HdSceneIndexBaseRefPtr& inputScene,
                                                const HdContainerDataSourceHandle& inputArgs)
  {
    _AppSceneIndicesSharedPtr const instance = _GetTracker().GetInstance(renderInstanceId);
    if (!instance) {
      TF_CODING_ERROR("Did not find appSceneIndices instance for %s,", renderInstanceId.c_str());
      return inputScene;
    }
    return instance->_Append(inputScene);
  }

  static void _Register()
  {
    // Insert earlier so downstream scene indices can query and be notified
    // of changes and also declare their dependencies (e.g., to support
    // rendering color spaces).
    const HdSceneIndexPluginRegistry::InsertionPhase insertionPhase = 0;

    // Note:
    // The pattern used below registers the static member fn as a callback,
    // which retreives the scene index instance using the
    // renderInstanceId argument of the callback.

    HdSceneIndexPluginRegistry::GetInstance().RegisterSceneIndexForRenderer(
        std::string(),  // empty string implies all renderers
        &_AppendCallback,
        /* inputArgs = */ nullptr,
        insertionPhase,
        HdSceneIndexPluginRegistry::InsertionOrderAtStart);
  }
};

}  // namespace WolfiHydraEngine_Impl

namespace {

// RAII helper to enable and disable notice batching when using the stage scene
// index.
class _ScopedHydraNoticeBatch {
 public:
  _ScopedHydraNoticeBatch(const HdNoticeBatchingSceneIndexRefPtr& noticeBatchingSceneIndex)
      : _noticeBatchingSceneIndex(noticeBatchingSceneIndex)
  {
    if (_noticeBatchingSceneIndex) {
      _noticeBatchingSceneIndex->SetBatchingEnabled(true);
    }
  }

  ~_ScopedHydraNoticeBatch()
  {
    if (_noticeBatchingSceneIndex) {
      _noticeBatchingSceneIndex->SetBatchingEnabled(false);
    }
  }

 private:
  HdNoticeBatchingSceneIndexRefPtr _noticeBatchingSceneIndex;
};

// ----------------------------------------------------------------------------

bool _IsEnabledTerminalCachingSceneIndex()
{
  static bool result = TfGetEnvSetting(WOLFIHYDRA_ENGINE_ENABLE_CACHING_SCENE_INDEX);

  return result;
}

// Convert WolfiHydraCullStyle to a HdCullStyleTokens value.
static TfToken _CullStyleEnumToToken(WolfiHydraCullStyle cullStyle)
{
  switch (cullStyle) {
    case WolfiHydraCullStyle::CULL_STYLE_NO_OPINION:
      return TfToken();
    case WolfiHydraCullStyle::CULL_STYLE_NOTHING:
      return HdCullStyleTokens->nothing;
    case WolfiHydraCullStyle::CULL_STYLE_BACK:
      return HdCullStyleTokens->back;
    case WolfiHydraCullStyle::CULL_STYLE_FRONT:
      return HdCullStyleTokens->front;
    case WolfiHydraCullStyle::CULL_STYLE_BACK_UNLESS_DOUBLE_SIDED:
      return HdCullStyleTokens->backUnlessDoubleSided;
    default:
      // XXX There is currently no WolfiHydraCullStyle enum value
      // equivalent to HdCullStyleTokens->frontUnlessDoubleSided,
      // but if we add it in the future we need to handle it here.
      TF_CODING_ERROR("WolfiHydraEngine: Unrecognzied enum value %i", int(cullStyle));
      return TfToken();
  }
}

struct _RootOverrides {
  GfMatrix4d transform = GfMatrix4d(1.0);
  bool visibility = true;
};

template<typename ScenePointer> _RootOverrides _GetRootOverrides(const ScenePointer& p)
{
  _RootOverrides overrides;
  if (!p) {
    return overrides;
  }
  overrides.transform = p->GetRootTransform();
  overrides.visibility = p->GetRootVisibility();
  return overrides;
}

template<typename ScenePointer> void _SetRootOverrides(const _RootOverrides& overrides, const ScenePointer& p)
{
  p->SetRootTransform(overrides.transform);
  p->SetRootVisibility(overrides.visibility);
}

}  // anonymous namespace

/// \note
/// We conservatively release/acquire the Python GIL in most of the
/// non-const public methods of WolfiHydraEngine (where scene index's are
/// mutated) using TF_PY_ALLOW_THREADS_IN_SCOPE() to avoid a deadlock when
/// another thread attempts to acquite the GIL while the main thread is
/// holding it.
///
/// While Hydra code is not wrapped to Python (notable exception being
/// Usdviewq.HydraObserver), it is possible for Hydra processing on a thread
/// to call into Python code (for example, when loading an image plugin with
/// Python bindings) in which case the thread will need to acquire the GIL.
///

//----------------------------------------------------------------------------
// Construction
//----------------------------------------------------------------------------

WolfiHydraEngine::WolfiHydraEngine(const Parameters& params)
    : WolfiHydraEngine(params.rootPath,
                       params.excludedPaths,
                       params.invisedPaths,
                       params.rendererPluginId,
                       params.gpuEnabled,
                       params.displayUnloadedPrimsWithBounds,
                       params.allowAsynchronousSceneProcessing,
                       params.enableUsdDrawModes,
                       params.externalHgi)
{
}

WolfiHydraEngine::WolfiHydraEngine(const TfToken& rendererPluginId, const bool gpuEnabled)
    : WolfiHydraEngine(SdfPath::AbsoluteRootPath(), {}, {}, rendererPluginId, gpuEnabled)
{
}

WolfiHydraEngine::WolfiHydraEngine(const TfToken& rendererPluginId, Hgi* externalHgi, const bool gpuEnabled)
    : WolfiHydraEngine(
          SdfPath::AbsoluteRootPath(), {}, {}, rendererPluginId, gpuEnabled, false, false, true, externalHgi)
{
}

WolfiHydraEngine::WolfiHydraEngine(const SdfPath& rootPath,
                                   const SdfPathVector& excludedPaths,
                                   const SdfPathVector& invisedPaths,
                                   const TfToken& rendererPluginId,
                                   const bool gpuEnabled,
                                   const bool displayUnloadedPrimsWithBounds,
                                   const bool allowAsynchronousSceneProcessing,
                                   const bool enableUsdDrawModes,
                                   Hgi* externalHgi)
    : _hgi(),
      _hgiDriver(HdDriver()),
      _displayUnloadedPrimsWithBounds(displayUnloadedPrimsWithBounds),
      _gpuEnabled(gpuEnabled),
      _selTracker(std::make_shared<HdxSelectionTracker>()),
      _selectionColor(1.0f, 1.0f, 0.0f, 1.0f),
      _domeLightCameraVisibility(true),
      _rootPath(rootPath),
      _excludedPrimPaths(excludedPaths),
      _invisedPrimPaths(invisedPaths),
      _isPopulated(false),
      _allowAsynchronousSceneProcessing(allowAsynchronousSceneProcessing),
      _enableUsdDrawModes(enableUsdDrawModes)
{
  if (externalHgi != nullptr) {
    _hgiDriver.name = HgiTokens->renderDriver;
    _hgiDriver.driver = VtValue(externalHgi);
  }

  if (!_gpuEnabled && _hgiDriver.name == HgiTokens->renderDriver && _hgiDriver.driver.IsHolding<Hgi*>()) {
    TF_WARN("Trying to share GPU resources while disabling the GPU.");
    _gpuEnabled = true;
  }

  // Renderer and scene indices are initialized by the plugin system.
  if (!SetRendererPlugin(!rendererPluginId.IsEmpty() ? rendererPluginId : _GetDefaultRendererPluginId())) {
    TF_CODING_ERROR("No renderer plugins found!");
  }
}

void WolfiHydraEngine::_DestroyHydraObjects()
{
  TRACE_FUNCTION();

  // Destroy objects in opposite order of construction.

  {
    TRACE_SCOPE("Destroy renderer");
    _renderer = nullptr;
  }

  {
    TRACE_SCOPE("Destroying terminal scene index");

    _terminalSceneIndex = nullptr;
    _cachingSceneIndex = nullptr;
    _appSceneIndices = nullptr;
    _viewportGuideInserted = false;
    _transformGizmoInserted = false;
    _cameraLightInserted = false;
  }

  {
    TRACE_SCOPE("Destroy UsdImaging scene indices");

    _displayStyleSceneIndex = nullptr;
    _rootOverridesSceneIndex = nullptr;
    _lightPruningSceneIndex = nullptr;
    _usdImagingSceneIndex = nullptr;
  }

  {
    TRACE_SCOPE("Task controller scene index");

    _taskControllerSceneIndex = TfNullPtr;
  }

  _mergingSceneIndex = nullptr;
}

WolfiHydraEngine::~WolfiHydraEngine()
{
  TRACE_FUNCTION();

  TF_PY_ALLOW_THREADS_IN_SCOPE();

  _DestroyHydraObjects();
}

//----------------------------------------------------------------------------
// Rendering
//----------------------------------------------------------------------------

void WolfiHydraEngine::PrepareBatch(const UsdPrim& root, const WolfiHydraRenderParams& params)
{
  if (ARCH_UNLIKELY(!_HasRenderer())) {
    return;
  }

  if (!_CanPrepare(root)) {
    return;
  }

  HD_TRACE_FUNCTION();
  TF_PY_ALLOW_THREADS_IN_SCOPE();

  // Scene time.
  {
    _PreSetTime(params);
    // SetTime will only react if time actually changes.
    _usdImagingSceneIndex->SetTime(params.frame);
    _SetSceneGlobalsCurrentFrame(params.frame);
    _PostSetTime(params);
  }

  // Miscellaneous scene render configuration parameters.
  if (_appSceneIndices) {
    if (HdsiSceneMaterialPruningSceneIndexRefPtr const& si = _appSceneIndices->sceneMaterialPruningSceneIndex) {
      si->SetEnabled(!params.enableSceneMaterials);
    }
  }
  if (_lightPruningSceneIndex) {
    if (_lightPruningSceneIndexEnableSceneLights != params.enableSceneLights) {
      _lightPruningSceneIndex->SetPathPredicate(params.enableSceneLights
                                                    // Empty predicate means we prune nothing.
                                                    ?
                                                    HdsiPrimTypeAndPathPruningSceneIndex::PathPredicate()
                                                    // Predicate matches every path.
                                                    // Thus, scene index prunes every prim
                                                    // matching the prim types given earlier.
                                                    :
                                                    [](const SdfPath& a) { return true; });
      _lightPruningSceneIndexEnableSceneLights = params.enableSceneLights;
    }
  }
  if (_displayStyleSceneIndex) {
    _displayStyleSceneIndex->SetCullStyleFallback(_CullStyleEnumToToken(params.cullStyle));
  }

  // Populate after setting time & configuration parameters above,
  // to avoid extra unforced rounds of invalidation after population.
  if (!_isPopulated) {
    auto stage = root.GetStage();
    _ScopedHydraNoticeBatch noticeBatch(_usdImagingSceneIndex->GetPostInstancingNoticeBatchingSceneIndex());

    // Set timeCodesPerSecond in HdsiSceneGlobalsSceneIndex.
    if (_appSceneIndices) {
      if (auto& sgsi = _appSceneIndices->sceneGlobalsSceneIndex) {
        sgsi->SetTimeCodesPerSecond(stage->GetTimeCodesPerSecond());
      }
    }

    // XXX(USD-7113): Add pruning based on _rootPath

    // XXX(USD-7115): Add invis overrides from _invisedPrimPaths.

    TF_VERIFY(_usdImagingSceneIndex);
    _usdImagingSceneIndex->SetStage(stage);

    _isPopulated = true;
  }
}

void WolfiHydraEngine::_PrepareRender(const WolfiHydraRenderParams& params)
{
  TfTokenVector renderTags;
  _ComputeRenderTags(params, &renderTags);

  if (_taskControllerSceneIndex) {
    _taskControllerSceneIndex->SetFreeCameraClipPlanes(params.clipPlanes);
    _taskControllerSceneIndex->SetRenderTags(renderTags);
    _taskControllerSceneIndex->SetRenderParams(_MakeHydraWolfiHydraRenderParams(params));
  }
  else {
    TF_CODING_ERROR("No task controller scene index.");
  }
}

void WolfiHydraEngine::_SetActiveRenderSettingsPrimFromStageMetadata(UsdStageWeakPtr stage)
{
  if (!TF_VERIFY(stage)) {
    return;
  }

  HdSceneIndexBaseRefPtr const terminalSceneIndex = _GetTerminalSceneIndex();
  if (!TF_VERIFY(terminalSceneIndex)) {
    return;
  }

  // If we already have an opinion, skip the stage metadata.
  if (!HdUtils::HasActiveRenderSettingsPrim(terminalSceneIndex)) {
    std::string pathStr;
    if (stage->HasAuthoredMetadata(UsdRenderTokens->renderSettingsPrimPath)) {
      stage->GetMetadata(UsdRenderTokens->renderSettingsPrimPath, &pathStr);
    }
    // Add the delegateId prefix since the scene globals scene index is
    // inserted into the merging scene index.
    if (!pathStr.empty()) {
      SetActiveRenderSettingsPrimPath(SdfPath(pathStr));
    }
  }
}

void WolfiHydraEngine::_UpdateDomeLightCameraVisibility()
{
  // The application communicates the dome light camera visibility
  // (that is whether to see the dome light texture behind the geometry)
  // through a render setting.
  //
  // Render settings set on a render delegate are not (yet) seen by
  // a scene index. So we pick it up here and set it on a scene index
  // populating the respective data for each dome light.
  //
  // Note that hdPrman and hdStorm implement dome light camera visibility
  // differently.
  //
  // hdPrman (at least when compiled against HDSI_API_VERSION >= 16) is
  // reading the dome light camera visibility from the corresponding data
  // source for the corresponding dome light in the scene index.
  //
  // Storm (or more precisely, the HdxSkydomeTask in Storm's render graph)
  // is actually reading the render setting.
  //
  // We might revisit the implementation of _UpdateDomeLightCameraVisibility
  // as we move towards Hydra 2.0 render delegates and render settings are
  // communicated in-band through scene indices.

  // The absence of a setting in the map is the same as camera visibility
  // being on.
  bool domeLightCamVisSetting;
  if (_renderer) {
    HdLegacyRenderControlInterface* const renderControl = _renderer->GetLegacyRenderControl();
    if (!renderControl) {
      return;
    }
    const VtValue v = renderControl->GetRenderSetting(HdRenderSettingsTokens->domeLightCameraVisibility);
    domeLightCamVisSetting = v.GetWithDefault<bool>(true);
  }
  else {
    return;
  }

  if (_domeLightCameraVisibility != domeLightCamVisSetting) {
    _domeLightCameraVisibility = domeLightCamVisSetting;

    if (HdsiDomeLightCameraVisibilitySceneIndexRefPtr const& si = _appSceneIndices->domeLightCameraVisibilitySceneIndex)
    {
      si->SetDomeLightCameraVisibility(domeLightCamVisSetting);
    }
  }
}

void WolfiHydraEngine::_SetBBoxParams(const BBoxVector& bboxes, const GfVec4f& bboxLineColor, float bboxLineDashSize)
{
  if (ARCH_UNLIKELY(!_HasRenderer())) {
    return;
  }

  HdxBoundingBoxTaskParams params;
  params.bboxes = bboxes;
  params.color = bboxLineColor;
  params.dashSize = bboxLineDashSize;

  if (_taskControllerSceneIndex) {
    _taskControllerSceneIndex->SetBBoxParams(params);
  }
  else {
    TF_CODING_ERROR("No task controller scene index.");
  }
}

void WolfiHydraEngine::RenderBatch(const SdfPathVector& paths, const WolfiHydraRenderParams& params)
{
  if (ARCH_UNLIKELY(!_HasRenderer())) {
    return;
  }

  TF_PY_ALLOW_THREADS_IN_SCOPE();

  _UpdateHydraCollection(&_renderCollection, paths, params);
  if (_taskControllerSceneIndex) {
    _taskControllerSceneIndex->SetCollection(_renderCollection);
  }
  else {
    TF_CODING_ERROR("No task controller scene index.");
  }

  _PrepareRender(params);

  SetColorCorrectionSettings(
      params.colorCorrectionMode, params.ocioDisplay, params.ocioView, params.ocioColorSpace, params.ocioLook);

  _SetBBoxParams(params.bboxes, params.bboxLineColor, params.bboxLineDashSize);

  // XXX App sets the clear color via 'params' instead of setting up Aovs
  // that has clearColor in their descriptor. So for now we must pass this
  // clear color to the color AOV.
  HdAovDescriptor colorAovDesc;
  if (_taskControllerSceneIndex) {
    _taskControllerSceneIndex->SetEnableSelection(params.highlight);
    colorAovDesc = _taskControllerSceneIndex->GetRenderOutputSettings(HdAovTokens->color);
  }

  if (colorAovDesc.format != HdFormatInvalid) {
    colorAovDesc.clearValue = VtValue(params.clearColor);
    if (_taskControllerSceneIndex) {
      _taskControllerSceneIndex->SetRenderOutputSettings(HdAovTokens->color, colorAovDesc);
    }
  }

  _UpdateDomeLightCameraVisibility();

  const VtValue selectionValue(_selTracker);
  if (_renderer) {
    if (HdLegacyRenderControlInterface* const renderControl = _renderer->GetLegacyRenderControl()) {
      renderControl->SetTaskContextData(HdxTokens->selectionState, selectionValue);
    }
  }
  if (_taskControllerSceneIndex) {
    _Execute(params, _taskControllerSceneIndex->GetRenderingTaskPaths());
  }
  else {
    TF_CODING_ERROR("No task controller scene index.");
  }
}

void WolfiHydraEngine::Render(const UsdPrim& root, const WolfiHydraRenderParams& params)
{
  if (ARCH_UNLIKELY(!_HasRenderer())) {
    return;
  }

  // We release/acquire the GIL in PrepareBatch and RenderBatch.
  PrepareBatch(root, params);

  // XXX(UsdImagingPaths): This bit is weird: we get the stage from "root",
  // gate population by _rootPath (which may be different), and then pass
  // root.GetPath() to hydra as the root to draw from. Note that this
  // produces incorrect results in UsdImagingDelegate for native instancing.
  const SdfPathVector paths = {root.GetPath()};

  RenderBatch(paths, params);
}

bool WolfiHydraEngine::IsConverged() const
{
  if (_renderer) {
    if (!_taskControllerSceneIndex) {
      TF_CODING_ERROR("No task controller scene index.");
      return true;
    }
    if (HdLegacyRenderControlInterface* const renderControl = _renderer->GetLegacyRenderControl()) {
      return renderControl->AreTasksConverged(_taskControllerSceneIndex->GetRenderingTaskPaths());
    }
    return true;
  }
  return true;
}

//----------------------------------------------------------------------------
// Root and Transform Visibility
//----------------------------------------------------------------------------

void WolfiHydraEngine::SetRootTransform(GfMatrix4d const& xf)
{
  if (ARCH_UNLIKELY(!_HasRenderer())) {
    return;
  }

  TF_PY_ALLOW_THREADS_IN_SCOPE();

  _rootOverridesSceneIndex->SetRootTransform(xf);
}

void WolfiHydraEngine::SetRootVisibility(const bool isVisible)
{
  if (ARCH_UNLIKELY(!_HasRenderer())) {
    return;
  }

  TF_PY_ALLOW_THREADS_IN_SCOPE();

  _rootOverridesSceneIndex->SetRootVisibility(isVisible);
}

void WolfiHydraEngine::SetViewportGuide(double size, double spacing, bool visible)
{
  size = std::max(size, 0.0);
  spacing = std::max(spacing, 0.0);

  const bool sameShape = std::abs(_viewportGuideSize - size) < kViewportGuideEpsilon &&
                         std::abs(_viewportGuideSpacing - spacing) < kViewportGuideEpsilon;
  if (sameShape && _viewportGuideVisible == visible) {
    return;
  }

  _viewportGuideSize = size;
  _viewportGuideSpacing = spacing;
  _viewportGuideVisible = visible;

  if (!_viewportGuideSceneIndex) {
    _viewportGuideSceneIndex = HdRetainedSceneIndex::New();
  }

  _viewportGuideSceneIndex->RemovePrims({HdSceneIndexObserver::RemovedPrimEntry(kViewportGuideRootPath)});

  if (size > 0.0 && spacing > 0.0) {
    HdRetainedSceneIndex::AddedPrimEntries entries;
    _BuildGuidePrims(size, spacing, &entries);
    if (!entries.empty()) {
      _viewportGuideSceneIndex->AddPrims(entries);
    }
  }

  SetViewportGuideVisible(visible);
}

void WolfiHydraEngine::SetViewportGuideVisible(bool visible)
{
  _viewportGuideVisible = visible;

  if (!_mergingSceneIndex || !_viewportGuideSceneIndex) {
    return;
  }

  if (visible) {
    if (!_viewportGuideInserted) {
      _mergingSceneIndex->InsertInputScenes({{_viewportGuideSceneIndex, kViewportGuideRootPath}});
      _viewportGuideInserted = true;
    }
  }
  else if (_viewportGuideInserted) {
    _mergingSceneIndex->RemoveInputScene(_viewportGuideSceneIndex);
    _viewportGuideInserted = false;
  }
}

void WolfiHydraEngine::SetTransformGizmo(const GfVec3d& pivot,
                                         double size,
                                         WolfiHydraTransformGizmoMode mode,
                                         bool visible)
{
  size = std::max(size, 0.0);
  const bool sameShape = (_transformGizmoPivot == pivot) &&
                         std::abs(_transformGizmoSize - size) < kViewportGuideEpsilon && _transformGizmoMode == mode;
  if (sameShape && _transformGizmoVisible == visible) {
    return;
  }

  _transformGizmoPivot = pivot;
  _transformGizmoSize = size;
  _transformGizmoMode = mode;
  _transformGizmoVisible = visible;

  if (!_transformGizmoSceneIndex) {
    _transformGizmoSceneIndex = HdRetainedSceneIndex::New();
  }

  _transformGizmoSceneIndex->RemovePrims({HdSceneIndexObserver::RemovedPrimEntry(kTransformGizmoRootPath)});
  if (visible && mode != WolfiHydraTransformGizmoMode::None && size > 0.0) {
    HdRetainedSceneIndex::AddedPrimEntries entries;
    _BuildTransformGizmoPrims(pivot, size, mode, &entries);
    if (!entries.empty()) {
      _transformGizmoSceneIndex->AddPrims(entries);
    }
  }

  SetTransformGizmoVisible(visible);
}

void WolfiHydraEngine::SetTransformGizmoVisible(bool visible)
{
  _transformGizmoVisible = visible;

  if (!_mergingSceneIndex || !_transformGizmoSceneIndex) {
    return;
  }

  if (visible) {
    if (!_transformGizmoInserted) {
      _mergingSceneIndex->InsertInputScenes({{_transformGizmoSceneIndex, kTransformGizmoRootPath}});
      _transformGizmoInserted = true;
    }
  }
  else if (_transformGizmoInserted) {
    _mergingSceneIndex->RemoveInputScene(_transformGizmoSceneIndex);
    _transformGizmoInserted = false;
  }
}

void WolfiHydraEngine::SetCameraLight(const WolfiHydraCameraLight& light, bool visible)
{
  if (!_cameraLightSceneIndex) {
    _cameraLightSceneIndex = HdRetainedSceneIndex::New();
  }

  if (!_cameraLightValid || !(_cameraLight == light)) {
    _cameraLight = light;
    _cameraLightValid = true;
    // Re-adding an existing path replaces its data source.
    _cameraLightSceneIndex->AddPrims(
        {{kCameraLightPath, HdPrimTypeTokens->diskLight, _BuildCameraLightDataSource(light)}});
  }

  SetCameraLightVisible(visible);
}

void WolfiHydraEngine::SetCameraLightVisible(bool visible)
{
  _cameraLightVisible = visible;

  if (!_mergingSceneIndex || !_cameraLightSceneIndex) {
    return;
  }

  if (visible) {
    if (!_cameraLightInserted) {
      _mergingSceneIndex->InsertInputScenes({{_cameraLightSceneIndex, kCameraLightPath}});
      _cameraLightInserted = true;
    }
  }
  else if (_cameraLightInserted) {
    _mergingSceneIndex->RemoveInputScene(_cameraLightSceneIndex);
    _cameraLightInserted = false;
  }
}

//----------------------------------------------------------------------------
// Camera and Light State
//----------------------------------------------------------------------------

void WolfiHydraEngine::SetRenderViewport(GfVec4d const& viewport)
{
  if (ARCH_UNLIKELY(!_HasRenderer())) {
    return;
  }

  TF_PY_ALLOW_THREADS_IN_SCOPE();

  if (_taskControllerSceneIndex) {
    _taskControllerSceneIndex->SetRenderViewport(viewport);
  }
  else {
    TF_CODING_ERROR("No task controller scene index.");
  }
}

void WolfiHydraEngine::SetFraming(CameraUtilFraming const& framing)
{
  if (ARCH_UNLIKELY(!_HasRenderer())) {
    return;
  }

  TF_PY_ALLOW_THREADS_IN_SCOPE();

  if (_taskControllerSceneIndex) {
    _taskControllerSceneIndex->SetFraming(framing);
  }
  else {
    TF_CODING_ERROR("No task controller scene index.");
  }
}

void WolfiHydraEngine::SetOverrideWindowPolicy(const std::optional<CameraUtilConformWindowPolicy>& policy)
{
  if (ARCH_UNLIKELY(!_HasRenderer())) {
    return;
  }

  TF_PY_ALLOW_THREADS_IN_SCOPE();

  if (_taskControllerSceneIndex) {
    _taskControllerSceneIndex->SetOverrideWindowPolicy(policy);
  }
  else {
    TF_CODING_ERROR("No task controller scene index.");
  }
}

void WolfiHydraEngine::SetRenderBufferSize(GfVec2i const& size)
{
  if (ARCH_UNLIKELY(!_HasRenderer())) {
    return;
  }

  TF_PY_ALLOW_THREADS_IN_SCOPE();

  if (_taskControllerSceneIndex) {
    _taskControllerSceneIndex->SetRenderBufferSize(size);
  }
  else {
    TF_CODING_ERROR("No task controller scene index.");
  }
}

void WolfiHydraEngine::SetWindowPolicy(CameraUtilConformWindowPolicy policy)
{
  if (ARCH_UNLIKELY(!_HasRenderer())) {
    return;
  }

  TF_PY_ALLOW_THREADS_IN_SCOPE();

  // Note: Free cam uses SetCameraState, which expects the frustum to be
  // pre-adjusted for the viewport size.

  // XXX(USD-7115): window policy
}

void WolfiHydraEngine::SetCameraPath(SdfPath const& id)
{
  if (ARCH_UNLIKELY(!_HasRenderer())) {
    return;
  }

  TF_PY_ALLOW_THREADS_IN_SCOPE();

  if (_taskControllerSceneIndex) {
    _taskControllerSceneIndex->SetCameraPath(id);
  }
  else {
    TF_CODING_ERROR("No task controller scene index.");
  }

  // The camera that is set for viewing will also be used for
  // time sampling.
  // XXX(HYD-2304): motion blur shutter window.
  // Set camera path on HdsiSceneGlobalsSceneIndex.
  if (_appSceneIndices) {
    if (auto& sgsi = _appSceneIndices->sceneGlobalsSceneIndex) {
      sgsi->SetPrimaryCameraPrimPath(id);
    }
  }
}

void WolfiHydraEngine::SetCameraState(const GfMatrix4d& viewMatrix, const GfMatrix4d& projectionMatrix)
{
  if (ARCH_UNLIKELY(!_HasRenderer())) {
    return;
  }

  TF_PY_ALLOW_THREADS_IN_SCOPE();

  if (_taskControllerSceneIndex) {
    _taskControllerSceneIndex->SetFreeCameraMatrices(viewMatrix, projectionMatrix);
  }
  else {
    TF_CODING_ERROR("No task controller scene index.");
  }
}

void WolfiHydraEngine::SetLightingState(GlfSimpleLightingContextPtr const& src)
{
  if (ARCH_UNLIKELY(!_HasRenderer())) {
    return;
  }

  TF_PY_ALLOW_THREADS_IN_SCOPE();

  if (_taskControllerSceneIndex) {
    _taskControllerSceneIndex->SetLightingState(src);
  }
  else {
    TF_CODING_ERROR("No task controller scene index.");
  }
}

void WolfiHydraEngine::SetLightingState(GlfSimpleLightVector const& lights,
                                        GlfSimpleMaterial const& material,
                                        GfVec4f const& sceneAmbient)
{
  if (ARCH_UNLIKELY(!_HasRenderer())) {
    return;
  }

  TF_PY_ALLOW_THREADS_IN_SCOPE();

  // we still use _lightingContextForOpenGLState for convenience, but
  // set the values directly.
  if (!_lightingContextForOpenGLState) {
    _lightingContextForOpenGLState = GlfSimpleLightingContext::New();
  }
  _lightingContextForOpenGLState->SetLights(lights);
  _lightingContextForOpenGLState->SetMaterial(material);
  _lightingContextForOpenGLState->SetSceneAmbient(sceneAmbient);
  _lightingContextForOpenGLState->SetUseLighting(lights.size() > 0);

  if (_taskControllerSceneIndex) {
    _taskControllerSceneIndex->SetLightingState(_lightingContextForOpenGLState);
  }
  else {
    TF_CODING_ERROR("No task controller scene index.");
  }
}

//----------------------------------------------------------------------------
// Selection Highlighting
//----------------------------------------------------------------------------

void WolfiHydraEngine::SetSelected(SdfPathVector const& paths)
{
  if (ARCH_UNLIKELY(!_HasRenderer())) {
    return;
  }

  TF_PY_ALLOW_THREADS_IN_SCOPE();

  _usdImagingSceneIndex->ClearSelection();

  for (const SdfPath& path : paths) {
    _usdImagingSceneIndex->AddSelection(path);
  }
  return;
}

void WolfiHydraEngine::ClearSelected()
{
  if (ARCH_UNLIKELY(!_HasRenderer())) {
    return;
  }

  TF_PY_ALLOW_THREADS_IN_SCOPE();

  _usdImagingSceneIndex->ClearSelection();
  return;
}

HdSelectionSharedPtr WolfiHydraEngine::_GetSelection() const
{
  if (HdSelectionSharedPtr const selection = _selTracker->GetSelectionMap()) {
    return selection;
  }

  return std::make_shared<HdSelection>();
}

void WolfiHydraEngine::AddSelected(SdfPath const& path, int instanceIndex)
{
  if (ARCH_UNLIKELY(!_HasRenderer())) {
    return;
  }

  TF_PY_ALLOW_THREADS_IN_SCOPE();

  _usdImagingSceneIndex->AddSelection(path);
  return;
}

void WolfiHydraEngine::SetSelectionColor(GfVec4f const& color)
{
  if (ARCH_UNLIKELY(!_HasRenderer())) {
    return;
  }

  TF_PY_ALLOW_THREADS_IN_SCOPE();

  _selectionColor = color;

  if (_taskControllerSceneIndex) {
    _taskControllerSceneIndex->SetSelectionColor(_selectionColor);
  }
  else {
    TF_CODING_ERROR("No task controller scene index.");
  }
}

//----------------------------------------------------------------------------
// Picking
//----------------------------------------------------------------------------

bool WolfiHydraEngine::TestIntersection(const GfMatrix4d& viewMatrix,
                                        const GfMatrix4d& projectionMatrix,
                                        const UsdPrim& root,
                                        const WolfiHydraRenderParams& params,
                                        GfVec3d* outHitPoint,
                                        GfVec3d* outHitNormal,
                                        SdfPath* outHitPrimPath,
                                        SdfPath* outHitInstancerPath,
                                        int* outHitInstanceIndex,
                                        HdInstancerContext* outInstancerContext)
{
  PickParams pickParams = {HdxPickTokens->resolveNearestToCenter};
  IntersectionResultVector results;

  if (TestIntersection(pickParams, viewMatrix, projectionMatrix, root, params, &results)) {
    if (results.size() != 1) {
      // Since we are in nearest-hit mode, we expect allHits to have a
      // single point in it.
      return false;
    }
    IntersectionResult& result = results.front();
    if (outHitPoint) {
      *outHitPoint = result.hitPoint;
    }
    if (outHitNormal) {
      *outHitNormal = result.hitNormal;
    }
    if (outHitPrimPath) {
      *outHitPrimPath = result.hitPrimPath;
    }
    if (outHitInstancerPath) {
      *outHitInstancerPath = result.hitInstancerPath;
    }
    if (outHitInstanceIndex) {
      *outHitInstanceIndex = result.hitInstanceIndex;
    }
    if (outInstancerContext) {
      *outInstancerContext = result.instancerContext;
    }
    return true;
  }
  return false;
}

SdfPath WolfiHydraEngine::_GetInstancerForPrim(const SdfPath& sceneIndexPath) const
{
  if (_GetTerminalSceneIndex()) {
    const auto schema = HdInstancedBySchema::GetFromParent(
        _GetTerminalSceneIndex()->GetPrim(sceneIndexPath).dataSource);
    HdPathArrayDataSourceHandle const ds = schema.GetPaths();
    if (!ds) {
      return SdfPath();
    }
    const VtArray<SdfPath>& paths = ds->GetTypedValue(0.0f);
    if (paths.empty()) {
      return SdfPath();
    }
    return paths[0];
  }
  return SdfPath();
}

bool WolfiHydraEngine::TestIntersection(const PickParams& pickParams,
                                        const GfMatrix4d& viewMatrix,
                                        const GfMatrix4d& projectionMatrix,
                                        const UsdPrim& root,
                                        const WolfiHydraRenderParams& params,
                                        IntersectionResultVector* outResults)
{
  if (ARCH_UNLIKELY(!_HasRenderer())) {
    return false;
  }

  TF_PY_ALLOW_THREADS_IN_SCOPE();

  PrepareBatch(root, params);

  // XXX(UsdImagingPaths): This is incorrect...  "Root" points to a USD
  // subtree, but the subtree in the hydra namespace might be very different
  // (e.g. for native instancing).  We need a translation step.
  const SdfPathVector paths = {root.GetPath()};
  _UpdateHydraCollection(&_intersectCollection, paths, params);

  _PrepareRender(params);

  HdxPickHitVector allHits;
  HdxPickTaskContextParams pickCtxParams;
  pickCtxParams.resolveMode = pickParams.resolveMode;
  pickCtxParams.viewMatrix = viewMatrix;
  pickCtxParams.projectionMatrix = projectionMatrix;
  pickCtxParams.clipPlanes = params.clipPlanes;
  pickCtxParams.collection = _intersectCollection;
  pickCtxParams.outHits = &allHits;
  const VtValue vtPickCtxParams(pickCtxParams);

  if (_renderer) {
    if (HdLegacyRenderControlInterface* const renderControl = _renderer->GetLegacyRenderControl()) {
      renderControl->SetTaskContextData(HdxPickTokens->pickParams, vtPickCtxParams);
    }
  }
  if (_taskControllerSceneIndex) {
    _Execute(params, _taskControllerSceneIndex->GetPickingTaskPaths());
  }
  else {
    TF_CODING_ERROR("No task controller scene index.");
  }

  // return false if there were no hits
  if (allHits.size() == 0) {
    return false;
  }

  for (HdxPickHit& hit : allHits) {
    IntersectionResult res;

    const HdxPrimOriginInfo info = HdxPrimOriginInfo::FromPickHit(_GetTerminalSceneIndex(), hit);
    res.hitPrimPath = info.GetFullPath();
    res.instancerContext = info.ComputeInstancerContext();
    if (!res.instancerContext.empty()) {
      res.hitInstancerPath = res.instancerContext.back().first;
    }

    res.hitPoint = hit.worldSpaceHitPoint;
    res.hitNormal = hit.worldSpaceHitNormal;
    res.hitInstanceIndex = hit.instanceIndex;

    if (outResults) {
      outResults->push_back(res);
    }
  }

  return true;
}

bool WolfiHydraEngine::DecodeIntersection(unsigned char const primIdColor[4],
                                          unsigned char const instanceIdColor[4],
                                          SdfPath* outHitPrimPath,
                                          SdfPath* outHitInstancerPath,
                                          int* outHitInstanceIndex,
                                          HdInstancerContext* outInstancerContext)
{
  const int primIdx = HdxPickTask::DecodeIDRenderColor(primIdColor);
  const int instanceIdx = HdxPickTask::DecodeIDRenderColor(instanceIdColor);

  return DecodeIntersection(
      primIdx, instanceIdx, outHitPrimPath, outHitInstancerPath, outHitInstanceIndex, outInstancerContext);
}

bool WolfiHydraEngine::DecodeIntersection(const int primIdx,
                                          const int instanceIdx,
                                          SdfPath* const outHitPrimPath,
                                          SdfPath* const outHitInstancerPath,
                                          int* const outHitInstanceIndex,
                                          HdInstancerContext* const outInstancerContext)
{
  SdfPath sceneIndexPath;
  if (_renderer) {
    if (HdLegacyRenderControlInterface* const renderControl = _renderer->GetLegacyRenderControl()) {
      sceneIndexPath = renderControl->GetRprimPathFromPrimId(primIdx);
    }
  }

  if (sceneIndexPath.IsEmpty()) {
    return false;
  }

  HdxPickHit hit;
  hit.objectId = sceneIndexPath;
  hit.instanceIndex = instanceIdx;

  const HdxPrimOriginInfo info = HdxPrimOriginInfo::FromPickHit(_GetTerminalSceneIndex(), hit);
  if (outHitPrimPath) {
    *outHitPrimPath = info.GetFullPath();
  }

  if (outInstancerContext) {
    *outInstancerContext = info.ComputeInstancerContext();
  }
  if (outHitInstancerPath) {
    const HdInstancerContext& ctx = outInstancerContext ? *outInstancerContext : info.ComputeInstancerContext();
    if (!ctx.empty()) {
      *outHitInstancerPath = ctx.back().first;
    }
  }

  if (outHitInstanceIndex) {
    *outHitInstanceIndex = instanceIdx;
  }

  return true;
}

//----------------------------------------------------------------------------
// Renderer Plugin Management
//----------------------------------------------------------------------------

/* static */
TfTokenVector WolfiHydraEngine::GetRendererPlugins()
{
  HfPluginDescVector pluginDescriptors;
  HdRendererPluginRegistry::GetInstance().GetPluginDescs(&pluginDescriptors);

  TfTokenVector plugins;
  for (size_t i = 0; i < pluginDescriptors.size(); ++i) {
    plugins.push_back(pluginDescriptors[i].id);
  }
  return plugins;
}

/* static */
std::string WolfiHydraEngine::GetRendererDisplayName(TfToken const& id)
{
  HfPluginDesc pluginDescriptor;
  bool foundPlugin = HdRendererPluginRegistry::GetInstance().GetPluginDesc(id, &pluginDescriptor);

  if (!foundPlugin) {
    return std::string();
  }

  // Storm's display name is GL, but that's just confusing since it
  // also has Metal and Vulkan implementations. Change it here for now,
  // eventually it will have to be properly renamed.
  static const TfToken _stormRendererPluginName("HdStormRendererPlugin");
  if (pluginDescriptor.id == _stormRendererPluginName) {
    return "Storm";
  }

  return pluginDescriptor.displayName;
}

std::string WolfiHydraEngine::GetRendererHgiDisplayName() const
{
  if (!_hgi) {
    return "";
  }

  return _hgi->GetAPIName();
}

bool WolfiHydraEngine::GetGPUEnabled() const
{
  return _gpuEnabled;
}

TfToken WolfiHydraEngine::GetCurrentRendererId() const
{
  if (_renderer) {
    return _renderer.GetPluginId();
  }
  return TfToken();
}

void WolfiHydraEngine::_InitializeHgiIfNecessary()
{
  // If the client of WolfiHydraEngine does not provide a HdDriver, we
  // construct a default one that is owned by WolfiHydraEngine.
  // The cleanest pattern is for the client app to provide this since you
  // may have multiple WolfiHydraEngines in one app that ideally all use
  // the same HdDriver and Hgi to share GPU resources.
  if (_gpuEnabled && _hgiDriver.driver.IsEmpty()) {
    // Prefer Vulkan if it's available.
    _hgi = Hgi::CreateNamedHgi(HgiTokens->Vulkan);
    if (!_hgi) {
      // Fall back to the platform default if Vulkan is unavailable.
      _hgi = Hgi::CreatePlatformDefaultHgi();
    }
    _hgiDriver.name = HgiTokens->renderDriver;
    _hgiDriver.driver = VtValue(_hgi.get());
  }
}

bool WolfiHydraEngine::SetRendererPlugin(TfToken const& id)
{
  _InitializeHgiIfNecessary();

  HdRendererPluginRegistry& registry = HdRendererPluginRegistry::GetInstance();

  const HdRendererCreateArgsSchema rendererCreateArgs(
      HdRendererCreateArgsSchema::Builder()
          .SetGpuEnabled(HdRetainedTypedSampledDataSource<bool>::New(_gpuEnabled))
          .SetDrivers(HdRetainedContainerDataSource::New(
              HdRendererCreateArgsSchemaTokens->hgi,
              HdRetainedTypedSampledDataSource<Hgi*>::New(_hgiDriver.driver.GetWithDefault<Hgi*>(nullptr))))
          .Build());

  const TfToken resolvedId = id.IsEmpty() ? registry.GetDefaultPluginId(rendererCreateArgs) : id;

  if (_renderer && _renderer.GetPluginId() == resolvedId) {
    return true;
  }

  HdRendererPluginHandle const plugin = registry.GetOrCreateRendererPlugin(resolvedId);
  if (!plugin) {
    TF_CODING_ERROR("Invalid plugin id %s", resolvedId.GetText());
    return false;
  }

  std::string errorStr;
  if (!plugin->IsSupported(rendererCreateArgs, &errorStr)) {
    TF_CODING_ERROR("Plugin %s is unsupported: %s", resolvedId.GetText(), errorStr.c_str());
    return false;
  }

  HdContainerDataSourceHandle const sceneIndexCreateArgs = HdOverlayContainerDataSource::OverlayedContainerDataSources(
      plugin->GetSceneIndexCreateArgs(),
      HdRetainedContainerDataSource::New(
          UsdImagingSceneIndexCreateArgsSchema::GetSchemaToken(),
          UsdImagingSceneIndexCreateArgsSchema::Builder()
              .SetAddDrawModeSceneIndex(HdRetainedTypedSampledDataSource<bool>::New(_enableUsdDrawModes))
              .SetDisplayUnloadedPrimsWithBounds(
                  HdRetainedTypedSampledDataSource<bool>::New(_displayUnloadedPrimsWithBounds))
              .Build()));

  TF_PY_ALLOW_THREADS_IN_SCOPE();

  return _CreateSceneIndicesAndRenderer(plugin, rendererCreateArgs, sceneIndexCreateArgs);
}

bool WolfiHydraEngine::_CreateSceneIndicesAndRenderer(HdRendererPluginHandle const& plugin,
                                                      HdRendererCreateArgsSchema const& rendererCreateArgs,
                                                      HdContainerDataSourceHandle const& sceneIndexCreateArgs)
{
  TRACE_FUNCTION();

  const _RootOverrides rootOverrides = _GetRootOverrides(_rootOverridesSceneIndex);

  _DestroyHydraObjects();

  _isPopulated = false;

  _mergingSceneIndex = HdMergingSceneIndex::New();

  {
    TRACE_SCOPE("Post-merging scene indices");

    // Setup scene indices following HdMergingSceneIndex.

    const std::string rendererDisplayName = plugin->GetDisplayName();

    HdSceneIndexBaseRefPtr sceneIndex = _mergingSceneIndex;
    if (!rendererDisplayName.empty()) {
      // Use the render delegate ptr (rather than 'this' ptr) for generating
      // the unique id.
      const std::string renderInstanceId = TfStringPrintf(
          "WolfiHydraEngine_%s_%p", rendererDisplayName.c_str(), (void*)this);

      _appSceneIndices = WolfiHydraEngine_Impl::_AppSceneIndices::New(TfToken(renderInstanceId));

      sceneIndex = HdSceneIndexPluginRegistry::GetInstance().AppendSceneIndicesForRenderer(
          rendererDisplayName, sceneIndex, renderInstanceId);
    }

    if (_IsEnabledTerminalCachingSceneIndex()) {
      sceneIndex = _cachingSceneIndex = HdCachingSceneIndex::New(sceneIndex);
    }
    _terminalSceneIndex = sceneIndex;
  }

  _renderer = plugin->CreateRenderer(_terminalSceneIndex, rendererCreateArgs);

  if (!_renderer) {
    return false;
  }

  if (!_renderer->GetLegacyRenderControl()) {
    TF_CODING_ERROR("Renderer plugin %s did not provide a legacy render control interface.",
                    plugin->GetPluginId().GetText());
    _DestroyHydraObjects();
    return false;
  }

  TRACE_SCOPE("UsdImaging scene indices");

  // Setup Usd imaging scene indices.

  _CreateUsdImagingSceneIndices(sceneIndexCreateArgs);
  _SetRootOverrides(rootOverrides, _rootOverridesSceneIndex);

  _mergingSceneIndex->InsertInputScenes({{_displayStyleSceneIndex, SdfPath::AbsoluteRootPath()}});
  if (_viewportGuideVisible && _viewportGuideSceneIndex) {
    _mergingSceneIndex->InsertInputScenes({{_viewportGuideSceneIndex, kViewportGuideRootPath}});
    _viewportGuideInserted = true;
  }
  if (_transformGizmoVisible && _transformGizmoSceneIndex) {
    _mergingSceneIndex->InsertInputScenes({{_transformGizmoSceneIndex, kTransformGizmoRootPath}});
    _transformGizmoInserted = true;
  }
  if (_cameraLightVisible && _cameraLightSceneIndex) {
    _mergingSceneIndex->InsertInputScenes({{_cameraLightSceneIndex, kCameraLightPath}});
    _cameraLightInserted = true;
  }

  {
    TRACE_SCOPE("Task controller scene index");

    // Setup task controller scene index.

    bool requiresStormTasks = false;
    if (HdLegacyRenderControlInterface* const renderControl = _renderer->GetLegacyRenderControl()) {
      requiresStormTasks = renderControl->RequiresStormTasks();
    }

    const SdfPath taskControllerPath = _ComputeControllerPath(TfToken(plugin->GetDisplayName()));
    HdxTaskControllerSceneIndex::Parameters params{
        taskControllerPath,
        [renderer = _renderer.Get()](const TfToken& name) {
          HdLegacyRenderControlInterface* const renderControl = renderer->GetLegacyRenderControl();
          if (!renderControl) {
            return HdAovDescriptor();
          }
          return renderControl->GetDefaultAovDescriptor(name);
        },
        requiresStormTasks,
        _gpuEnabled};

    _taskControllerSceneIndex = HdxTaskControllerSceneIndex::New(params);
    _taskControllerSceneIndex->SetSelectionColor(_selectionColor);
    _mergingSceneIndex->InsertInputScenes({{_taskControllerSceneIndex, taskControllerPath}});
  }

  return true;
}

SdfPath WolfiHydraEngine::_ComputeControllerPath(const TfToken& pluginId)
{
  const std::string pluginIdStr = TfMakeValidIdentifier(pluginId.GetText());
  const TfToken rendererName(TfStringPrintf("_UsdImaging_%s_%p", pluginIdStr.c_str(), this));

  return SdfPath::AbsoluteRootPath().AppendChild(rendererName);
}

HdSceneIndexBaseRefPtr WolfiHydraEngine::_AppendOverridesSceneIndices(HdSceneIndexBaseRefPtr const& inputScene)
{
  HdSceneIndexBaseRefPtr sceneIndex = inputScene;

  const HdContainerDataSourceHandle prefixPathPruningInputArgs = HdRetainedContainerDataSource::New(
      HdsiPrefixPathPruningSceneIndexTokens->excludePathPrefixes,
      HdRetainedTypedSampledDataSource<SdfPathVector>::New(_excludedPrimPaths));

  sceneIndex = HdsiPrefixPathPruningSceneIndex::New(sceneIndex, prefixPathPruningInputArgs);

  static HdContainerDataSourceHandle const lightPruningInputArgs = HdRetainedContainerDataSource::New(
      HdsiPrimTypeAndPathPruningSceneIndexTokens->primTypes,
      HdRetainedTypedSampledDataSource<TfTokenVector>::New(HdLightPrimTypeTokens()));

  sceneIndex = _lightPruningSceneIndex = HdsiPrimTypeAndPathPruningSceneIndex::New(sceneIndex, lightPruningInputArgs);
  // _lightPruningSceneIndex comes with empty predicate which corresponds to
  // enableSceneLights = true.
  _lightPruningSceneIndexEnableSceneLights = true;

  sceneIndex = _rootOverridesSceneIndex = UsdImagingRootOverridesSceneIndex::New(sceneIndex);

  return sceneIndex;
}

void WolfiHydraEngine::_CreateUsdImagingSceneIndices(HdContainerDataSourceHandle const& sceneIndexCreateArgs)
{
  _usdImagingSceneIndex = UsdImagingSceneIndex::New(
      sceneIndexCreateArgs, std::bind(&WolfiHydraEngine::_AppendOverridesSceneIndices, this, std::placeholders::_1));
  _displayStyleSceneIndex = HdsiLegacyDisplayStyleOverrideSceneIndex::New(_usdImagingSceneIndex);
}

//----------------------------------------------------------------------------
// AOVs and Renderer Settings
//----------------------------------------------------------------------------

TfTokenVector WolfiHydraEngine::GetRendererAovs() const
{
  static const TfToken candidateAovs[] = {HdAovTokens->primId,
                                          HdAovTokens->depth,
                                          HdAovTokens->normal,
                                          HdAovTokens->Neye,
                                          HdAovTokensMakePrimvar(TfToken("st"))};

  if (_renderer) {
    HdLegacyRenderControlInterface* const renderControl = _renderer->GetLegacyRenderControl();
    if (!renderControl) {
      return {};
    }
    TfTokenVector aovs = {HdAovTokens->color};
    for (auto const& aov : candidateAovs) {
      const HdFormat format = renderControl->GetDefaultAovDescriptor(aov).format;
      if (format != HdFormatInvalid) {
        aovs.push_back(aov);
      }
    }
    return aovs;
  }
  return {};
}

bool WolfiHydraEngine::SetRendererAov(TfToken const& id)
{
  if (ARCH_UNLIKELY(!_HasRenderer())) {
    return false;
  }

  TF_PY_ALLOW_THREADS_IN_SCOPE();

  if (_taskControllerSceneIndex) {
    _taskControllerSceneIndex->SetRenderOutputs({id});
  }
  else {
    TF_CODING_ERROR("No task controller scene index.");
  }
  return true;
}

bool WolfiHydraEngine::SetRendererAovs(TfTokenVector const& ids)
{
  if (ARCH_UNLIKELY(!_HasRenderer())) {
    return false;
  }

  TF_PY_ALLOW_THREADS_IN_SCOPE();

  if (_taskControllerSceneIndex) {
    _taskControllerSceneIndex->SetRenderOutputs(ids);
  }
  else {
    TF_CODING_ERROR("No task controller scene index.");
  }
  return true;
}

HgiTextureHandle WolfiHydraEngine::GetAovTexture(TfToken const& name) const
{
  if (_renderer) {
    if (HdLegacyRenderControlInterface* const renderControl = _renderer->GetLegacyRenderControl()) {
      VtValue aov;
      if (renderControl->GetTaskContextData(name, &aov)) {
        if (aov.IsHolding<HgiTextureHandle>()) {
          return aov.Get<HgiTextureHandle>();
        }
      }
    }
  }
  return {};
}

HdRenderBuffer* WolfiHydraEngine::GetAovRenderBuffer(TfToken const& name) const
{
  if (_renderer) {
    if (!_taskControllerSceneIndex) {
      TF_CODING_ERROR("No task controller scene index.");
      return nullptr;
    }

    if (HdLegacyRenderControlInterface* const renderControl = _renderer->GetLegacyRenderControl()) {
      const SdfPath path = _taskControllerSceneIndex->GetRenderBufferPath(name);
      return renderControl->GetRenderBuffer(path);
    }
    return nullptr;
  }

  return nullptr;
}

WolfiHydraRendererSettingsList WolfiHydraEngine::GetRendererSettingsList() const
{
  HdRenderSettingDescriptorList descriptors;

  if (_renderer) {
    if (HdLegacyRenderControlInterface* const renderControl = _renderer->GetLegacyRenderControl()) {
      descriptors = renderControl->GetRenderSettingDescriptors();
    }
  }

  WolfiHydraRendererSettingsList ret;

  for (auto const& desc : descriptors) {
    WolfiHydraRendererSetting r;
    r.key = desc.key;
    r.name = desc.name;
    r.defValue = desc.defaultValue;

    // Use the type of the default value to tell us what kind of
    // widget to create...
    if (r.defValue.IsHolding<bool>()) {
      r.type = WolfiHydraRendererSetting::TYPE_FLAG;
    }
    else if (r.defValue.IsHolding<int>() || r.defValue.IsHolding<unsigned int>()) {
      r.type = WolfiHydraRendererSetting::TYPE_INT;
    }
    else if (r.defValue.IsHolding<float>()) {
      r.type = WolfiHydraRendererSetting::TYPE_FLOAT;
    }
    else if (r.defValue.IsHolding<std::string>()) {
      r.type = WolfiHydraRendererSetting::TYPE_STRING;
    }
    else {
      TF_WARN(
          "Setting '%s' with type '%s' doesn't have a UI"
          " implementation...",
          r.name.c_str(),
          r.defValue.GetTypeName().c_str());
      continue;
    }
    ret.push_back(r);
  }

  return ret;
}

VtValue WolfiHydraEngine::GetRendererSetting(TfToken const& id) const
{
  if (_renderer) {
    if (HdLegacyRenderControlInterface* const renderControl = _renderer->GetLegacyRenderControl()) {
      return renderControl->GetRenderSetting(id);
    }
  }

  return {};
}

void WolfiHydraEngine::SetRendererSetting(TfToken const& id, VtValue const& value)
{
  if (_renderer) {
    TF_PY_ALLOW_THREADS_IN_SCOPE();
    if (HdLegacyRenderControlInterface* const renderControl = _renderer->GetLegacyRenderControl()) {
      renderControl->SetRenderSetting(id, value);
    }
  }
}

SdfPath WolfiHydraEngine::GetActiveRenderPassPrimPath() const
{
  HdSceneIndexBaseRefPtr const terminalSceneIndex = _GetTerminalSceneIndex();
  if (ARCH_UNLIKELY(!terminalSceneIndex)) {
    return SdfPath::EmptyPath();
  }

  SdfPath activeRenderPassPath;
  if (HdUtils::HasActiveRenderPassPrim(terminalSceneIndex, &activeRenderPassPath)) {
    return activeRenderPassPath;
  }

  return SdfPath::EmptyPath();
}

SdfPath WolfiHydraEngine::GetActiveRenderSettingsPrimPath() const
{
  HdSceneIndexBaseRefPtr const terminalSceneIndex = _GetTerminalSceneIndex();
  if (ARCH_UNLIKELY(!terminalSceneIndex)) {
    return SdfPath::EmptyPath();
  }

  SdfPath activeRenderSettingsPath;
  if (HdUtils::HasActiveRenderSettingsPrim(terminalSceneIndex, &activeRenderSettingsPath)) {
    return activeRenderSettingsPath;
  }

  return SdfPath::EmptyPath();
}

/* static */
SdfPathVector WolfiHydraEngine::GetAvailableRenderSettingsPrimPaths(UsdPrim const& root)
{
  // UsdRender OM uses the convention that all render settings prims must
  // live under /Render.
  static const SdfPath renderRoot("/Render");

  const auto stage = root.GetStage();

  SdfPathVector paths;
  if (UsdPrim render = stage->GetPrimAtPath(renderRoot)) {
    for (const UsdPrim child : render.GetChildren()) {
      if (child.IsA<UsdRenderSettings>()) {
        paths.push_back(child.GetPrimPath());
      }
    }
  }
  return paths;
}

void WolfiHydraEngine::SetActiveRenderPassPrimPath(SdfPath const& path)
{
  if (ARCH_UNLIKELY(!_appSceneIndices)) {
    return;
  }

  TF_PY_ALLOW_THREADS_IN_SCOPE();

  auto& sgsi = _appSceneIndices->sceneGlobalsSceneIndex;
  if (ARCH_UNLIKELY(!sgsi)) {
    return;
  }

  sgsi->SetActiveRenderPassPrimPath(path);
}

void WolfiHydraEngine::SetActiveRenderSettingsPrimPath(SdfPath const& path)
{
  if (ARCH_UNLIKELY(!_appSceneIndices)) {
    return;
  }

  TF_PY_ALLOW_THREADS_IN_SCOPE();

  auto& sgsi = _appSceneIndices->sceneGlobalsSceneIndex;
  if (ARCH_UNLIKELY(!sgsi)) {
    return;
  }

  sgsi->SetActiveRenderSettingsPrimPath(path);
}

void WolfiHydraEngine::_SetSceneGlobalsCurrentFrame(UsdTimeCode const& time)
{
  if (ARCH_UNLIKELY(!_appSceneIndices)) {
    return;
  }
  auto& sgsi = _appSceneIndices->sceneGlobalsSceneIndex;
  if (ARCH_UNLIKELY(!sgsi)) {
    return;
  }

  sgsi->SetCurrentFrame(time.GetValue());
}

void WolfiHydraEngine::SetEnablePresentation(bool enabled)
{
  if (ARCH_UNLIKELY(!_HasRenderer())) {
    return;
  }

  TF_PY_ALLOW_THREADS_IN_SCOPE();

  if (_taskControllerSceneIndex) {
    _taskControllerSceneIndex->SetEnablePresentation(enabled);
  }
  else {
    TF_CODING_ERROR("No task controller scene index.");
  }
}

void WolfiHydraEngine::SetPresentationOutput(TfToken const& api, VtValue const& framebuffer)
{
  if (ARCH_UNLIKELY(!_HasRenderer())) {
    return;
  }

  TF_PY_ALLOW_THREADS_IN_SCOPE();

  _userFramebuffer = framebuffer;
  if (_taskControllerSceneIndex) {
    _taskControllerSceneIndex->SetPresentationOutput(api, framebuffer);
  }
  else {
    TF_CODING_ERROR("No task controller scene index.");
  }
}

// ---------------------------------------------------------------------
// Command API
// ---------------------------------------------------------------------

HdCommandDescriptors WolfiHydraEngine::GetRendererCommandDescriptors() const
{
  if (_renderer) {
    if (HdLegacyRenderControlInterface* const renderControl = _renderer->GetLegacyRenderControl()) {
      return renderControl->GetCommandDescriptors();
    }
    return {};
  }

  return {};
}

bool WolfiHydraEngine::InvokeRendererCommand(const TfToken& command, const HdCommandArgs& args) const
{
  if (_renderer) {
    if (HdLegacyRenderControlInterface* const renderControl = _renderer->GetLegacyRenderControl()) {
      return renderControl->InvokeCommand(command, args);
    }
    return false;
  }

  return false;
}

// ---------------------------------------------------------------------
// Control of background rendering threads.
// ---------------------------------------------------------------------
bool WolfiHydraEngine::IsPauseRendererSupported() const
{
  if (_renderer) {
    if (HdLegacyRenderControlInterface* const renderControl = _renderer->GetLegacyRenderControl()) {
      return renderControl->IsPauseSupported();
    }
    return false;
  }

  return false;
}

bool WolfiHydraEngine::PauseRenderer()
{
  if (_renderer) {
    if (HdLegacyRenderControlInterface* const renderControl = _renderer->GetLegacyRenderControl()) {
      return renderControl->Pause();
    }
    return false;
  }

  return false;
}

bool WolfiHydraEngine::ResumeRenderer()
{
  if (_renderer) {
    if (HdLegacyRenderControlInterface* const renderControl = _renderer->GetLegacyRenderControl()) {
      return renderControl->Resume();
    }
    return false;
  }

  return false;
}

bool WolfiHydraEngine::IsStopRendererSupported() const
{
  if (_renderer) {
    if (HdLegacyRenderControlInterface* const renderControl = _renderer->GetLegacyRenderControl()) {
      return renderControl->IsStopSupported();
    }
    return false;
  }

  return false;
}

bool WolfiHydraEngine::StopRenderer()
{
  if (_renderer) {
    if (HdLegacyRenderControlInterface* const renderControl = _renderer->GetLegacyRenderControl()) {
      return renderControl->Stop();
    }
    TF_WARN("Stop renderer not supported by HdRenderer");
    return false;
  }

  return false;
}

bool WolfiHydraEngine::RestartRenderer()
{
  if (_renderer) {
    if (HdLegacyRenderControlInterface* const renderControl = _renderer->GetLegacyRenderControl()) {
      return renderControl->Restart();
    }
    return false;
  }

  return false;
}

//----------------------------------------------------------------------------
// Color Correction
//----------------------------------------------------------------------------
void WolfiHydraEngine::SetColorCorrectionSettings(TfToken const& colorCorrectionMode,
                                                  TfToken const& ocioDisplay,
                                                  TfToken const& ocioView,
                                                  TfToken const& ocioColorSpace,
                                                  TfToken const& ocioLook)
{
  if (ARCH_UNLIKELY(!_HasRenderer()) || !IsColorCorrectionCapable()) {
    return;
  }

  TF_PY_ALLOW_THREADS_IN_SCOPE();

  HdxColorCorrectionTaskParams hdParams;
  hdParams.colorCorrectionMode = colorCorrectionMode;
  hdParams.displayOCIO = ocioDisplay.GetString();
  hdParams.viewOCIO = ocioView.GetString();
  hdParams.colorspaceOCIO = ocioColorSpace.GetString();
  hdParams.looksOCIO = ocioLook.GetString();

  if (_taskControllerSceneIndex) {
    _taskControllerSceneIndex->SetColorCorrectionParams(hdParams);
  }
  else {
    TF_CODING_ERROR("No task controller scene index.");
  }
}

bool WolfiHydraEngine::IsColorCorrectionCapable()
{
  return true;
}

//----------------------------------------------------------------------------
// Resource Information
//----------------------------------------------------------------------------

VtDictionary WolfiHydraEngine::GetRenderStats() const
{
  if (_renderer) {
    if (HdLegacyRenderControlInterface* const renderControl = _renderer->GetLegacyRenderControl()) {
      return renderControl->GetRenderStats();
    }
  }

  return {};
}

Hgi* WolfiHydraEngine::GetHgi()
{
  if (ARCH_UNLIKELY(!_HasRenderer())) {
    return nullptr;
  }

  if (_hgiDriver.name == HgiTokens->renderDriver && _hgiDriver.driver.IsHolding<Hgi*>()) {
    return _hgiDriver.driver.GetWithDefault<Hgi*>(nullptr);
  }
  return _hgi.get();
}

//----------------------------------------------------------------------------
// Private/Protected
//----------------------------------------------------------------------------

void WolfiHydraEngine::_Execute(const WolfiHydraRenderParams& params, const SdfPathVector& taskPaths)
{
  {
    // Release the GIL before calling into hydra, in case any hydra plugins
    // call into python.
    TF_PY_ALLOW_THREADS_IN_SCOPE();
    if (_renderer) {
      if (HdLegacyRenderControlInterface* const renderControl = _renderer->GetLegacyRenderControl()) {
        renderControl->Execute(taskPaths);
      }
    }
  }
}

bool WolfiHydraEngine::_CanPrepare(const UsdPrim& root)
{
  HD_TRACE_FUNCTION();

  if (!TF_VERIFY(root, "Attempting to draw an invalid/null prim\n"))
    return false;

  if (!root.GetPath().HasPrefix(_rootPath)) {
    TF_CODING_ERROR(
        "Attempting to draw path <%s>, but engine is rooted"
        "at <%s>\n",
        root.GetPath().GetText(),
        _rootPath.GetText());
    return false;
  }

  return true;
}

static int _GetRefineLevel(float c)
{
  // TODO: Change complexity to refineLevel when we refactor UsdImaging.
  //
  // Convert complexity float to refine level int.
  int refineLevel = 0;

  // to avoid floating point inaccuracy (e.g. 1.3 > 1.3f)
  c = std::min(c + 0.01f, 2.0f);

  if (1.0f <= c && c < 1.1f) {
    refineLevel = 0;
  }
  else if (1.1f <= c && c < 1.2f) {
    refineLevel = 1;
  }
  else if (1.2f <= c && c < 1.3f) {
    refineLevel = 2;
  }
  else if (1.3f <= c && c < 1.4f) {
    refineLevel = 3;
  }
  else if (1.4f <= c && c < 1.5f) {
    refineLevel = 4;
  }
  else if (1.5f <= c && c < 1.6f) {
    refineLevel = 5;
  }
  else if (1.6f <= c && c < 1.7f) {
    refineLevel = 6;
  }
  else if (1.7f <= c && c < 1.8f) {
    refineLevel = 7;
  }
  else if (1.8f <= c && c <= 2.0f) {
    refineLevel = 8;
  }
  else {
    TF_CODING_ERROR("Invalid complexity %f, expected range is [1.0,2.0]\n", c);
  }
  return refineLevel;
}

void WolfiHydraEngine::_PreSetTime(const WolfiHydraRenderParams& params)
{
  HD_TRACE_FUNCTION();

  const int refineLevel = _GetRefineLevel(params.complexity);

  // The UsdImagingStageSceneIndex has no complexity opinion.
  // We force the value here upon all prims.
  _displayStyleSceneIndex->SetRefineLevelFallback(refineLevel);

  _ScopedHydraNoticeBatch noticeBatch(_usdImagingSceneIndex->GetPostInstancingNoticeBatchingSceneIndex());

  _usdImagingSceneIndex->ApplyPendingUpdates();
}

void WolfiHydraEngine::_PostSetTime(const WolfiHydraRenderParams& params)
{
  HD_TRACE_FUNCTION();
}

/* static */
bool WolfiHydraEngine::_UpdateHydraCollection(HdRprimCollection* collection,
                                              SdfPathVector const& roots,
                                              WolfiHydraRenderParams const& params)
{
  if (collection == nullptr) {
    TF_CODING_ERROR("Null passed to _UpdateHydraCollection");
    return false;
  }

  // choose repr
  HdReprSelector reprSelector = HdReprSelector(HdReprTokens->smoothHull);
  const bool refined = params.complexity > 1.0;

  if (params.drawMode == WolfiHydraDrawMode::DRAW_POINTS) {
    reprSelector = HdReprSelector(HdReprTokens->points);
  }
  else if (params.drawMode == WolfiHydraDrawMode::DRAW_GEOM_FLAT ||
           params.drawMode == WolfiHydraDrawMode::DRAW_SHADED_FLAT)
  {
    // Flat shading
    reprSelector = HdReprSelector(HdReprTokens->hull);
  }
  else if (params.drawMode == WolfiHydraDrawMode::DRAW_WIREFRAME_ON_SURFACE) {
    // Wireframe on surface
    reprSelector = HdReprSelector(refined ? HdReprTokens->refinedWireOnSurf : HdReprTokens->wireOnSurf);
  }
  else if (params.drawMode == WolfiHydraDrawMode::DRAW_WIREFRAME) {
    // Wireframe
    reprSelector = HdReprSelector(refined ? HdReprTokens->refinedWire : HdReprTokens->wire);
  }
  else {
    // Smooth shading
    reprSelector = HdReprSelector(refined ? HdReprTokens->refined : HdReprTokens->smoothHull);
  }

  // By default our main collection will be called geometry
  const TfToken colName = HdTokens->geometry;

  // Check if the collection needs to be updated (so we can avoid the sort).
  SdfPathVector const& oldRoots = collection->GetRootPaths();

  // inexpensive comparison first
  bool match = collection->GetName() == colName && oldRoots.size() == roots.size() &&
               collection->GetReprSelector() == reprSelector;

  // Only take the time to compare root paths if everything else matches.
  if (match) {
    // Note that oldRoots is guaranteed to be sorted.
    for (size_t i = 0; i < roots.size(); i++) {
      // Avoid binary search when both vectors are sorted.
      if (oldRoots[i] == roots[i])
        continue;
      // Binary search to find the current root.
      if (!std::binary_search(oldRoots.begin(), oldRoots.end(), roots[i])) {
        match = false;
        break;
      }
    }

    // if everything matches, do nothing.
    if (match)
      return false;
  }

  // Recreate the collection.
  *collection = HdRprimCollection(colName, reprSelector);
  collection->SetRootPaths(roots);

  return true;
}

/* static */
HdxRenderTaskParams WolfiHydraEngine::_MakeHydraWolfiHydraRenderParams(WolfiHydraRenderParams const& renderParams)
{
  // Note this table is dangerous and making changes to the order of the
  // enums in WolfiHydraCullStyle, will affect this with no compiler help.
  static const HdCullStyle USD_2_HD_CULL_STYLE[] = {
      HdCullStyleDontCare,               // Cull No Opinion (unused)
      HdCullStyleNothing,                // CULL_STYLE_NOTHING,
      HdCullStyleBack,                   // CULL_STYLE_BACK,
      HdCullStyleFront,                  // CULL_STYLE_FRONT,
      HdCullStyleBackUnlessDoubleSided,  // CULL_STYLE_BACK_UNLESS_DOUBLE_SIDED
  };
  static_assert(
      ((sizeof(USD_2_HD_CULL_STYLE) / sizeof(USD_2_HD_CULL_STYLE[0])) == (size_t)WolfiHydraCullStyle::CULL_STYLE_COUNT),
      "enum size mismatch");

  HdxRenderTaskParams params;

  params.overrideColor = renderParams.overrideColor;
  params.wireframeColor = renderParams.wireframeColor;

  if (renderParams.drawMode == WolfiHydraDrawMode::DRAW_GEOM_ONLY ||
      renderParams.drawMode == WolfiHydraDrawMode::DRAW_POINTS)
  {
    params.enableLighting = false;
  }
  else {
    params.enableLighting = renderParams.enableLighting;
  }

  params.depthBiasUseDefault = true;
  params.depthFunc = HdCmpFuncLess;
  params.cullStyle = USD_2_HD_CULL_STYLE[(size_t)renderParams.cullStyle];

  if (renderParams.alphaThreshold < 0.0) {
    // If no alpha threshold is set, use default of 0.1.
    params.alphaThreshold = 0.1f;
  }
  else {
    params.alphaThreshold = renderParams.alphaThreshold;
  }

  params.enableSceneLights = renderParams.enableSceneLights;

  // We don't provide the following because task controller ignores them:
  // - params.camera
  // - params.viewport

  return params;
}

// static
void WolfiHydraEngine::_ComputeRenderTags(WolfiHydraRenderParams const& params, TfTokenVector* renderTags)
{
  // Calculate the rendertags needed based on the parameters passed by
  // the application
  renderTags->clear();
  renderTags->reserve(4);
  renderTags->push_back(HdRenderTagTokens->geometry);
  if (params.showGuides) {
    renderTags->push_back(HdRenderTagTokens->guide);
  }
  if (params.showProxy) {
    renderTags->push_back(HdRenderTagTokens->proxy);
  }
  if (params.showRender) {
    renderTags->push_back(HdRenderTagTokens->render);
  }
}

/* static */
TfToken WolfiHydraEngine::_GetDefaultRendererPluginId()
{
  static const std::string defaultRendererDisplayName = TfGetenv("HD_DEFAULT_RENDERER", "");

  if (defaultRendererDisplayName.empty()) {
    return TfToken();
  }

  HfPluginDescVector pluginDescs;
  HdRendererPluginRegistry::GetInstance().GetPluginDescs(&pluginDescs);

  // Look for the one with the matching display name
  for (size_t i = 0; i < pluginDescs.size(); ++i) {
    if (pluginDescs[i].displayName == defaultRendererDisplayName || pluginDescs[i].id == defaultRendererDisplayName) {
      return pluginDescs[i].id;
    }
  }

  TF_WARN("Failed to find default renderer with display name '%s'.", defaultRendererDisplayName.c_str());

  return TfToken();
}

UsdImagingDelegate* WolfiHydraEngine::_GetSceneDelegate() const
{
  // XXX(USD-7118): this API needs to be removed for full
  // scene index support.
  TF_CODING_ERROR("_GetSceneDelegate API is unsupported");
  return nullptr;
}

HdSceneIndexBaseRefPtr WolfiHydraEngine::_GetTerminalSceneIndex() const
{
  return _terminalSceneIndex;
}

bool WolfiHydraEngine::_HasRenderer() const
{
  return bool(_renderer);
}

bool WolfiHydraEngine::PollForAsynchronousUpdates() const
{
  class _Observer : public HdSceneIndexObserver {
   public:
    void PrimsAdded(const HdSceneIndexBase& sender, const AddedPrimEntries& entries) override
    {

      _changed = true;
    }

    void PrimsRemoved(const HdSceneIndexBase& sender, const RemovedPrimEntries& entries) override
    {
      _changed = true;
    }

    void PrimsDirtied(const HdSceneIndexBase& sender, const DirtiedPrimEntries& entries) override
    {
      _changed = true;
    }

    void PrimsRenamed(const HdSceneIndexBase& sender, const RenamedPrimEntries& entries) override
    {
      _changed = true;
    }

    bool IsChanged()
    {
      return _changed;
    }

   private:
    bool _changed = false;
  };

  if (_allowAsynchronousSceneProcessing) {
    if (HdSceneIndexBaseRefPtr si = _GetTerminalSceneIndex()) {
      _Observer ob;
      si->AddObserver(HdSceneIndexObserverPtr(&ob));
      si->SystemMessage(HdSystemMessageTokens->asyncPoll, nullptr);
      si->RemoveObserver(HdSceneIndexObserverPtr(&ob));
      return ob.IsChanged();
    }
  }

  return false;
}

}  // namespace wolfi::hydra
