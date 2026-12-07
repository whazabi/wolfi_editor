// Composites the Hydra color AOV into the viewport and overlays two analytic layers on it:
//  - an infinite, anti-aliased ground grid on the y = 0 plane, occluded by scene geometry;
//  - the transform gizmo (move / rotate / scale), drawn on top of everything, with the parts hidden
//    behind scene geometry dimmed.
// Both layers are evaluated per pixel from the camera ray, so they need no geometry, no extra draw calls
// and no CPU-side projection. Occlusion uses Hydra's depth AOV.
//
// Rays are built from the camera frame directly rather than by unprojecting through an inverse
// view-projection matrix: with a tiny near plane that matrix is badly conditioned in float32, which
// destroys the precision of both the hit point and its depth. The gizmo works in camera-relative
// coordinates (the CPU sends its pivot relative to the eye) so large world coordinates keep precision.

struct ViewportPush
{
  float4 eye;         // xyz: camera position (world), w: near plane distance
  float4 forward;     // xyz: unit view direction, w: far plane distance
  float4 right;       // xyz: camera right scaled by the projection (1 / P[0][0]), w: orthographic (> 0.5)
  float4 up;          // xyz: camera up scaled by the projection (1 / P[1][1]), w: base grid spacing
  float4 misc;        // x: grid opacity, y: grid enabled (> 0.5), z: depth valid (> 0.5), w: pixels per UI point
  float4 gizmo;       // xyz: pivot relative to the eye, w: axis length / ring radius (world units)
  float4 gizmoState;  // x: mode (0 none, 1 move, 2 rotate, 3 scale), y: highlighted axis (-1 none, 0..2 = X..Z)
};

[[vk::push_constant]] ConstantBuffer<ViewportPush> pushData;

[[vk::binding(0, 0)]] Sampler2D colorTexture;
[[vk::binding(1, 0)]] Sampler2D depthTexture;

struct VertexOutput
{
  float4 position : SV_Position;
  [[vk::location(0)]] float2 uv : TEXCOORD0;
};

// One triangle covering the whole viewport; the viewport rect clips it. The uv follows Hydra's bottom-up
// image layout (v = 1 at the top), so it maps directly onto camera NDC.
[shader("vertex")]
VertexOutput vertexMain(uint vertexIndex : SV_VertexID)
{
  float2 ndc = float2(vertexIndex == 1 ? 3.0 : -1.0, vertexIndex == 2 ? 3.0 : -1.0);
  VertexOutput output;
  output.position = float4(ndc, 0.0, 1.0);
  output.uv = float2(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5);
  return output;
}

struct FragmentInput
{
  [[vk::location(0)]] float2 uv : TEXCOORD0;
};

// ---------------------------------------------------------------------------------------------------------
// Ground grid
// ---------------------------------------------------------------------------------------------------------

// Colors are display (sRGB) values: Hydra's color correction has already run.
static const float3 kMinorColor = float3(0.32, 0.35, 0.40);
static const float3 kMajorColor = float3(0.46, 0.49, 0.55);
static const float3 kAxisXColor = float3(0.88, 0.20, 0.20);
static const float3 kAxisZColor = float3(0.22, 0.48, 0.92);
static const float kMinorAlpha = 0.55;
static const float kMajorAlpha = 0.85;
static const float kAxisAlpha = 1.0;

// Smallest on-screen size (in pixels) a grid cell may have before the next coarser level takes over.
static const float kMinPixelsPerCell = 6.0;
static const float kLineWidthPixels = 1.0;
static const float kAxisWidthPixels = 1.5;

// Scene depth used where the depth AOV holds nothing (background) or is unavailable.
static const float kNoSceneDepth = 1e30;

// Coverage of grid lines with spacing `cell` at plane coordinate `p`, given per-pixel footprint `deriv`.
float GridCoverage(float2 p, float2 deriv, float cell)
{
  float2 coord = p / cell;
  float2 footprint = max(deriv / cell, float2(1e-6)) * kLineWidthPixels;
  float2 distanceToLine = abs(frac(coord - 0.5) - 0.5) / footprint;
  float line = min(distanceToLine.x, distanceToLine.y);
  return 1.0 - min(line, 1.0);
}

