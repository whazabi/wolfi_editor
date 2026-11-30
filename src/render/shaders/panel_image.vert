#version 450

layout(push_constant) uniform ImagePush {
  vec4 rect;
  vec4 color;
  vec2 canvasSize;
} pushData;

layout(location = 0) out vec2 outUv;
layout(location = 1) out vec4 outColor;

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
  vec2 ndc = vec2((local.x / pushData.canvasSize.x) * 2.0 - 1.0, (local.y / pushData.canvasSize.y) * 2.0 - 1.0);
  gl_Position = vec4(ndc, 0.0, 1.0);
  outUv = quad;
  outColor = pushData.color;
}
