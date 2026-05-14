#pragma once

#include "render/hydra/api.h"

#include "pxr/base/gf/bbox3d.h"
#include "pxr/base/gf/vec4d.h"
#include "pxr/base/gf/vec4f.h"
#include "pxr/base/tf/token.h"
#include "pxr/pxr.h"
#include "pxr/usd/usd/timeCode.h"

#include <vector>

PXR_NAMESPACE_USING_DIRECTIVE

namespace wolfi::hydra {

/// Draw mode for geometry representation.
enum class WolfiHydraDrawMode {
  DRAW_POINTS = 0,
  DRAW_WIREFRAME,
  DRAW_WIREFRAME_ON_SURFACE,
  DRAW_SHADED_FLAT,
  DRAW_SHADED_SMOOTH,
  DRAW_GEOM_ONLY,
  DRAW_GEOM_FLAT,
};

/// Face culling policy.
///
/// \note The integer values and count must stay in sync with the
/// USD_2_HD_CULL_STYLE table in HydraEngine.cpp.
enum class WolfiHydraCullStyle {
  CULL_STYLE_NO_OPINION = 0,
  CULL_STYLE_NOTHING,
  CULL_STYLE_BACK,
  CULL_STYLE_FRONT,
  CULL_STYLE_BACK_UNLESS_DOUBLE_SIDED,
  CULL_STYLE_COUNT,
};

/// \class WolfiHydraRenderParams
///
/// Collection of parameters passed to WolfiHydraEngine::Render() /
/// PrepareBatch() / RenderBatch() to control scene rendering.
///
struct WolfiHydraRenderParams {
  // -----------------------------------------------------------------------
  // Time

  UsdTimeCode frame = UsdTimeCode::Default();

  // -----------------------------------------------------------------------
  // Geometry detail

  /// Subdivision complexity in [1.0, 2.0]. 1.0 = no refinement.
  float complexity = 1.0f;

  // -----------------------------------------------------------------------
  // Draw mode / purpose visibility

  WolfiHydraDrawMode drawMode = WolfiHydraDrawMode::DRAW_SHADED_SMOOTH;

  bool showGuides = false;
  bool showProxy = true;
  bool showRender = false;

  // -----------------------------------------------------------------------
  // Shading

  /// Solid color override for all geometry.  Alpha 0 = disabled.
  GfVec4f overrideColor = {0.0f, 0.0f, 0.0f, 0.0f};
  GfVec4f wireframeColor = {0.0f, 0.0f, 0.0f, 0.0f};
  bool enableLighting = true;
  /// Cutout alpha threshold. Negative value = use renderer default (0.1).
  float alphaThreshold = -1.0f;

  // -----------------------------------------------------------------------
  // Background / clear

  GfVec4f clearColor = {0.0f, 0.0f, 0.0f, 1.0f};

  // -----------------------------------------------------------------------
  // Culling

  WolfiHydraCullStyle cullStyle = WolfiHydraCullStyle::CULL_STYLE_BACK_UNLESS_DOUBLE_SIDED;

  // -----------------------------------------------------------------------
  // Selection

  bool highlight = false;

  // -----------------------------------------------------------------------
  // Scene content

  bool enableSceneMaterials = true;
  bool enableSceneLights = true;

  // -----------------------------------------------------------------------
  // Camera

  /// Additional user clip planes in camera space.
  std::vector<GfVec4d> clipPlanes;

  // -----------------------------------------------------------------------
  // Bounding box overlay

  std::vector<GfBBox3d> bboxes;
  GfVec4f bboxLineColor = {1.0f, 0.0f, 0.0f, 1.0f};
  float bboxLineDashSize = 3.0f;

  // -----------------------------------------------------------------------
  // Color correction

  /// One of the HdxColorCorrectionTokens: disabled, sRGB, openColorIO.
  TfToken colorCorrectionMode;
  TfToken ocioDisplay;
  TfToken ocioView;
  TfToken ocioColorSpace;
  TfToken ocioLook;
};

}  // namespace wolfi::hydra
