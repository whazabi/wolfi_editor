#version 450

layout(set = 0, binding = 0) uniform sampler2D msdfAtlas;

layout(location = 0) in vec2 inUv;
layout(location = 1) in vec4 inColor;
layout(location = 2) in float inPxRange;

layout(push_constant) uniform TextPush {
  vec4 rect;
  vec4 uvRect;
  vec4 color;
  vec2 canvasSize;
  float pxRange;
} pushData;

layout(location = 0) out vec4 outColor;

float median3(vec3 value)
{
  return max(min(value.r, value.g), min(max(value.r, value.g), value.b));
}

void main()
{
  vec3 msdf = texture(msdfAtlas, inUv).rgb;
  float signedDistance = median3(msdf) - 0.5;
  vec2 atlasSize = vec2(textureSize(msdfAtlas, 0));
  vec2 unitRange = vec2(inPxRange) / atlasSize;
  vec2 screenTexSize = vec2(1.0) / fwidth(inUv);
  float screenPxRange = max(0.5 * dot(unitRange, screenTexSize), 1.0);
  float opacity = clamp(signedDistance * screenPxRange + 0.5, 0.0, 1.0);
  outColor = vec4(inColor.rgb, inColor.a * opacity);
}