float AxisCoverage(float distanceToAxis, float deriv)
{
  return 1.0 - min(abs(distanceToAxis) / max(deriv * kAxisWidthPixels, 1e-6), 1.0);
}

// Converts a [0, 1] window depth from Hydra into a linear distance along the view direction.
float LinearViewDepth(float depth, float nearPlane, float farPlane, bool orthographic)
{
  if (orthographic) {
    return nearPlane + depth * (farPlane - nearPlane);
  }
  // Written in terms of (1 - depth) so values close to 1 keep their precision.
  return nearPlane * farPlane / (nearPlane + (1.0 - depth) * (farPlane - nearPlane));
}

// Blends the grid at plane point `p` over `sceneColor`. `direction` is the (unnormalized) view ray.
float3 CompositeGrid(float3 sceneColor, float2 p, float2 deriv, float3 direction)
{
  // Pick the grid level so a cell spans at least kMinPixelsPerCell pixels, and cross-fade between
  // three consecutive power-of-ten levels so transitions are continuous.
  float baseSpacing = max(pushData.up.w, 1e-6);
  float footprint = max(length(deriv), 1e-12);
  float lod = max(0.0, log(footprint * kMinPixelsPerCell / baseSpacing) / log(10.0));
  float lodLevel = floor(lod);
  float lodFade = lod - lodLevel;
  float cell0 = baseSpacing * pow(10.0, lodLevel);

  float level0 = GridCoverage(p, deriv, cell0) * kMinorAlpha * (1.0 - lodFade);
  float level1 = GridCoverage(p, deriv, cell0 * 10.0) * lerp(kMajorAlpha, kMinorAlpha, lodFade);
  float level2 = GridCoverage(p, deriv, cell0 * 100.0) * kMajorAlpha * lodFade;

  float3 color = kMinorColor;
  float alpha = level0;
  color = lerp(color, lerp(kMajorColor, kMinorColor, lodFade), level1);
  alpha = max(alpha, level1);
  color = lerp(color, kMajorColor, level2);
  alpha = max(alpha, level2);

  // Axes lying in the ground plane: X runs along z = 0, Z along x = 0.
  float axisX = AxisCoverage(p.y, deriv.y) * kAxisAlpha;
  float axisZ = AxisCoverage(p.x, deriv.x) * kAxisAlpha;
  color = lerp(color, kAxisXColor, axisX);
  alpha = max(alpha, axisX);
  color = lerp(color, kAxisZColor, axisZ);
  alpha = max(alpha, axisZ);

  // Fade toward the horizon, where the plane is seen at grazing angles.
  float grazing = abs(normalize(direction).y);
  alpha *= smoothstep(0.0, 0.12, grazing);
  alpha *= clamp(pushData.misc.x, 0.0, 1.0);

  return lerp(sceneColor, color, alpha);
}

// ---------------------------------------------------------------------------------------------------------
// Transform gizmo
// ---------------------------------------------------------------------------------------------------------
// Every shape is measured as the 3D distance between the pixel's ray and the shape, converted to pixels
// with the world size of one pixel at that depth. Viewport.cpp mirrors this math in double precision to
// pick handles under the cursor (Viewport::_PickTransformAxis): keep the two in step, constants included.

static const int kGizmoMove = 1;
static const int kGizmoRotate = 2;
static const int kGizmoScale = 3;

static const float3 kGizmoAxisColors[3] = {
  float3(0.95, 0.20, 0.18),
  float3(0.20, 0.90, 0.32),
  float3(0.22, 0.48, 0.98),
};
static const float3 kGizmoHighlightColor = float3(1.00, 0.84, 0.25);
static const float3 kGizmoPivotColor = float3(1.0, 1.0, 1.0);

