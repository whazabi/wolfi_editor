#version 450

layout(push_constant) uniform TextPush {
  vec4 rect;
  vec4 uvRect;
  vec4 color;
  vec2 canvasSize;
  float pxRange;
} pushData;

layout(location = 0) out vec2 outUv;
layout(location = 1) out vec4 outColor;
layout(location = 2) out float outPxRange;

const vec2 kQuad[6] = vec2[](
    vec2(0.0, 0.0),
    vec2(1.0, 0.0),
    vec2(1.0, 1.0),
    vec2(0.0, 0.0),
    vec2(1.0, 1.0),
    vec2(0.0, 1.0));

void main()
{
  vec2 quad = kQuad[gl_VertexIndex];
  vec2 local = pushData.rect.xy + quad * pushData.rect.zw;
  vec2 ndc = vec2((local.x / pushData.canvasSize.x) * 2.0 - 1.0, 1.0 - (local.y / pushData.canvasSize.y) * 2.0);
  gl_Position = vec4(ndc, 0.0, 1.0);
  outUv = mix(pushData.uvRect.xy, pushData.uvRect.zw, quad);
  outColor = pushData.color;
  outPxRange = pushData.pxRange;
}
