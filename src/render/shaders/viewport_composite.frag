#version 450

// Composites the Hydra color AOV into the viewport and overlays an infinite, analytically
// anti-aliased ground grid on the y = 0 plane. The grid is occluded by scene geometry using
// Hydra's depth AOV.
//
// Rays are built from the camera frame directly rather than by unprojecting through an inverse
// view-projection matrix: with a tiny near plane that matrix is badly conditioned in float32, which
// destroys the precision of both the hit point and its depth.

layout(push_constant) uniform ViewportPush {
  vec4 rect;
  vec2 targetSize;
  vec2 padding;
  vec4 eye;      // xyz: camera position (world), w: near plane distance
  vec4 forward;  // xyz: unit view direction, w: far plane distance
  vec4 right;    // xyz: camera right scaled by the projection (1 / P[0][0]), w: orthographic (> 0.5)
  vec4 up;       // xyz: camera up scaled by the projection (1 / P[1][1]), w: base grid spacing
  vec4 misc;     // x: opacity, y: enabled (> 0.5)
} pushData;

layout(set = 0, binding = 0) uniform sampler2D colorTexture;
layout(set = 0, binding = 1) uniform sampler2D depthTexture;

layout(location = 0) in vec2 inUv;
layout(location = 0) out vec4 outColor;

// Colors are display (sRGB) values: Hydra's color correction has already run.
const vec3 kMinorColor = vec3(0.32, 0.35, 0.40);
const vec3 kMajorColor = vec3(0.46, 0.49, 0.55);
const vec3 kAxisXColor = vec3(0.88, 0.20, 0.20);
const vec3 kAxisZColor = vec3(0.22, 0.48, 0.92);
const float kMinorAlpha = 0.55;
const float kMajorAlpha = 0.85;
const float kAxisAlpha = 1.0;

// Smallest on-screen size (in pixels) a grid cell may have before the next coarser level takes over.
const float kMinPixelsPerCell = 6.0;
const float kLineWidthPixels = 1.0;
const float kAxisWidthPixels = 1.5;

// Coverage of grid lines with spacing `cell` at plane coordinate `p`, given per-pixel footprint `deriv`.
float GridCoverage(vec2 p, vec2 deriv, float cell)
{
  vec2 coord = p / cell;
  vec2 footprint = max(deriv / cell, vec2(1e-6)) * kLineWidthPixels;
  vec2 distanceToLine = abs(fract(coord - 0.5) - 0.5) / footprint;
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

void main()
{
  vec4 sceneColor = texture(colorTexture, inUv);
  outColor = sceneColor;

  bool orthographic = pushData.right.w > 0.5;
  float nearPlane = pushData.eye.w;
  float farPlane = pushData.forward.w;

  // The uv matches Hydra's bottom-up image layout, so it maps directly onto NDC.
  vec2 ndc = inUv * 2.0 - 1.0;
  vec3 offset = pushData.right.xyz * ndc.x + pushData.up.xyz * ndc.y;
  vec3 origin = orthographic ? pushData.eye.xyz + offset : pushData.eye.xyz;
  vec3 direction = orthographic ? pushData.forward.xyz : pushData.forward.xyz + offset;

  // `direction` has a unit component along `forward`, so t is also the linear view depth of the hit.
  bool parallel = abs(direction.y) < 1e-7;
  float t = parallel ? -1.0 : -origin.y / direction.y;
  vec2 p = origin.xz + direction.xz * max(t, 0.0);

  // Derivatives must be evaluated in uniform control flow, before any masking.
  vec2 deriv = fwidth(p);

  if (pushData.misc.y < 0.5 || parallel || t <= 0.0) {
    return;
  }

  ivec2 depthSize = textureSize(depthTexture, 0);
  ivec2 texel = clamp(ivec2(inUv * vec2(depthSize)), ivec2(0), depthSize - 1);
  float sceneDepth = texelFetch(depthTexture, texel, 0).r;
  if (sceneDepth < 1.0 && t >= LinearViewDepth(sceneDepth, nearPlane, farPlane, orthographic)) {
    return;
  }

  // Pick the grid level so a cell spans at least kMinPixelsPerCell pixels, and cross-fade between
  // three consecutive power-of-ten levels so transitions are continuous.
  float baseSpacing = max(pushData.up.w, 1e-6);
  float footprint = max(length(deriv), 1e-12);
  float lod = max(0.0, log(footprint * kMinPixelsPerCell / baseSpacing) / log(10.0));
  float lodLevel = floor(lod);
  float lodFade = lod - lodLevel;
  float cell0 = baseSpacing * pow(10.0, lodLevel);

  float level0 = GridCoverage(p, deriv, cell0) * kMinorAlpha * (1.0 - lodFade);
  float level1 = GridCoverage(p, deriv, cell0 * 10.0) * mix(kMajorAlpha, kMinorAlpha, lodFade);
  float level2 = GridCoverage(p, deriv, cell0 * 100.0) * kMajorAlpha * lodFade;

  vec3 color = kMinorColor;
  float alpha = level0;
  color = mix(color, mix(kMajorColor, kMinorColor, lodFade), level1);
  alpha = max(alpha, level1);
  color = mix(color, kMajorColor, level2);
  alpha = max(alpha, level2);

  // Axes lying in the ground plane: X runs along z = 0, Z along x = 0.
  float axisX = AxisCoverage(p.y, deriv.y) * kAxisAlpha;
  float axisZ = AxisCoverage(p.x, deriv.x) * kAxisAlpha;
  color = mix(color, kAxisXColor, axisX);
  alpha = max(alpha, axisX);
  color = mix(color, kAxisZColor, axisZ);
  alpha = max(alpha, axisZ);

  // Fade toward the horizon, where the plane is seen at grazing angles.
  float grazing = abs(normalize(direction).y);
  alpha *= smoothstep(0.0, 0.12, grazing);
  alpha *= clamp(pushData.misc.x, 0.0, 1.0);

  outColor = vec4(mix(sceneColor.rgb, color, alpha), sceneColor.a);
}