// Sizes in UI points (scaled by misc.w to physical pixels).
static const float kGizmoLineWidth = 3.0;
static const float kGizmoHighlightLineWidth = 4.5;
static const float kGizmoArrowHalfWidth = 5.0;
static const float kGizmoScaleBoxHalfSize = 5.0;
static const float kGizmoPivotRadius = 3.0;
// Fraction of an axis taken by the move arrowhead.
static const float kGizmoArrowLength = 0.18;
// Opacity of gizmo parts hidden behind scene geometry, and of the far half of the rotation rings.
static const float kGizmoOccludedAlpha = 0.55;
static const float kGizmoBackRingAlpha = 0.35;

struct GizmoRay
{
  float3 origin;     // camera-relative
  float3 direction;  // unit component along the view direction, so a ray parameter is a view depth
  float pixelSize;   // world size of one pixel per unit of depth (perspective) or absolute (orthographic)
  bool orthographic;
};

float WorldPerPixel(GizmoRay ray, float depth)
{
  return ray.orthographic ? ray.pixelSize : ray.pixelSize * max(depth, 1e-6);
}

// Ray parameter (clamped to the front of the camera) of the point on the ray closest to `point`.
float ClosestRayParameter(GizmoRay ray, float3 point)
{
  return max(dot(point - ray.origin, ray.direction) / dot(ray.direction, ray.direction), 0.0);
}

// Anti-aliased coverage of a shape whose edge lies `halfWidth` pixels from its center line.
float EdgeCoverage(float distancePixels, float halfWidth)
{
  return saturate(halfWidth + 0.5 - distancePixels);
}

// Opacity of a gizmo shape at a given depth: dimmed where scene geometry lies in front of it.
float GizmoVisibility(float depth, float sceneDepth)
{
  return depth > sceneDepth ? kGizmoOccludedAlpha : 1.0;
}

// Distance from the ray to the segment a..b. Returns x: pixel distance, y: depth, z: segment parameter [0, 1].
float3 RaySegmentDistance(GizmoRay ray, float3 a, float3 b)
{
  float3 d1 = ray.direction;
  float3 d2 = b - a;
  float3 r = ray.origin - a;
  float a11 = dot(d1, d1);
  float b12 = dot(d1, d2);
  float e = max(dot(d2, d2), 1e-20);
  float c = dot(d1, r);
  float f = dot(d2, r);
  float denom = a11 * e - b12 * b12;

  // Closest points of the infinite lines, then clamp onto the segment and the front of the ray.
  float s = denom > 1e-12 * a11 * e ? (b12 * f - c * e) / denom : 0.0;
  float u = saturate((f + s * b12) / e);
  s = max((u * b12 - c) / a11, 0.0);
  u = saturate((f + s * b12) / e);

  float distanceWorld = length(ray.origin + d1 * s - (a + d2 * u));
  return float3(distanceWorld / WorldPerPixel(ray, s), s, u);
}

// Move / scale axis: a line from the pivot, ending in an arrowhead (move) or a square handle (scale).
// Returns the shape's opacity at this pixel.
float AxisHandle(
    GizmoRay ray, float3 center, float3 axis, float size, int mode, float halfWidth, float scale, float sceneDepth)
{
  float3 tip = center + axis * size;
  float3 shaft = RaySegmentDistance(ray, center, tip);

  float shaftHalfWidth = halfWidth;
  if (mode == kGizmoMove) {
    // Widen the last part of the line into a screen-space arrowhead that tapers to a point at the tip.
    float head = saturate((shaft.z - (1.0 - kGizmoArrowLength)) / kGizmoArrowLength);
    if (shaft.z > 1.0 - kGizmoArrowLength) {
      shaftHalfWidth = max(halfWidth, kGizmoArrowHalfWidth * scale * (1.0 - head));
    }
  }
  float alpha = EdgeCoverage(shaft.x, shaftHalfWidth) * GizmoVisibility(shaft.y, sceneDepth);

  if (mode == kGizmoScale) {
    // Square handle facing the camera: Chebyshev distance in the camera's screen axes.
    float s = ClosestRayParameter(ray, tip);
    float3 delta = tip - (ray.origin + ray.direction * s);
    float2 screen = float2(dot(delta, normalize(pushData.right.xyz)), dot(delta, normalize(pushData.up.xyz)));
    float boxDistance = max(abs(screen.x), abs(screen.y)) / WorldPerPixel(ray, s);
    alpha = max(alpha, EdgeCoverage(boxDistance, kGizmoScaleBoxHalfSize * scale) * GizmoVisibility(s, sceneDepth));
  }
  return alpha;
}

