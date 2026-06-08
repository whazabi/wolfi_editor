#version 450

layout(push_constant) uniform ComposePush {
  vec4 rect;
  vec2 targetSize;
} pushData;

layout(location = 0) out vec2 outUv;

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
  vec2 position = pushData.rect.xy + quad * pushData.rect.zw;
  vec2 ndc = vec2((position.x / pushData.targetSize.x) * 2.0 - 1.0,
                  (position.y / pushData.targetSize.y) * 2.0 - 1.0);
  gl_Position = vec4(ndc, 0.0, 1.0);
  outUv = vec2(quad.x, 1.0 - quad.y);
}