// Opacity of the ring at this pixel for one candidate ray parameter `s`. The candidate is refined into a
// ray/ring point pair (nearest ring point to the ray point, then nearest ray point to that ring point),
// which is a true distance between the two curves: it never underestimates, and it is exact once `s` is
// near the closest approach.
float RingCandidateAlpha(
    GizmoRay ray, float3 center, float3 axis, float3 fallback, float radius, float halfWidth, float sceneDepth, float s)
{
  float3 radial = ray.origin + ray.direction * max(s, 0.0) - center;
  radial -= axis * dot(radial, axis);
  float radialLength = length(radial);
  radial = radialLength > 1e-12 * radius ? radial / radialLength : fallback;

  float3 ringPoint = center + radial * radius;
  float depth = ClosestRayParameter(ray, ringPoint);
  float distanceWorld = length(ray.origin + ray.direction * depth - ringPoint);
  float alpha = EdgeCoverage(distanceWorld / WorldPerPixel(ray, depth), halfWidth);

  // Dim the half of the ring behind the pivot so the front reads clearly.
  float behind = dot(radial, pushData.forward.xyz);
  alpha *= lerp(1.0, kGizmoBackRingAlpha, smoothstep(0.05, 0.25, behind));
  return alpha * GizmoVisibility(depth, sceneDepth);
}

// Rotation ring around `axis`. The closest ring point to a ray has no closed form, so a few candidate ray
// parameters are tried:
//  - where the ray crosses the ring plane: exact for rings seen face-on or at an angle;
//  - where the ray, projected into the plane, meets the circle (a quadratic): exact for edge-on rings,
//    whose plane contains the ray and which the plane crossing cannot handle;
//  - if that projected line misses the circle, its point closest to the center (the ring's silhouette end).
// The most opaque candidate wins, so where the front and back of an edge-on ring overlap the front shows.
float RotationRing(
    GizmoRay ray, float3 center, float3 axis, int axisIndex, float radius, float halfWidth, float sceneDepth)
{
  float3 fallback = axisIndex == 0 ? float3(0.0, 1.0, 0.0) : float3(1.0, 0.0, 0.0);
  float alpha = 0.0;

  float facing = dot(ray.direction, axis);
  if (abs(facing) > 1e-6 * length(ray.direction)) {
    float s = dot(center - ray.origin, axis) / facing;
    alpha = max(alpha, RingCandidateAlpha(ray, center, axis, fallback, radius, halfWidth, sceneDepth, s));
  }

  // In-plane parts of the ray, relative to the center: a + b * s.
  float3 a = ray.origin - center;
  a -= axis * dot(a, axis);
  float3 b = ray.direction - axis * facing;
  float bb = dot(b, b);
  if (bb > 1e-12 * dot(ray.direction, ray.direction)) {
    float ab = dot(a, b);
    float discriminant = ab * ab - bb * (dot(a, a) - radius * radius);
    if (discriminant >= 0.0) {
      float root = sqrt(discriminant);
      alpha = max(alpha, RingCandidateAlpha(ray, center, axis, fallback, radius, halfWidth, sceneDepth, (-ab - root) / bb));
      alpha = max(alpha, RingCandidateAlpha(ray, center, axis, fallback, radius, halfWidth, sceneDepth, (-ab + root) / bb));
    }
    else {
      alpha = max(alpha, RingCandidateAlpha(ray, center, axis, fallback, radius, halfWidth, sceneDepth, -ab / bb));
    }
  }
  return alpha;
}

float3 CompositeGizmo(float3 color, GizmoRay ray, float sceneDepth)
{
  int mode = int(pushData.gizmoState.x + 0.5);
  float size = pushData.gizmo.w;
  if (mode == 0 || !(size > 0.0)) {
    return color;
  }

  float scale = max(pushData.misc.w, 1.0);
  int highlighted = int(round(pushData.gizmoState.y));
  float3 center = pushData.gizmo.xyz;

  // Axes are blended one over another; the highlighted one goes last so it lies on top where they cross.
  for (int i = 0; i < 3; ++i) {
    int axisIndex = highlighted >= 0 ? (highlighted + 1 + i) % 3 : i;
    bool hot = axisIndex == highlighted;
    float3 axis = float3(axisIndex == 0 ? 1.0 : 0.0, axisIndex == 1 ? 1.0 : 0.0, axisIndex == 2 ? 1.0 : 0.0);
    float halfWidth = 0.5 * scale * (hot ? kGizmoHighlightLineWidth : kGizmoLineWidth);

    float alpha = mode == kGizmoRotate ?
                      RotationRing(ray, center, axis, axisIndex, size, halfWidth, sceneDepth) :
                      AxisHandle(ray, center, axis, size, mode, halfWidth, scale, sceneDepth);
    float3 axisColor = hot ? kGizmoHighlightColor : kGizmoAxisColors[axisIndex];
    color = lerp(color, axisColor, alpha);
  }

  float pivotDepth = ClosestRayParameter(ray, center);
  float pivotDistance = length(ray.origin + ray.direction * pivotDepth - center) / WorldPerPixel(ray, pivotDepth);
  float pivot = EdgeCoverage(pivotDistance, kGizmoPivotRadius * scale) * 0.85;
  return lerp(color, kGizmoPivotColor, pivot);
}

// ---------------------------------------------------------------------------------------------------------

[shader("fragment")]
float4 fragmentMain(FragmentInput input) : SV_Target
{
  float2 inUv = input.uv;
  float4 sceneColor = colorTexture.Sample(inUv);

  bool orthographic = pushData.right.w > 0.5;
  float nearPlane = pushData.eye.w;
  float farPlane = pushData.forward.w;

  // The uv matches Hydra's bottom-up image layout, so it maps directly onto NDC.
  float2 ndc = inUv * 2.0 - 1.0;
  float3 offset = pushData.right.xyz * ndc.x + pushData.up.xyz * ndc.y;
  float3 relativeOrigin = orthographic ? offset : float3(0.0);
  float3 origin = pushData.eye.xyz + relativeOrigin;
  float3 direction = orthographic ? pushData.forward.xyz : pushData.forward.xyz + offset;

  // `direction` has a unit component along `forward`, so t is also the linear view depth of the hit.
  bool parallel = abs(direction.y) < 1e-7;
  float t = parallel ? -1.0 : -origin.y / direction.y;
  float2 p = origin.xz + direction.xz * max(t, 0.0);

  // Derivatives must be evaluated in uniform control flow, before any masking.
  float2 deriv = fwidth(p);

  uint width;
  uint height;
  colorTexture.GetDimensions(width, height);

  float sceneDepth = kNoSceneDepth;
  if (pushData.misc.z > 0.5) {
    uint depthWidth;
    uint depthHeight;
    depthTexture.GetDimensions(depthWidth, depthHeight);
    int2 depthSize = int2(int(depthWidth), int(depthHeight));
    int2 texel = clamp(int2(inUv * float2(depthSize)), int2(0), depthSize - 1);
    float depth = depthTexture.Load(int3(texel, 0)).r;
    if (depth < 1.0) {
      sceneDepth = LinearViewDepth(depth, nearPlane, farPlane, orthographic);
    }
  }

  float3 color = sceneColor.rgb;
  if (pushData.misc.y > 0.5 && !parallel && t > 0.0 && t < sceneDepth) {
    color = CompositeGrid(color, p, deriv, direction);
  }

  GizmoRay ray;
  ray.origin = relativeOrigin;
  ray.direction = direction;
  // One pixel spans 2 / width NDC units horizontally (pixels are square).
  ray.pixelSize = length(pushData.right.xyz) * 2.0 / float(max(width, 1u));
  ray.orthographic = orthographic;
  color = CompositeGizmo(color, ray, sceneDepth);

  return float4(color, sceneColor.a);
}
